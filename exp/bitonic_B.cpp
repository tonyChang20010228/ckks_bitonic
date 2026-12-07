// exp/bitonic_B.cpp
// Plan B (corrected): encrypted Bitonic sort / Top-k selection under CKKS.
//
// Fixes versus the old Coordinator::CompareSwap / BitonicTopK:
//   * the swap writes back BOTH min and max (old code only wrote one side,
//     and it actually returned the larger value),
//   * padding uses sentinel records (distance = 1.0, id = 0), not a copy of the last record,
//   * every compare-swap level cost is explicit, and bootstrapping is inserted
//     only when a ciphertext lacks the levels for the next stage.
//
// Every slot is an independent problem instance (S instances per run), so one
// run gives S random trials for recall statistics. Records carry (distance, id);
// id = (index+1)/n so the surviving record can be identified after soft swaps.
//
// Usage: bitonic_B --n 8 --k 3 --iters 4 --slots 64 [--ring 32768] [--after 14]
//                  [--secure 0|1] [--threads 1] [--seed 1] [--real n]
#include "openfhe.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iostream>
#include <numeric>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#ifdef _OPENMP
#include <omp.h>
#endif

using namespace lbcrypto;
using Clock = std::chrono::steady_clock;
using CT = Ciphertext<DCRTPoly>;
using CC = CryptoContext<DCRTPoly>;

struct Rec { CT d, id; };

struct Opt {
    uint32_t n = 8, k = 3, iters = 4, slots = 64, ring = 32768, after = 14, threads = 1, seed = 1, real = 0;
    bool secure = false;
    std::string poly;   // "c1,c3,..;c1,c3,.." odd-poly stages (overrides --iters)
};

static Opt Parse(int argc, char** argv) {
    Opt o;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto v = [&]() { return (uint32_t)std::stoul(argv[++i]); };
        if (a == "--n") o.n = v();
        else if (a == "--k") o.k = v();
        else if (a == "--iters") o.iters = v();
        else if (a == "--slots") o.slots = v();
        else if (a == "--ring") o.ring = v();
        else if (a == "--after") o.after = v();
        else if (a == "--threads") o.threads = v();
        else if (a == "--seed") o.seed = v();
        else if (a == "--real") o.real = v();
        else if (a == "--secure") o.secure = v() != 0;
        else if (a == "--poly") o.poly = argv[++i];
        else { std::cerr << "unknown arg " << a << std::endl; std::exit(2); }
    }
    if (o.real == 0) o.real = o.n;
    return o;
}

// ---- global experiment state ----
static CC cc;
static uint32_t gDepth = 0;
static uint32_t gNeed = 0;          // levels one compare-swap consumes (+ margin)
static uint32_t gLevels = 0;        // levels one compare-swap consumes
static std::atomic<long> gBoots{0};

static std::vector<std::vector<double>> gStages;   // odd-poly coefficients per stage

static uint32_t PolyDepth(size_t ncoef) {          // degree 2*ncoef-1 -> ceil(log2(deg+1))
    uint32_t deg = 2 * (uint32_t)ncoef - 1, d = 0;
    while ((1u << d) < deg + 1) d++;
    return d;
}

// off + sc * sum_k c[k] z^(2k+1) with optimal depth ceil(log2(deg+1)): every monomial is a
// product of z^(2^j) factors and the constant is folded into the lowest-depth factor.
static CT OddPoly(const CT& z, const std::vector<double>& c, double sc, double off) {
    const uint32_t deg = 2 * (uint32_t)c.size() - 1;
    std::vector<CT> pw{z};
    for (uint32_t b = 1; (1u << b) <= deg; b++) pw.push_back(cc->EvalMult(pw.back(), pw.back()));
    CT acc;
    bool have = false;
    for (size_t k = 0; k < c.size(); k++) {
        const uint32_t i = 2 * (uint32_t)k + 1;
        std::vector<std::pair<uint32_t, CT>> items;   // (relative depth, ct)
        for (uint32_t b = 0; (1u << b) <= i; b++)
            if (i & (1u << b)) items.emplace_back(b, pw[b]);
        // fold constant into the lowest-depth factor (x^1, depth 0)
        items[0] = {items[0].first + 1, cc->EvalMult(items[0].second, sc * c[k])};
        while (items.size() > 1) {
            std::sort(items.begin(), items.end(),
                      [](const auto& a, const auto& b) { return a.first < b.first; });
            auto m = cc->EvalMult(items[0].second, items[1].second);
            uint32_t d = std::max(items[0].first, items[1].first) + 1;
            items.erase(items.begin(), items.begin() + 2);
            items.emplace_back(d, m);
        }
        acc = have ? cc->EvalAdd(acc, items[0].second) : items[0].second;
        have = true;
    }
    return off != 0.0 ? cc->EvalAdd(acc, off) : acc;
}

static void Ensure(CT& c) {
    if (gDepth - c->GetLevel() < gNeed) {
        c = cc->EvalBootstrap(c);
        gBoots++;
    }
}

// mn = min(a,b), mx = max(a,b) (soft), ids follow the same mask.
static void CSwap(Rec a, Rec b, uint32_t iters, Rec& mn, Rec& mx) {
    Ensure(a.d); Ensure(b.d); Ensure(a.id); Ensure(b.id);
    (void)iters;
    auto z = cc->EvalSub(a.d, b.d);                 // in [-1,1]
    for (size_t s = 0; s + 1 < gStages.size(); s++) z = OddPoly(z, gStages[s], 1.0, 0.0);
    // last stage folded with m = 0.5 - 0.5*P(z)  (~1 if a<b)
    auto m = OddPoly(z, gStages.back(), -0.5, 0.5);
    auto dd = cc->EvalSub(b.d, a.d);
    auto di = cc->EvalSub(b.id, a.id);
    auto md = cc->EvalMult(m, dd);                  // m*(b-a)
    auto mi = cc->EvalMult(m, di);
    mn.d = cc->EvalSub(b.d, md);  mx.d = cc->EvalAdd(a.d, md);
    mn.id = cc->EvalSub(b.id, mi); mx.id = cc->EvalAdd(a.id, mi);
}

int main(int argc, char** argv) {
    Opt o = Parse(argc, argv);
#ifdef _OPENMP
    omp_set_num_threads((int)o.threads);
#endif
    const uint32_t n = o.n, S = o.slots;
    if (n & (n - 1)) { std::cerr << "n must be a power of two" << std::endl; return 2; }

    CCParams<CryptoContextCKKSRNS> p;
    p.SetSecretKeyDist(UNIFORM_TERNARY);
    p.SetSecurityLevel(o.secure ? HEStd_128_classic : HEStd_NotSet);
    p.SetRingDim(o.ring);
    p.SetScalingModSize(59);
    p.SetFirstModSize(60);
    p.SetScalingTechnique(FLEXIBLEAUTO);
    p.SetKeySwitchTechnique(HYBRID);
    std::vector<uint32_t> budget = {4, 4}, bsgs = {0, 0};
    gDepth = o.after + FHECKKSRNS::GetBootstrapDepth(budget, UNIFORM_TERNARY);
    p.SetMultiplicativeDepth(gDepth);
    if (o.poly.empty()) {
        for (uint32_t i = 0; i < o.iters; i++) gStages.push_back({1.5, -0.5});   // f(z)=1.5z-0.5z^3
    } else {
        std::stringstream ss(o.poly);
        std::string st;
        while (std::getline(ss, st, ';')) {
            std::vector<double> c;
            std::stringstream cs(st);
            std::string tok;
            while (std::getline(cs, tok, ',')) c.push_back(std::stod(tok));
            gStages.push_back(c);
        }
    }
    gLevels = 1;                   // final m*(b-a) product
    for (auto& s : gStages) gLevels += PolyDepth(s.size());
    gNeed = gLevels + 2;           // + 2 margin (lazy rescale)
    if (o.after < gNeed) { std::cerr << "--after too small: need >= " << gNeed << std::endl; return 2; }

    cc = GenCryptoContext(p);
    cc->Enable(PKE); cc->Enable(KEYSWITCH); cc->Enable(LEVELEDSHE); cc->Enable(ADVANCEDSHE); cc->Enable(FHE);
    cc->EvalBootstrapSetup(budget, bsgs, S);
    auto kp = cc->KeyGen();
    cc->EvalMultKeyGen(kp.secretKey);
    cc->EvalBootstrapKeyGen(kp.secretKey, S);

    // ---- data: S instances, n_real random distances in [0, 0.95], sentinels beyond ----
    std::mt19937 gen(o.seed);
    std::uniform_real_distribution<double> U(0.0, 0.95);
    std::vector<std::vector<double>> val(n, std::vector<double>(S, 1.0));
    for (uint32_t i = 0; i < o.real; i++)
        for (uint32_t s = 0; s < S; s++) val[i][s] = U(gen);
    auto pt = [&](const std::vector<double>& v) { return cc->MakeCKKSPackedPlaintext(v, 1, 0, nullptr, S); };
    std::vector<Rec> A(n);
    for (uint32_t i = 0; i < n; i++) {
        double id = i < o.real ? (i + 1.0) / n : 0.0;
        A[i].d = cc->Encrypt(kp.publicKey, pt(val[i]));
        A[i].id = cc->Encrypt(kp.publicKey, pt(std::vector<double>(S, id)));
    }

    // ---- bitonic network (ascending), both outputs written ----
    auto t0 = Clock::now();
    long stages = 0, cswaps = 0;
    for (uint32_t kk = 2; kk <= n; kk <<= 1) {
        for (uint32_t j = kk >> 1; j > 0; j >>= 1) {
            std::vector<std::pair<uint32_t, uint32_t>> pairs;
            for (uint32_t i = 0; i < n; i++) {
                uint32_t l = i ^ j;
                if (l > i) pairs.emplace_back(i, l);
            }
            std::vector<Rec> nxt = A;
#pragma omp parallel for schedule(dynamic)
            for (int q = 0; q < (int)pairs.size(); q++) {
                auto [i, l] = pairs[q];
                bool asc = (i & kk) == 0;
                Rec mn, mx;
                CSwap(A[i], A[l], o.iters, mn, mx);
                nxt[i] = asc ? mn : mx;
                nxt[l] = asc ? mx : mn;
            }
            A = std::move(nxt);
            stages++;
            cswaps += (long)pairs.size();
        }
    }
    double secs = std::chrono::duration<double>(Clock::now() - t0).count();

    // ---- evaluate: top-k set / order / distance error per instance ----
    auto dec = [&](const CT& c) {
        Plaintext r; cc->Decrypt(kp.secretKey, c, &r); r->SetLength(S);
        return r->GetRealPackedValue();
    };
    std::vector<std::vector<double>> Dd(o.k), Di(o.k);
    for (uint32_t j = 0; j < o.k; j++) { Dd[j] = dec(A[j].d); Di[j] = dec(A[j].id); }
    uint32_t setOk = 0, ordOk = 0, distOk = 0;
    double maxDErr = 0;
    for (uint32_t s = 0; s < S; s++) {
        std::vector<uint32_t> idx(o.real);
        std::iota(idx.begin(), idx.end(), 0);
        std::sort(idx.begin(), idx.end(), [&](uint32_t a, uint32_t b) { return val[a][s] < val[b][s]; });
        std::set<long> truth, got;
        bool ord = true;
        double e = 0;
        for (uint32_t j = 0; j < o.k; j++) {
            truth.insert(idx[j] + 1);
            long gid = std::lround(Di[j][s] * n);
            got.insert(gid);
            if (gid != (long)idx[j] + 1) ord = false;
            e = std::max(e, std::abs(Dd[j][s] - val[idx[j]][s]));
        }
        maxDErr = std::max(maxDErr, e);
        if (e <= 0.02) distOk++;
        if (truth == got) setOk++;
        if (ord) ordOk++;
    }
    std::cout << "n,real,k,iters,slots,ring,secure,threads,stages,cswaps,levels_per_cswap,bootstraps,time_s,"
                 "topk_set_ok_pct,topk_order_ok_pct,topk_dist_ok_pct_eps0.02,max_dist_err_topk,stages_poly\n";
    std::cout << n << "," << o.real << "," << o.k << "," << o.iters << "," << S << "," << o.ring << ","
              << (o.secure ? 1 : 0) << "," << o.threads << "," << stages << "," << cswaps << ","
              << gLevels << "," << gBoots.load() << "," << secs << ","
              << 100.0 * setOk / S << "," << 100.0 * ordOk / S << "," << 100.0 * distOk / S << ","
              << maxDErr << "," << gStages.size() << std::endl;
    return 0;
}
