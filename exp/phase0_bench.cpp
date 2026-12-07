// exp/phase0_bench.cpp
// Phase 0: measure what the CKKS stack actually costs, with real timers.
// Usage: phase0_bench --ring 16384 --depth 21 --scale 50 [--first 60] [--digits 4]
//                     [--boot 0|1] [--budget 4] [--after 10] [--secure 0|1] [--reps 5]
// Output: "metric,value" lines on stdout (redirect to results/*.csv).
#include "openfhe.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <random>
#include <string>
#include <vector>

using namespace lbcrypto;
using Clock = std::chrono::steady_clock;

static double Ms(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}
static void Out(const std::string& k, double v) { std::cout << k << "," << v << std::endl; }
static void OutS(const std::string& k, const std::string& v) { std::cout << k << "," << v << std::endl; }

struct Opt {
    uint32_t ring = 16384, depth = 21, scale = 50, first = 60, digits = 4, reps = 5;
    uint32_t budget = 4, after = 10;
    bool boot = false, secure = false;
};

static Opt Parse(int argc, char** argv) {
    Opt o;
    for (int i = 1; i < argc; i++) {
        std::string k = argv[i];
        auto need = [&]() { return std::string(argv[++i]); };
        if (k == "--ring") o.ring = std::stoul(need());
        else if (k == "--depth") o.depth = std::stoul(need());
        else if (k == "--scale") o.scale = std::stoul(need());
        else if (k == "--first") o.first = std::stoul(need());
        else if (k == "--digits") o.digits = std::stoul(need());
        else if (k == "--boot") o.boot = std::stoul(need()) != 0;
        else if (k == "--budget") o.budget = std::stoul(need());
        else if (k == "--after") o.after = std::stoul(need());
        else if (k == "--secure") o.secure = std::stoul(need()) != 0;
        else if (k == "--reps") o.reps = std::stoul(need());
        else { std::cerr << "unknown arg " << k << std::endl; std::exit(2); }
    }
    return o;
}

static double MaxErr(const std::vector<double>& a, const std::vector<double>& b, size_t n) {
    double e = 0;
    for (size_t i = 0; i < n; i++) e = std::max(e, std::abs(a[i] - b[i]));
    return e;
}

int main(int argc, char** argv) {
    Opt o = Parse(argc, argv);
    OutS("config.ring", std::to_string(o.ring));
    OutS("config.scale_bits", std::to_string(o.scale));
    OutS("config.boot", o.boot ? "1" : "0");
    OutS("config.security_level", o.secure ? "HEStd_128_classic" : "HEStd_NotSet");

    CCParams<CryptoContextCKKSRNS> p;
    p.SetSecretKeyDist(UNIFORM_TERNARY);
    p.SetSecurityLevel(o.secure ? HEStd_128_classic : HEStd_NotSet);
    p.SetRingDim(o.ring);
    p.SetScalingModSize(o.scale);
    p.SetFirstModSize(o.first);
    p.SetScalingTechnique(FLEXIBLEAUTO);
    p.SetKeySwitchTechnique(HYBRID);
    if (!o.boot) p.SetNumLargeDigits(o.digits);

    std::vector<uint32_t> levelBudget = {o.budget, o.budget};
    std::vector<uint32_t> bsgs = {0, 0};
    uint32_t depth = o.depth;
    if (o.boot) depth = o.after + FHECKKSRNS::GetBootstrapDepth(levelBudget, UNIFORM_TERNARY);
    p.SetMultiplicativeDepth(depth);
    OutS("config.mult_depth", std::to_string(depth));

    auto t0 = Clock::now();
    CryptoContext<DCRTPoly> cc;
    try {
        cc = GenCryptoContext(p);
    } catch (const std::exception& e) {
        OutS("error.context", e.what());
        return 1;
    }
    cc->Enable(PKE);
    cc->Enable(KEYSWITCH);
    cc->Enable(LEVELEDSHE);
    cc->Enable(ADVANCEDSHE);
    cc->Enable(PRE);
    if (o.boot) cc->Enable(FHE);
    Out("time_ms.context", Ms(t0));

    auto cp = std::dynamic_pointer_cast<CryptoParametersCKKSRNS>(cc->GetCryptoParameters());
    Out("log2_Q", cp->GetElementParams()->GetModulus().GetMSB());
    Out("log2_QP", cp->GetParamsQP()->GetModulus().GetMSB());
    uint32_t slots = o.ring / 2;
    if (!o.boot) slots = std::min<uint32_t>(slots, 8192);
    if (o.boot) {
        t0 = Clock::now();
        cc->EvalBootstrapSetup(levelBudget, bsgs, slots);
        Out("time_ms.boot_setup", Ms(t0));
    }

    t0 = Clock::now();
    auto kpA = cc->KeyGen();
    Out("time_ms.keygen", Ms(t0));
    t0 = Clock::now();
    cc->EvalMultKeyGen(kpA.secretKey);
    Out("time_ms.evalmult_keygen", Ms(t0));
    std::vector<int> rots;
    for (int r = 1; r < (int)slots; r <<= 1) rots.push_back(r);
    t0 = Clock::now();
    cc->EvalRotateKeyGen(kpA.secretKey, rots);
    Out("time_ms.rot_keygen_all_pow2", Ms(t0));
    Out("count.rot_keys", rots.size());
    if (o.boot) {
        t0 = Clock::now();
        cc->EvalBootstrapKeyGen(kpA.secretKey, slots);
        Out("time_ms.boot_keygen", Ms(t0));
    }

    std::mt19937 gen(1);
    std::uniform_real_distribution<double> U(0.0, 1.0);
    std::vector<double> x(slots), y(slots);
    for (auto& v : x) v = U(gen);
    for (auto& v : y) v = U(gen);
    auto pt = [&](const std::vector<double>& v) { return cc->MakeCKKSPackedPlaintext(v, 1, 0, nullptr, slots); };

    auto dec = [&](const KeyPair<DCRTPoly>& kp, const Ciphertext<DCRTPoly>& ct) {
        Plaintext r;
        cc->Decrypt(kp.secretKey, ct, &r);
        r->SetLength(slots);
        return r->GetRealPackedValue();
    };

    double tEnc = 0, tDec = 0, tMul = 0, tRot = 0, tAdd = 0;
    Ciphertext<DCRTPoly> cx, cy;
    for (uint32_t r = 0; r < o.reps; r++) {
        t0 = Clock::now();
        cx = cc->Encrypt(kpA.publicKey, pt(x));
        tEnc += Ms(t0);
        cy = cc->Encrypt(kpA.publicKey, pt(y));
        t0 = Clock::now();
        auto m = cc->EvalMult(cx, cy);
        tMul += Ms(t0);
        t0 = Clock::now();
        auto rr = cc->EvalRotate(cx, 1);
        tRot += Ms(t0);
        t0 = Clock::now();
        auto a = cc->EvalAdd(cx, cy);
        tAdd += Ms(t0);
        t0 = Clock::now();
        auto d = dec(kpA, m);
        tDec += Ms(t0);
        if (r == 0) {
            std::vector<double> ref(slots);
            for (size_t i = 0; i < slots; i++) ref[i] = x[i] * y[i];
            Out("err.mult", MaxErr(d, ref, slots));
            Out("level.after_one_mult", m->GetLevel());
        }
    }
    Out("time_ms.encrypt", tEnc / o.reps);
    Out("time_ms.decrypt", tDec / o.reps);
    Out("time_ms.mult_relin_rescale", tMul / o.reps);
    Out("time_ms.rotate", tRot / o.reps);
    Out("time_ms.add", tAdd / o.reps);

    // ---- PRE (A -> B) ----
    auto kpB = cc->KeyGen();
    t0 = Clock::now();
    auto rk = cc->ReKeyGen(kpA.secretKey, kpB.publicKey);
    Out("time_ms.rekeygen", Ms(t0));
    double tRe = 0;
    Ciphertext<DCRTPoly> cr;
    for (uint32_t r = 0; r < o.reps; r++) {
        t0 = Clock::now();
        cr = cc->ReEncrypt(cx, rk, kpB.publicKey);
        tRe += Ms(t0);
    }
    Out("time_ms.reencrypt", tRe / o.reps);
    Out("err.pre_roundtrip", MaxErr(dec(kpB, cr), x, slots));

    // ---- compare-swap depth cost with composite sign iterations ----
    for (int iters = 1; iters <= 4; iters++) {
        if ((int)(depth) < 2 * iters + 4) break;
        t0 = Clock::now();
        // z = (x - y), values in [-1,1]
        auto z = cc->EvalSub(cx, cy);
        for (int it = 0; it < iters; it++) {
            auto t = cc->EvalMult(z, z);
            auto a = cc->EvalMult(z, -0.5);
            auto u = cc->EvalMult(a, t);
            auto b = cc->EvalMult(z, 1.5);
            z = cc->EvalAdd(b, u);
        }
        // mask = 1[x < y] = 0.5 - 0.5*sign(x-y)
        auto mask = cc->EvalAdd(cc->EvalMult(z, -0.5), 0.5);
        auto diff = cc->EvalSub(cy, cx);
        auto sw = cc->EvalMult(mask, diff);  // mask*(y-x)
        auto mn = cc->EvalSub(cy, sw);       // min(x,y): mask=1 (x<y) -> y-(y-x)=x
        double tcs = Ms(t0);
        auto res = dec(kpA, mn);
        double e = 0, em = 0;
        size_t big = 0;
        for (size_t i = 0; i < slots; i++) {
            double ref = std::min(x[i], y[i]);
            double err = std::abs(res[i] - ref);
            if (std::abs(x[i] - y[i]) > 0.1) { e = std::max(e, err); big++; }
            em = std::max(em, err);
        }
        std::string s = "cmp_iters" + std::to_string(iters);
        Out(s + ".levels_consumed", mn->GetLevel());
        Out(s + ".time_ms", tcs);
        Out(s + ".max_err_gap_gt_0.1", e);
        Out(s + ".max_err_all", em);
    }

    // ---- bootstrapping ----
    if (o.boot) {
        std::vector<double> v(slots);
        for (auto& e : v) e = U(gen);
        auto c = cc->Encrypt(kpA.publicKey, pt(v));
        // burn levels until almost exhausted
        while (c->GetLevel() + 2 < depth) c = cc->EvalMult(c, 1.0);
        Out("boot.level_before", c->GetLevel());
        for (uint32_t r = 0; r < std::min<uint32_t>(o.reps, 3); r++) {
            t0 = Clock::now();
            auto cb = cc->EvalBootstrap(c);
            double tb = Ms(t0);
            Out("time_ms.bootstrap", tb);
            Out("boot.level_after", cb->GetLevel());
            Out("boot.levels_usable_after", (double)depth - cb->GetLevel());
            Out("err.bootstrap", MaxErr(dec(kpA, cb), v, slots));
        }
    }
    return 0;
}
