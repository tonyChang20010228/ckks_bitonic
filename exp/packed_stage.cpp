// exp/packed_stage.cpp
// Cost and accuracy of ONE stage of the slot-packed Bitonic top-K local filter at full size.
//
// Layout (ring 32768, 16384 slots, N = 2048 positions = 1297 records padded):
//   D       : distance of position j in slot c*N+j for every c (period N, so it bootstraps sparsely)
//   Y0 / Y1 : one-hot label, class c of position j in slot c*N+j; classes 0-7 and 8-9
// One round = bootstrap D, Y0, Y1, then one compare-exchange stage of the network in exp/sim_topk_filter.py.
// The decrypted result is compared with a plaintext model of the same stage after every step.
// Ring 32768 with this depth is NOT 128-bit secure.
//
// Usage: packed_stage <digits.csv> [coarse] [full] [query=ROW]   (ROW >= 1297; the first 1297 rows are the database)
//   default: three sample stages, each preceded by a bootstrap
//   full   : every stage of the network (bootstrapping only when levels run out), then the first k=5
//            positions are compared with exact k-NN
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

static const uint32_t kN = 2048, kRecords = 1297, kKout = 16, kC = 10, kSlots = 16384, kAfter = 15;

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
        std::cerr << "usage: packed_stage <digits.csv> [coarse] [full]\n";
        return 2;
    }
    bool coarse = false, full = false;
    size_t query_row = kRecords;
    for (int i = 2; i < argc; ++i) {
        const std::string opt = argv[i];
        if (opt == "coarse") coarse = true;
        else if (opt == "full") full = true;
        else if (opt.rfind("query=", 0) == 0) query_row = std::stoul(opt.substr(6));
        else {
            std::cerr << "unknown option " << opt << "\n";
            return 2;
        }
    }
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
        // plaintext model: distance / 64 (data-independent bound for features in [0,1]); padding = 1
        std::vector<double> md(kN, 1.0);
        std::vector<std::vector<double>> my(kC, std::vector<double>(kN, 0.0));
        const std::vector<double>& q = X[query_row];
        for (uint32_t j = 0; j < kRecords; ++j) {
            double s = 0;
            for (size_t r = 0; r < q.size(); ++r) s += (X[j][r] - q[r]) * (X[j][r] - q[r]);
            md[j] = s / 64.0;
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
                  << " levels_per_stage=" << packed::StageLevels(poly) << " setup_s=" << secs(t0) << std::endl;

        auto vecD = [&]() {
            std::vector<double> v(kSlots);
            for (uint32_t s = 0; s < kSlots; ++s) v[s] = md[s % kN];
            return v;
        };
        auto vecY = [&](int i) {  // i=0: classes 0..7, i=1: classes 8,9 repeated (period 2N)
            std::vector<double> v(kSlots);
            for (uint32_t s = 0; s < kSlots; ++s) v[s] = my[i == 0 ? s / kN : 8 + (s / kN) % 2][s % kN];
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
        std::vector<CT> Y = {enc(vecY(0)), enc(vecY(1))};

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
                auto t = Clock::now();
                boot(Y[0], kSlots);
                tb_y0 = secs(t);
                t = Clock::now();
                boot(Y[1], kSlots);
                tb_y1 = secs(t);
            } else {
#pragma omp parallel sections
                {
#pragma omp section
                    boot(D, kN);
#pragma omp section
                    boot(Y[0], kSlots);
#pragma omp section
                    boot(Y[1], kSlots);
                }
            }
            tb_all = secs(ta);
            const double eb_d = maxerr(D, vecD()), eb_y = std::max(maxerr(Y[0], vecY(0)), maxerr(Y[1], vecY(1)));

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
                      << maxerr(D, vecD()) << ",err_Y_after_stage,"
                      << std::max(maxerr(Y[0], vecY(0)), maxerr(Y[1], vecY(1))) << std::endl;
        }
        if (full) {
            // first k positions of the filter output against exact k-NN (distances in raw squared units)
            const int k = 5;
            const double raw = 64.0 * 256.0;
            auto decv = [&](const CT& c) {
                Plaintext pt;
                cc->Decrypt(kp.secretKey, c, &pt);
                return pt->GetRealPackedValue();
            };
            const auto dv = decv(D);
            const std::vector<std::vector<double>> yv = {decv(Y[0]), decv(Y[1])};
            std::vector<uint32_t> ord(kRecords);
            for (uint32_t j = 0; j < kRecords; ++j) ord[j] = j;
            std::stable_sort(ord.begin(), ord.end(), [&](uint32_t a, uint32_t b) { return d0[a] < d0[b]; });
            std::vector<double> v_enc(kC, 0), v_mod(kC, 0), v_ex(kC, 0);
            for (int i = 0; i < k; ++i) {
                std::vector<double> ye(kC);
                for (uint32_t c = 0; c < kC; ++c) {
                    ye[c] = yv[c / 8][(c % 8) * kN + i];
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
                for (uint32_t c = 0; c < kC; ++c) e_y = std::max(e_y, std::abs(yv[c / 8][(c % 8) * kN + i] - my[c][i]));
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
