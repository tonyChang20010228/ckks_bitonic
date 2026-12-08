// exp/packed_stage.cpp
// Cost and accuracy of ONE stage of the slot-packed Bitonic top-K local filter at full size.
//
// Layout (ring 32768, 16384 slots, N positions = records padded to a power of two):
//   D       : distance of position j in slot c*N+j for every c (period N, so it bootstraps sparsely)
//   Y0..    : one-hot label, 16384/N classes per ciphertext (N=2048: classes 0-7 and 8-9; N=8192: five)
// One round = bootstrap D and every Y, then one compare-exchange stage of the network in exp/sim_topk_filter.py.
// The decrypted result is compared with a plaintext model of the same stage after every step.
// The distance is the squared distance divided by the number of features (public bound, features in [0,1]).
// Ring 32768 with this depth is NOT 128-bit secure.
//
// Usage: packed_stage <data.csv> [coarse] [full] [query=ROW] [records=R] [par=P]
//   data.csv: label, features; the first R rows (default 1297) are the database, ROW >= R is the query
//   par=P   : how many ciphertexts are bootstrapped at the same time (default all of them)
//   default : three sample stages, each preceded by a bootstrap
//   full    : every stage of the network (bootstrapping only when levels run out), then the first k=5
//             positions are compared with exact k-NN
#include "openfhe.h"
#include "packed_sort.h"
#include "../include/sign_cmp.h"
#include "../include/sign_cmp_fine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace lbcrypto;
using onehot::CT;
using Clock = std::chrono::steady_clock;
static double secs(Clock::time_point a) { return std::chrono::duration<double>(Clock::now() - a).count(); }

static const uint32_t kKout = 16, kC = 10, kSlots = 16384, kAfter = 15;
static uint32_t kN = 2048, kRecords = 1297;  // set from records= before anything else uses them

using Pairs = std::vector<std::pair<uint32_t, uint32_t>>;  // (position receiving the min, ... the max)

// Same network as network() in exp/sim_topk_filter.py.
static std::vector<Pairs> Network(uint32_t n, uint32_t kout) {
    std::vector<Pairs> st;
    for (uint32_t block = 2; block <= kout; block *= 2)
        for (uint32_t j = block / 2; j >= 1; j /= 2) {
            Pairs p;
            for (uint32_t lo = 0; lo < n; ++lo)
                if (!(lo & j)) p.push_back((lo & block) == 0 ? std::make_pair(lo, lo + j) : std::make_pair(lo + j, lo));
            st.push_back(p);
        }
    for (uint32_t step = kout; step < n; step *= 2) {
        Pairs first;
        for (uint32_t s = 0; s < n; s += 2 * step)
            for (uint32_t o = 0; o < kout; ++o) first.push_back({s + o, s + o + step});
        st.push_back(first);
        for (uint32_t j = kout / 2; j >= 1; j /= 2) {
            Pairs p;
            for (uint32_t s = 0; s < n; s += 2 * step) {
                const bool asc = ((s / (2 * step)) % 2) == 0;
                for (uint32_t o = 0; o < kout; ++o)
                    if (!(o & j)) p.push_back(asc ? std::make_pair(s + o, s + o + j) : std::make_pair(s + o + j, s + o));
            }
            st.push_back(p);
        }
    }
    return st;
}

static void Stage(const CryptoContext<DCRTPoly>& cc, const Pairs& pairs, CT& D, std::vector<CT>& Y,
                  const std::vector<std::vector<double>>& poly) {
    const int32_t off = std::abs((int32_t)pairs[0].second - (int32_t)pairs[0].first);
    std::vector<double> lo(kSlots, 0), hi(kSlots, 0), idle(kSlots, 1), tlo(kSlots, 0), thi(kSlots, 0), tau(kSlots, 0);
    for (const auto& pr : pairs) {
        if (std::abs((int32_t)pr.second - (int32_t)pr.first) != off) throw std::runtime_error("mixed offsets");
        for (uint32_t c = 0; c < kSlots / kN; ++c) {
            const uint32_t mn = c * kN + pr.first, mx = c * kN + pr.second;
            const uint32_t a = std::min(mn, mx), b = std::max(mn, mx);
            lo[a] = 1;
            hi[b] = 1;
            idle[a] = idle[b] = 0;
            tau[mn] = -1;
            tau[mx] = 1;
            tlo[a] = tau[a];
            thi[b] = tau[b];
        }
    }
    auto pt = [&](const std::vector<double>& v) { return cc->MakeCKKSPackedPlaintext(v); };
    const Plaintext plo = pt(lo), phi = pt(hi), pidle = pt(idle), ptlo = pt(tlo), pthi = pt(thi), ptau = pt(tau);

    CT upD = cc->EvalRotate(D, off), dnD = cc->EvalRotate(D, -off);
    CT pD = cc->EvalAdd(cc->EvalAdd(cc->EvalMult(upD, plo), cc->EvalMult(dnD, phi)), cc->EvalMult(D, pidle));
    CT z = cc->EvalSub(cc->EvalAdd(cc->EvalMult(upD, ptlo), cc->EvalMult(dnD, pthi)), cc->EvalMult(D, ptau));
    for (size_t s = 0; s + 1 < poly.size(); ++s) z = onehot::OddPoly(cc, z, poly[s], 1.0, 0.0);
    CT g = onehot::OddPoly(cc, z, poly.back(), 0.5, 0.5);
    D = cc->EvalAdd(D, cc->EvalMult(cc->EvalSub(pD, D), g));
#pragma omp parallel for
    for (int i = 0; i < (int)Y.size(); ++i) {
        CT pY = cc->EvalAdd(cc->EvalAdd(cc->EvalMult(cc->EvalRotate(Y[i], off), plo),
                                        cc->EvalMult(cc->EvalRotate(Y[i], -off), phi)),
                            cc->EvalMult(Y[i], pidle));
        Y[i] = cc->EvalAdd(Y[i], cc->EvalMult(cc->EvalSub(pY, Y[i]), g));
    }
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: packed_stage <data.csv> [coarse] [full] [query=ROW] [records=R] [par=P]\n";
        return 2;
    }
    bool coarse = false, full = false;
    size_t query_row = 0;
    int par = 0;
    for (int i = 2; i < argc; ++i) {
        const std::string opt = argv[i];
        if (opt == "coarse") coarse = true;
        else if (opt == "full") full = true;
        else if (opt.rfind("query=", 0) == 0) query_row = std::stoul(opt.substr(6));
        else if (opt.rfind("records=", 0) == 0) kRecords = std::stoul(opt.substr(8));
        else if (opt.rfind("par=", 0) == 0) par = std::stoi(opt.substr(4));
        else {
            std::cerr << "unknown option " << opt << "\n";
            return 2;
        }
    }
    if (kRecords <= kKout || kRecords > kSlots / 2) {
        std::cerr << "records must be in (" << kKout << ", " << kSlots / 2 << "]\n";
        return 2;
    }
    for (kN = 2 * kKout; kN < kRecords;) kN *= 2;
    if (!query_row) query_row = kRecords;
    const uint32_t per = kSlots / kN;                // classes held by one label ciphertext
    const uint32_t nY = (kC + per - 1) / per;        // label ciphertexts
    if (par <= 0) par = 1 + nY;
    const auto& poly = coarse ? kCmpStages : kCmpFineStages;

    std::vector<int> lab;
    std::vector<std::vector<double>> X;
    std::ifstream f(argv[1]);
    for (std::string line; std::getline(f, line);) {
        std::stringstream ss(line);
        std::string tok;
        std::getline(ss, tok, ',');
        lab.push_back(std::stoi(tok));
        std::vector<double> x;
        while (std::getline(ss, tok, ',')) x.push_back(std::stod(tok));
        X.push_back(x);
    }
    if (X.size() <= kRecords || query_row < kRecords || query_row >= X.size()) {
        std::cerr << "cannot read " << argv[1] << " or bad query row\n";
        return 2;
    }

    try {
        // plaintext model: distance / #features (data-independent bound for features in [0,1]); padding = 1
        std::vector<double> md(kN, 1.0);
        std::vector<std::vector<double>> my(kC, std::vector<double>(kN, 0.0));
        const std::vector<double>& q = X[query_row];
        const double bound = static_cast<double>(q.size());
        for (uint32_t j = 0; j < kRecords; ++j) {
            double s = 0;
            for (size_t r = 0; r < q.size(); ++r) s += (X[j][r] - q[r]) * (X[j][r] - q[r]);
            md[j] = s / bound;
            my[lab[j]][j] = 1.0;
        }

        auto t0 = Clock::now();
        CCParams<CryptoContextCKKSRNS> p;
        p.SetSecretKeyDist(UNIFORM_TERNARY);
        p.SetSecurityLevel(HEStd_NotSet);
        p.SetRingDim(2 * kSlots);
        p.SetScalingModSize(59);
        p.SetFirstModSize(60);
        p.SetScalingTechnique(FLEXIBLEAUTO);
        p.SetKeySwitchTechnique(HYBRID);
        const std::vector<uint32_t> budget = {4, 4}, bsgs = {0, 0};
        const uint32_t depth = kAfter + FHECKKSRNS::GetBootstrapDepth(budget, UNIFORM_TERNARY);
        p.SetMultiplicativeDepth(depth);
        auto cc = GenCryptoContext(p);
        for (auto feat : {PKE, KEYSWITCH, LEVELEDSHE, ADVANCEDSHE, FHE}) cc->Enable(feat);
        auto kp = cc->KeyGen();
        cc->EvalMultKeyGen(kp.secretKey);
        for (uint32_t s : {kN, kSlots}) {
            cc->EvalBootstrapSetup(budget, bsgs, s);
            cc->EvalBootstrapKeyGen(kp.secretKey, s);
        }
        std::vector<int32_t> rot;
        for (int32_t j = 1; j < (int32_t)kN; j *= 2) {
            rot.push_back(j);
            rot.push_back(-j);
        }
        cc->EvalRotateKeyGen(kp.secretKey, rot);
        const auto net = Network(kN, kKout);
        std::cout << "# ring=32768 scale=59 depth=" << depth << " after=" << kAfter << " NOT-128-bit-secure, N=" << kN
                  << " records=" << kRecords << " Kout=" << kKout << " network_stages=" << net.size()
                  << " comparator=" << (coarse ? "0.01_0.05" : "0.003_0.01")
                  << " levels_per_stage=" << packed::StageLevels(poly) << " setup_s=" << secs(t0)
                  << " features=" << q.size() << " label_ciphertexts=" << nY << " parallel_boots=" << par << std::endl;

        auto vecD = [&]() {
            std::vector<double> v(kSlots);
            for (uint32_t s = 0; s < kSlots; ++s) v[s] = md[s % kN];
            return v;
        };
        auto vecY = [&](uint32_t i) {  // classes i*per.. ; a last, partly filled ciphertext repeats them
            const uint32_t first = i * per, count = std::min(per, kC - first);
            std::vector<double> v(kSlots);
            for (uint32_t s = 0; s < kSlots; ++s) v[s] = my[first + (s / kN) % count][s % kN];
            return v;
        };
        auto enc = [&](const std::vector<double>& v) {
            return cc->Encrypt(kp.publicKey, cc->MakeCKKSPackedPlaintext(v));
        };
        auto maxerr = [&](const CT& c, const std::vector<double>& want) {
            Plaintext pt;
            cc->Decrypt(kp.secretKey, c, &pt);
            const auto got = pt->GetRealPackedValue();
            double e = 0;
            for (size_t s = 0; s < got.size(); ++s) e = std::max(e, std::abs(got[s] - want[s % want.size()]));
            return e;
        };
        auto boot = [&](CT& c, uint32_t slots) {
            auto in = cc->Compress(c, 2)->Clone();  // so that the bootstrap really runs
            in->SetSlots(slots);
            c = cc->EvalBootstrap(in);
            const uint32_t left = depth - c->GetLevel() - (c->GetNoiseScaleDeg() - 1);
            if (left < packed::StageLevels(poly)) throw std::runtime_error("too few levels after bootstrap");
        };

        CT D = enc(vecD());
        std::vector<CT> Y;
        for (uint32_t i = 0; i < nY; ++i) Y.push_back(enc(vecY(i)));
        auto err_labels = [&]() {
            double e = 0;
            for (uint32_t i = 0; i < nY; ++i) e = std::max(e, maxerr(Y[i], vecY(i)));
            return e;
        };

        // a sort stage with offset 1, one with offset 2, and a merge stage that leaves half the positions idle
        std::vector<size_t> picks = {0, 1, 15};
        if (full) {
            picks.clear();
            for (size_t s = 0; s < net.size(); ++s) picks.push_back(s);
        }
        const std::vector<double> d0 = md;  // exact distances / 64, for the final comparison
        double total_s = 0;
        int boot_rounds = 0;
        for (size_t r = 0; r < picks.size(); ++r) {
            double tb_d = 0, tb_y0 = 0, tb_y1 = 0, tb_all;
            auto ta = Clock::now();
            const uint32_t left = depth - D->GetLevel() - (D->GetNoiseScaleDeg() - 1);
            const bool refresh = !full || left < packed::StageLevels(poly);
            boot_rounds += refresh;
            if (!refresh) {
            } else if (r == 0) {  // one after another, to time each size on its own
                boot(D, kN);
                tb_d = secs(ta);
                for (uint32_t i = 0; i < nY; ++i) {
                    auto t = Clock::now();
                    boot(Y[i], kSlots);
                    if (i == 0) tb_y0 = secs(t);
                    if (i == 1) tb_y1 = secs(t);
                }
            } else {
                std::string failure;  // an exception must not leave the parallel region
#pragma omp parallel for num_threads(par) schedule(dynamic, 1)
                for (int i = 0; i <= (int)nY; ++i) {
                    try {
                        if (i == 0) boot(D, kN);
                        else boot(Y[i - 1], kSlots);
                    } catch (const std::exception& e) {
#pragma omp critical
                        failure = e.what();
                    }
                }
                if (!failure.empty()) throw std::runtime_error(failure);
            }
            tb_all = secs(ta);
            const double eb_d = maxerr(D, vecD()), eb_y = err_labels();

            const Pairs& pairs = net[picks[r]];
            ta = Clock::now();
            Stage(cc, pairs, D, Y, poly);
            const double ts = secs(ta);
            total_s += tb_all + ts;

            // same stage in plaintext
            for (const auto& pr : pairs) {
                const double a = md[pr.first], b = md[pr.second];
                double z = a - b;
                for (const auto& st : poly) {
                    double v = 0, zp = z;
                    for (double c : st) {
                        v += c * zp;
                        zp *= z * z;
                    }
                    z = v;
                }
                const double m = 0.5 - 0.5 * z;  // ~1 iff a < b
                md[pr.first] = b - m * (b - a);
                md[pr.second] = a + m * (b - a);
                for (uint32_t c = 0; c < kC; ++c) {
                    const double ya = my[c][pr.first], yb = my[c][pr.second];
                    my[c][pr.first] = yb - m * (yb - ya);
                    my[c][pr.second] = ya + m * (yb - ya);
                }
            }
            std::cout << "stage," << picks[r] << ",offset," << std::abs((int)pairs[0].second - (int)pairs[0].first)
                      << ",pairs," << pairs.size() << ",boot_mode," << (r == 0 ? "serial" : "parallel")
                      << ",boot_D_s," << tb_d << ",boot_Y0_s," << tb_y0 << ",boot_Y1_s," << tb_y1
                      << ",boot_total_s," << tb_all << ",compare_exchange_s," << ts << ",stage_total_s," << tb_all + ts
                      << ",err_D_after_boot," << eb_d << ",err_Y_after_boot," << eb_y << ",err_D_after_stage,"
                      << maxerr(D, vecD()) << ",err_Y_after_stage," << err_labels() << std::endl;
        }
        if (full) {
            // first k positions of the filter output against exact k-NN. Distances are printed as squared
            // distances: on the 0..16 pixel values for Digits, on the [0,1] features otherwise.
            const int k = 5;
            const double raw = q.size() == 64 ? 64.0 * 256.0 : bound;
            auto decv = [&](const CT& c) {
                Plaintext pt;
                cc->Decrypt(kp.secretKey, c, &pt);
                return pt->GetRealPackedValue();
            };
            const auto dv = decv(D);
            std::vector<std::vector<double>> yv;
            for (const auto& c : Y) yv.push_back(decv(c));
            std::vector<uint32_t> ord(kRecords);
            for (uint32_t j = 0; j < kRecords; ++j) ord[j] = j;
            std::stable_sort(ord.begin(), ord.end(), [&](uint32_t a, uint32_t b) { return d0[a] < d0[b]; });
            std::vector<double> v_enc(kC, 0), v_mod(kC, 0), v_ex(kC, 0);
            for (int i = 0; i < k; ++i) {
                std::vector<double> ye(kC);
                for (uint32_t c = 0; c < kC; ++c) {
                    ye[c] = yv[c / per][(c % per) * kN + i];
                    v_enc[c] += ye[c];
                    v_mod[c] += my[c][i];
                }
                v_ex[lab[ord[i]]] += 1;
                const int top = std::max_element(ye.begin(), ye.end()) - ye.begin();
                std::cout << "top," << i << ",exact_dist," << d0[ord[i]] * raw << ",encrypted_dist," << dv[i] * raw
                          << ",model_dist," << md[i] * raw << ",exact_label," << lab[ord[i]] << ",encrypted_label,"
                          << top << ",encrypted_label_weight," << ye[top] << std::endl;
            }
            auto win = [](const std::vector<double>& v) { return std::max_element(v.begin(), v.end()) - v.begin(); };
            double e_d = 0, e_y = 0;
            for (uint32_t i = 0; i < kKout; ++i) {
                e_d = std::max(e_d, std::abs(dv[i] - md[i]));
                for (uint32_t c = 0; c < kC; ++c)
                    e_y = std::max(e_y, std::abs(yv[c / per][(c % per) * kN + i] - my[c][i]));
            }
            std::cout << "final,vote_encrypted," << win(v_enc) << ",vote_model," << win(v_mod) << ",vote_exact_knn,"
                      << win(v_ex) << ",true_label," << lab[query_row] << ",max_err_vs_model_first_Kout_D," << e_d
                      << ",Y," << e_y << std::endl;
            // vote vectors (only classes that got any weight) and the distance shift of encrypted vs model
            for (const auto& item : {std::make_pair("encrypted", &v_enc), std::make_pair("model", &v_mod),
                                     std::make_pair("exact", &v_ex)}) {
                std::cout << "votes," << item.first;
                for (uint32_t c = 0; c < kC; ++c)
                    if (std::abs((*item.second)[c]) > 0.05) std::cout << ",class" << c << "=" << (*item.second)[c];
                std::cout << std::endl;
            }
            double shift_lo = 1e300, shift_hi = -1e300;
            for (uint32_t i = 0; i < kKout; ++i) {
                shift_lo = std::min(shift_lo, (dv[i] - md[i]) * raw);
                shift_hi = std::max(shift_hi, (dv[i] - md[i]) * raw);
            }
            std::cout << "final,query_row," << query_row << ",shift_first_Kout_min," << shift_lo << ",max," << shift_hi
                      << ",exact_dist_rank5," << d0[ord[4]] * raw << ",rank6," << d0[ord[5]] * raw << std::endl;
            std::cout << "final,stages," << picks.size() << ",bootstrap_rounds," << boot_rounds << ",filter_total_s,"
                      << total_s << std::endl;
        }
    } catch (const std::exception& e) {
        std::cerr << "FATAL: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
