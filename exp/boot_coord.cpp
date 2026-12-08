// exp/boot_coord.cpp
// Coordinator with bootstrapping (FHEParams::boot_slots), using the src/ classes.
// Usage: boot_coord <check|sort|e2e> <digits.csv> [repeats] [fine] [towers=N]
//   "fine" selects the finer comparator (FHEParams::fine_comparator).
//   "towers=N" makes the clouds compress candidates before sending them (FHEParams::send_towers, e2e only).
//   e2e reports the serialized size of everything the clouds send to the coordinator.
//   check : encrypt under a cloud -> compress to 2 towers -> PRE -> bootstrap, compare with the plaintext
//           (a ciphertext that still has many levels is returned unchanged by EvalBootstrap, so
//            without the compression nothing would be tested)
//   sort  : Coordinator::BitonicTopK on 8 random (score, one-hot label) records, every position checked
//   e2e   : 2 clouds x 4 Digits records, k=3, 10 classes, full protocol, label compared with plaintext k-NN
// Ring 32768, NOT 128-bit secure.
#include "openfhe.h"
#include "ciphertext-ser.h"
#include "cryptocontext-ser.h"
#include "key/key-ser.h"
#include "scheme/ckksrns/ckksrns-ser.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <map>
#include <numeric>
#include <random>
#include <sstream>
#include <string>
#include <vector>

// Refresh and BitonicTopK are not public; expose them for this translation unit only.
#define private public
#define protected public
#include "../include/CloudEntities.h"
#include "../include/KeyManager.h"
#include "../include/Querist.h"
#undef private
#undef protected
#include "../include/sign_cmp.h"
#include "../include/sign_cmp_fine.h"

using Clock = std::chrono::steady_clock;
static double secs(Clock::time_point a) { return std::chrono::duration<double>(Clock::now() - a).count(); }

static const uint32_t kAfter = 15;      // levels available after a bootstrap
static const uint32_t kBootSlots = 32;  // period of scores and labels
static const int C = 10, K = 3, PER_CLOUD = 4;

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: boot_coord <check|sort|e2e> <digits.csv> [repeats]\n";
        return 2;
    }
    const std::string mode = argv[1];
    const int repeats = argc > 3 ? std::stoi(argv[3]) : 3;
    bool fine = false;
    uint32_t send_towers = 0;
    for (int i = 4; i < argc; ++i) {
        const std::string opt = argv[i];
        if (opt == "fine") fine = true;
        else if (opt.rfind("towers=", 0) == 0) send_towers = std::stoul(opt.substr(7));
        else {
            std::cerr << "unknown option " << opt << "\n";
            return 2;
        }
    }

    std::vector<std::vector<double>> X;
    std::vector<int> y;
    std::ifstream f(argv[2]);
    for (std::string line; std::getline(f, line);) {
        std::stringstream ss(line);
        std::string tok;
        std::getline(ss, tok, ',');
        y.push_back(std::stoi(tok));
        std::vector<double> x;
        while (std::getline(ss, tok, ',')) x.push_back(std::stod(tok));
        X.push_back(x);
    }
    if (X.size() < 100) {
        std::cerr << "cannot read " << argv[2] << "\n";
        return 2;
    }
    auto sqnorm = [](const std::vector<double>& a) {
        return std::inner_product(a.begin(), a.end(), a.begin(), 0.0);
    };
    auto score = [&](const std::vector<double>& x, const std::vector<double>& q) {
        return sqnorm(x) - 2 * std::inner_product(x.begin(), x.end(), q.begin(), 0.0);
    };

    try {
        FHEParams params;
        params.ring_dim = 32768;
        params.scale_bits = 59;
        params.boot_slots = kBootSlots;
        params.mult_depth = kAfter + FHECKKSRNS::GetBootstrapDepth(params.boot_level_budget, UNIFORM_TERNARY);
        params.k_nearest = K;
        params.k_out_local = PER_CLOUD;
        params.num_classes = C;
        params.fine_comparator = fine;
        params.send_towers = send_towers;
        {  // public score range, as in exp/repro_ch7.cpp
            double lo = 1e300, hi = -1e300;
            for (size_t a = 0; a < X.size(); a += 3)
                for (size_t b = 0; b < X.size(); b += 3) {
                    double s = score(X[a], X[b]);
                    lo = std::min(lo, s);
                    hi = std::max(hi, s);
                }
            params.score_lo = lo - 0.01 * (hi - lo);
            params.score_hi = hi + 0.01 * (hi - lo);
        }

        auto t0 = Clock::now();
        KeyManager km(params);
        auto cc = km.getContext();
        const size_t slots = cc->GetRingDimension() / 2;
        km.generateSingleKeyPair("Querist", false);
        km.generateSingleKeyPair("Coordinator", true);
        km.generateArgMaxKeys("Coordinator");
        km.generateBootstrapKeys("Coordinator");
        const std::vector<std::string> cloud_ids = {"CloudA", "CloudB"};
        for (const auto& id : cloud_ids) km.generateSingleKeyPair(id, true);

        Querist querist(cc, km.getEntityKeys("Querist"));
        Coordinator coord(cc, params, km.getPublicKey("Coordinator"), "Coordinator");
        coord.registerFinalReKey("Querist", km.generateReKey("Coordinator", "Querist"));
        std::cout << "# mode=" << mode << " ring=32768 scale=59 depth=" << params.mult_depth << " after=" << kAfter
                  << " boot_slots=" << kBootSlots << " comparator=" << (fine ? "0.003_0.01" : "0.01_0.05")
                  << " send_towers=" << send_towers << " NOT-128-bit-secure, score range [" << params.score_lo << ","
                  << params.score_hi << "], keygen_s=" << secs(t0) << std::endl;

        auto enc = [&](const std::string& id, const std::vector<double>& v) {
            return cc->Encrypt(km.getPublicKey(id), cc->MakeCKKSPackedPlaintext(v));
        };
        auto onehot = [&](int label) {  // repeats every kBootSlots slots
            std::vector<double> v(slots, 0.0);
            for (size_t s = label; s < slots; s += kBootSlots) v[s] = 1.0;
            return v;
        };
        auto decrypt = [&](const std::string& id, const Ciphertext<DCRTPoly>& ct) {
            Plaintext pt;
            cc->Decrypt(km.getEntityKeys(id).sk, ct, &pt);
            return pt->GetRealPackedValue();
        };

        if (mode == "check") {
            ReEncryptionKey rk = km.generateReKey("CloudA", "Coordinator");
            double err_pre = 0, err_d = 0, err_y = 0, tb = 0;
            uint32_t remaining = 0;
            for (int t = 0; t < repeats; ++t) {
                const double v = 0.05 + 0.9 * t / std::max(1, repeats - 1);
                const auto lab = onehot(t % C);
                auto d = cc->ReEncrypt(cc->Compress(enc("CloudA", std::vector<double>(slots, v)), 2), rk);
                auto yc = cc->ReEncrypt(cc->Compress(enc("CloudA", lab), 2), rk);
                err_pre = std::max(err_pre, std::abs(decrypt("Coordinator", d)[0] - v));
                const long before = coord.bootstrapCount();
                auto ta = Clock::now();
                coord.Refresh(d, 13);
                coord.Refresh(yc, 13);
                tb += secs(ta);
                if (coord.bootstrapCount() - before != 2) throw std::runtime_error("bootstrap did not run");
                remaining = params.mult_depth - d->GetLevel() - (d->GetNoiseScaleDeg() - 1);
                auto dv = decrypt("Coordinator", d);
                auto yv = decrypt("Coordinator", yc);
                for (size_t s = 0; s < dv.size(); ++s) err_d = std::max(err_d, std::abs(dv[s] - v));
                for (size_t s = 0; s < yv.size(); ++s) err_y = std::max(err_y, std::abs(yv[s] - lab[s]));
            }
            std::cout << "boot,check,trials," << repeats << "\n"
                      << "boot,check,max_err_after_pre," << err_pre << "\n"
                      << "boot,check,max_err_score_after_bootstrap," << err_d << "\n"
                      << "boot,check,max_err_label_after_bootstrap," << err_y << "\n"
                      << "boot,check,levels_remaining_after_bootstrap," << remaining << "\n"
                      << "boot,check,s_per_bootstrap," << tb / (2 * repeats) << std::endl;
        } else if (mode == "sort") {
            const int n = 2 * PER_CLOUD;
            std::mt19937 rng(777);
            std::uniform_real_distribution<double> U(0.0, 0.95);
            for (int t = 0; t < repeats; ++t) {
                std::vector<double> d(n);
                std::vector<int> lab(n);
                std::vector<EncryptedRecord> v;
                for (int i = 0; i < n; ++i) {
                    d[i] = U(rng);
                    lab[i] = rng() % C;
                    v.push_back({enc("Coordinator", std::vector<double>(slots, d[i])), enc("Coordinator", onehot(lab[i]))});
                }
                const long boots0 = coord.bootstrapCount();
                auto ta = Clock::now();
                auto s = coord.BitonicTopK(v, n);
                const double ts = secs(ta);
                std::vector<int> ord(n);
                std::iota(ord.begin(), ord.end(), 0);
                std::sort(ord.begin(), ord.end(), [&](int a, int b) { return d[a] < d[b]; });

                // plaintext model of the same network with the same comparator polynomial (no CKKS noise)
                std::vector<double> md(d);
                std::vector<std::vector<double>> my(n, std::vector<double>(C, 0.0));
                for (int i = 0; i < n; ++i) my[i][lab[i]] = 1.0;
                for (int k = 2; k <= n; k <<= 1)
                    for (int j = k / 2; j >= 1; j >>= 1)
                        for (int lo = 0; lo < n; ++lo) {
                            const int hi = lo ^ j;
                            if (hi <= lo) continue;
                            double z = md[lo] - md[hi];
                            for (const auto& st : fine ? kCmpFineStages : kCmpStages) {
                                double p = 0, zp = z;
                                for (double c : st) {
                                    p += c * zp;
                                    zp *= z * z;
                                }
                                z = p;
                            }
                            const double m = 0.5 - 0.5 * z;  // ~1 iff lo < hi
                            const int mn = (lo & k) == 0 ? lo : hi, mx = (lo & k) == 0 ? hi : lo;
                            const double a = md[lo], b = md[hi];
                            md[mn] = b - m * (b - a);
                            md[mx] = a + m * (b - a);
                            for (int c = 0; c < C; ++c) {
                                const double ya = my[lo][c], yb = my[hi][c];
                                my[mn][c] = yb - m * (yb - ya);
                                my[mx][c] = ya + m * (yb - ya);
                            }
                        }

                double max_err = 0, min_gap = 1, model_diff = 0;
                int lab_ok = 0, model_ok = 0;
                std::ostringstream wrong;
                for (int i = 0; i < n; ++i) {
                    const double dv = decrypt("Coordinator", s[i].ct_d)[0];
                    max_err = std::max(max_err, std::abs(dv - d[ord[i]]));
                    model_diff = std::max(model_diff, std::abs(dv - md[i]));
                    auto yv = decrypt("Coordinator", s[i].ct_y);
                    for (int c = 0; c < C; ++c) model_diff = std::max(model_diff, std::abs(yv[c] - my[i][c]));
                    const bool ok = (std::max_element(yv.begin(), yv.begin() + C) - yv.begin()) == lab[ord[i]];
                    lab_ok += ok;
                    model_ok += (std::max_element(my[i].begin(), my[i].end()) - my[i].begin()) == lab[ord[i]];
                    if (!ok) {
                        double gap = 1;
                        if (i) gap = std::min(gap, d[ord[i]] - d[ord[i - 1]]);
                        if (i + 1 < n) gap = std::min(gap, d[ord[i + 1]] - d[ord[i]]);
                        wrong << " pos" << i << "(gap " << gap << ")";
                    }
                    if (i) min_gap = std::min(min_gap, d[ord[i]] - d[ord[i - 1]]);
                }
                std::cout << "boot,sort,trial=" << t << ",min_gap=" << min_gap << ",max_score_err=" << max_err
                          << ",labels_in_right_place=" << lab_ok << "/" << n << ",plaintext_model_places=" << model_ok
                          << "/" << n << ",max_diff_encrypted_vs_model=" << model_diff
                          << ",bootstraps=" << coord.bootstrapCount() - boots0 << ",time_s=" << ts
                          << ",wrong:" << wrong.str() << std::endl;
            }
        } else if (mode == "e2e") {
            std::vector<DataCloud> clouds;
            for (size_t c = 0; c < cloud_ids.size(); ++c) {
                const std::string& id = cloud_ids[c];
                clouds.emplace_back(cc, params, km.getPublicKey(id), id);
                clouds.back().registerReKey("Coordinator", km.generateReKey(id, "Coordinator"));
                std::vector<EncryptedRecord> recs;
                std::vector<Ciphertext<DCRTPoly>> norms;
                for (int j = 0; j < PER_CLOUD; ++j) {
                    const int r = (int)c * PER_CLOUD + j;
                    std::vector<double> tiled(slots, 0.0);
                    for (size_t s = 0; s < slots; ++s)
                        if (s % 1024 < X[r].size()) tiled[s] = X[r][s % 1024];
                    recs.push_back({enc(id, tiled), enc(id, onehot(y[r]))});
                    norms.push_back(enc(id, std::vector<double>(slots, sqnorm(X[r]))));
                }
                clouds.back().loadEncryptedData(recs, norms);
            }
            int agree = 0;
            for (int qi = 0; qi < repeats; ++qi) {
                const std::vector<double>& q = X[X.size() - 1 - qi];
                std::vector<double> tiled(slots, 0.0);
                for (size_t s = 0; s < slots; ++s)
                    if (s % 1024 < q.size()) tiled[s] = q[s % 1024];
                std::map<std::string, std::vector<EncryptedRecord>> cand;
                auto ta = Clock::now();
                for (auto& cl : clouds)
                    cand[cl.getCloudId()] = cl.performLocalkNN(querist.encryptQuery(tiled, cl.getPublicKey()), "Coordinator");
                const double t_cloud = secs(ta);
                size_t sent_bytes = 0, sent_cts = 0, sent_towers = 0;
                for (const auto& kv : cand)
                    for (const auto& rec : kv.second)
                        for (const auto& c : {rec.ct_d, rec.ct_y}) {
                            std::stringstream ss;
                            Serial::Serialize(c, ss, SerType::BINARY);
                            sent_bytes += ss.str().size();
                            sent_towers = std::max(sent_towers, (size_t)c->GetElements()[0].GetNumOfElements());
                            ++sent_cts;
                        }
                const long boots0 = coord.bootstrapCount();
                ta = Clock::now();
                auto ct = coord.aggregateAndVote(cand, "Querist");
                const double t_coord = secs(ta);
                auto out = querist.decryptResult(ct);

                std::vector<std::pair<double, int>> sc;
                for (int r = 0; r < 2 * PER_CLOUD; ++r) sc.push_back({score(X[r], q), y[r]});
                std::sort(sc.begin(), sc.end());
                std::vector<int> votes(C, 0);
                for (int i = 0; i < K; ++i) votes[sc[i].second]++;
                const int expected = std::max_element(votes.begin(), votes.end()) - votes.begin();
                const int got = std::max_element(out.begin(), out.begin() + C) - out.begin();
                double dev = 0;
                for (int c = 0; c < C; ++c) dev = std::max(dev, std::abs(out[c] - (c == expected ? 1.0 : 0.0)));
                double min_gap = 1;
                for (int i = 1; i < 2 * PER_CLOUD; ++i)
                    min_gap = std::min(min_gap, (sc[i].first - sc[i - 1].first) / (params.score_hi - params.score_lo));
                const double k_gap = (sc[K].first - sc[K - 1].first) / (params.score_hi - params.score_lo);
                agree += got == expected;
                std::cout << "boot,e2e,query=" << qi << ",expected=" << expected << ",got=" << got
                          << ",max_dev_from_onehot=" << dev << ",gap_k_to_k+1=" << k_gap << ",min_gap=" << min_gap
                          << ",bootstraps=" << coord.bootstrapCount() - boots0 << ",cloud_s=" << t_cloud
                          << ",coordinator_s=" << t_coord << ",sent_ciphertexts=" << sent_cts
                          << ",max_towers_sent=" << sent_towers << ",sent_MB=" << sent_bytes / 1e6 << std::endl;
            }
            std::cout << "boot,e2e,label_agreement=" << agree << "/" << repeats << std::endl;
        } else {
            std::cerr << "unknown mode\n";
            return 2;
        }
    } catch (const std::exception& e) {
        std::cerr << "FATAL: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
