// exp/filter_e2e.cpp
// One data cloud running DataCloud::performPackedFilter end to end, using the src/ classes:
// data owner packing -> query -> encrypted distances -> top-16 -> masking -> PRE -> decrypt as coordinator.
// Usage: filter_e2e <data.csv> <records> <query_row> [<query_row> ...] [checkpack] [leakcheck]
//   data.csv: label, features in [0,1]; the first <records> rows are the cloud's data.
//   checkpack: also decrypt the packed distances before filtering (computes them a second time).
//   leakcheck: what is left at the masked positions. OpenFHE adds fresh random noise on every CKKS
//              decryption, so average many decryptions and correlate the rest with the unmasked values.
// Ring 32768 with this depth is NOT 128-bit secure. The coordinator's vote is NOT part of this test:
// the vote below is taken from the decrypted candidates.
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
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

// PackedDistances is not public; expose it for this translation unit only.
#define private public
#define protected public
#include "../include/CloudEntities.h"
#include "../include/KeyManager.h"
#include "../include/Querist.h"
#undef private
#undef protected
#include "../include/packed_topk.h"
#include "../include/sign_cmp_fine.h"

using Clock = std::chrono::steady_clock;
static double secs(Clock::time_point a) { return std::chrono::duration<double>(Clock::now() - a).count(); }

static const uint32_t kAfter = 15, kKout = 16;
static const int C = 10, K = 5;

int main(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << "usage: filter_e2e <data.csv> <records> <query_row> [<query_row> ...] [checkpack]\n";
        return 2;
    }
    const size_t records = std::stoul(argv[2]);
    std::vector<size_t> rows;
    bool checkpack = false, leakcheck = false;
    for (int i = 3; i < argc; ++i) {
        if (std::string(argv[i]) == "checkpack") checkpack = true;
        else if (std::string(argv[i]) == "leakcheck") leakcheck = true;
        else rows.push_back(std::stoul(argv[i]));
    }

    std::vector<std::vector<double>> X;
    std::vector<int> lab;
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
    for (size_t r : rows)
        if (r < records || r >= X.size()) {
            std::cerr << "query rows must be in [records, rows of the file)\n";
            return 2;
        }

    try {
        const uint32_t features = X.at(0).size();
        uint32_t n = 2 * kKout;
        while (n < records) n *= 2;

        FHEParams params;
        params.ring_dim = 32768;
        params.scale_bits = 59;
        params.mult_depth = kAfter + FHECKKSRNS::GetBootstrapDepth(params.boot_level_budget, UNIFORM_TERNARY);
        params.k_nearest = K;
        params.k_out_local = kKout;
        params.num_classes = C;
        params.filter_positions = n;
        params.distance_bound = features;
        params.send_towers = 2;

        auto t0 = Clock::now();
        KeyManager km(params);
        auto cc = km.getContext();
        const uint32_t slots = cc->GetRingDimension() / 2;
        km.generateSingleKeyPair("Querist", false);
        km.generateSingleKeyPair("Coordinator", false);
        km.generateSingleKeyPair("CloudA", true);
        km.generateFilterKeys("CloudA");
        Querist querist(cc, km.getEntityKeys("Querist"));
        DataCloud cloud(cc, params, km.getPublicKey("CloudA"), "CloudA");
        cloud.registerReKey("Coordinator", km.generateReKey("CloudA", "Coordinator"));
        const double keygen_s = secs(t0);

        // --- data owner ---
        const auto pk = km.getPublicKey("CloudA");
        auto enc = [&](const std::vector<double>& v) { return cc->Encrypt(pk, cc->MakeCKKSPackedPlaintext(v)); };
        auto tile = [&](const std::vector<double>& x) {
            std::vector<double> v(slots, 0.0);
            for (uint32_t s = 0; s < slots; ++s)
                if (s % 1024 < x.size()) v[s] = x[s % 1024];
            return v;
        };
        t0 = Clock::now();
        std::vector<Ciphertext<DCRTPoly>> cts(records);
        for (size_t j = 0; j < records; ++j) cts[j] = cc->Compress(enc(tile(X[j])), DataCloud::kInputTowers);
        std::vector<double> norms(slots);
        std::vector<std::vector<double>> onehot(C, std::vector<double>(n, 0.0));
        for (uint32_t s = 0; s < slots; ++s) {
            const uint32_t j = s % n;
            norms[s] = j < records ? std::inner_product(X[j].begin(), X[j].end(), X[j].begin(), 0.0) / features : 1.0;
        }
        for (size_t j = 0; j < records; ++j) onehot.at(lab[j])[j] = 1.0;
        std::vector<Ciphertext<DCRTPoly>> labels;
        for (uint32_t i = 0; i < topk::LabelCiphertexts(slots, n, C); ++i)
            labels.push_back(enc(topk::LabelSlots(onehot, i, slots)));
        cloud.loadPackedData(cts, cc->Compress(enc(norms), DataCloud::kInputTowers), labels);
        cts.clear();
        std::cout << "# ring=32768 scale=59 depth=" << params.mult_depth << " NOT-128-bit-secure, records=" << records
                  << " positions=" << n << " features=" << features << " Kout=" << kKout << " k=" << K
                  << " label_ciphertexts=" << labels.size() << " keygen_s=" << keygen_s
                  << " data_encrypt_s=" << secs(t0) << std::endl;

        auto decrypt = [&](const std::string& id, const Ciphertext<DCRTPoly>& ct) {
            Plaintext pt;
            cc->Decrypt(km.getEntityKeys(id).sk, ct, &pt);
            return pt->GetRealPackedValue();
        };
        int agree = 0;
        for (size_t row : rows) {
            const std::vector<double>& q = X[row];
            std::vector<double> exact(records);
            for (size_t j = 0; j < records; ++j) {
                double s = 0;
                for (uint32_t r = 0; r < features; ++r) s += (X[j][r] - q[r]) * (X[j][r] - q[r]);
                exact[j] = s / features;
            }
            const auto ct_query = querist.encryptQuery(tile(q), pk);
            if (checkpack) {
                const auto dv = decrypt("CloudA", cloud.PackedDistances(ct_query));
                double err = 0;
                for (uint32_t j = 0; j < n; ++j)
                    err = std::max(err, std::abs(dv[j] - (j < records ? exact[j] : 1.0)));
                std::cout << "pack,query_row," << row << ",max_err_packed_distance," << err << std::endl;
            }

            t0 = Clock::now();
            const PackedCandidates out = cloud.performPackedFilter(ct_query, "Coordinator");
            const double total_s = secs(t0);

            // plaintext model of the same network
            std::vector<double> md(n, 1.0);
            std::copy(exact.begin(), exact.end(), md.begin());
            auto my = onehot;
            for (const auto& pairs : topk::Network(n, kKout))
                for (const auto& pr : pairs) {
                    const double a = md[pr.first], b = md[pr.second];
                    double z = a - b;
                    for (const auto& st : kCmpFineStages) {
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
                    for (int c = 0; c < C; ++c) {
                        const double ya = my[c][pr.first], yb = my[c][pr.second];
                        my[c][pr.first] = yb - m * (yb - ya);
                        my[c][pr.second] = ya + m * (yb - ya);
                    }
                }

            // what the coordinator can read
            const auto dv = decrypt("Coordinator", out.ct_d);
            std::vector<std::vector<double>> yv;
            for (const auto& c : out.ct_y) yv.push_back(decrypt("Coordinator", c));
            const uint32_t per = slots / n;
            auto label = [&](int c, uint32_t j) { return yv[c / per][(c % per) * n + j]; };
            double err_d = 0, err_y = 0, leak_d = 0, leak_y = 0;
            for (uint32_t j = 0; j < kKout; ++j) {
                err_d = std::max(err_d, std::abs(dv[j] - md[j]));
                for (int c = 0; c < C; ++c) err_y = std::max(err_y, std::abs(label(c, j) - my[c][j]));
            }
            for (size_t s = 0; s < dv.size(); ++s)
                if (s % n >= kKout) leak_d = std::max(leak_d, std::abs(dv[s] - 1.0));
            for (const auto& v : yv)
                for (size_t s = 0; s < v.size(); ++s)
                    if (s % n >= kKout) leak_y = std::max(leak_y, std::abs(v[s]));

            if (leakcheck) {
                const int reps = 200;
                std::vector<double> mean_d(dv.size(), 0.0);
                std::vector<std::vector<double>> mean_y(yv.size(), std::vector<double>(yv[0].size(), 0.0));
                for (int r = 0; r < reps; ++r) {
                    const auto d = decrypt("Coordinator", out.ct_d);
                    for (size_t s = 0; s < mean_d.size(); ++s) mean_d[s] += d[s] / reps;
                    for (size_t i = 0; i < mean_y.size(); ++i) {
                        const auto y = decrypt("Coordinator", out.ct_y[i]);
                        for (size_t s = 0; s < mean_y[i].size(); ++s) mean_y[i][s] += y[s] / reps;
                    }
                }
                double max_d = 0, max_y = 0;
                for (size_t s = 0; s < mean_d.size(); ++s)
                    if (s % n >= kKout) max_d = std::max(max_d, std::abs(mean_d[s] - 1.0));
                for (const auto& v : mean_y)
                    for (size_t s = 0; s < v.size(); ++s)
                        if (s % n >= kKout) max_y = std::max(max_y, std::abs(v[s]));
                // least-squares slope and correlation of the residue against what was there before masking
                auto fit = [](const std::vector<double>& x, const std::vector<double>& y) {
                    const double mx = std::accumulate(x.begin(), x.end(), 0.0) / x.size();
                    const double my_ = std::accumulate(y.begin(), y.end(), 0.0) / y.size();
                    double sxy = 0, sxx = 0, syy = 0;
                    for (size_t i = 0; i < x.size(); ++i) {
                        sxy += (x[i] - mx) * (y[i] - my_);
                        sxx += (x[i] - mx) * (x[i] - mx);
                        syy += (y[i] - my_) * (y[i] - my_);
                    }
                    return std::make_pair(sxy / sxx, sxy / std::sqrt(sxx * syy));
                };
                std::vector<double> xd, rd, xy, ry;
                for (uint32_t j = kKout; j < records; ++j) {
                    xd.push_back(md[j]);
                    rd.push_back(mean_d[j] - 1.0);
                    for (int c = 0; c < C; ++c) {
                        xy.push_back(my[c][j]);
                        ry.push_back(mean_y[c / per][(c % per) * n + j]);
                    }
                }
                const auto fd = fit(xd, rd), fy = fit(xy, ry);
                std::cout << "leak,query_row," << row << ",decryptions," << reps << ",single_max_D," << leak_d
                          << ",mean_max_D," << max_d << ",single_max_Y," << leak_y << ",mean_max_Y," << max_y
                          << ",slope_D," << fd.first << ",corr_D," << fd.second << ",slope_Y," << fy.first
                          << ",corr_Y," << fy.second << ",samples_D," << xd.size() << ",samples_Y," << xy.size()
                          << std::endl;
            }

            std::vector<size_t> ord(records);
            std::iota(ord.begin(), ord.end(), 0);
            std::stable_sort(ord.begin(), ord.end(), [&](size_t a, size_t b) { return exact[a] < exact[b]; });
            std::vector<double> v_enc(C, 0), v_exact(C, 0);
            for (int i = 0; i < K; ++i) {
                for (int c = 0; c < C; ++c) v_enc[c] += label(c, i);
                v_exact[lab[ord[i]]] += 1;
            }
            auto win = [](const std::vector<double>& v) { return std::max_element(v.begin(), v.end()) - v.begin(); };
            agree += win(v_enc) == win(v_exact);

            size_t bytes = 0, towers = 0;
            std::vector<Ciphertext<DCRTPoly>> sent = out.ct_y;
            sent.push_back(out.ct_d);
            for (const auto& c : sent) {
                std::stringstream ss;
                Serial::Serialize(c, ss, SerType::BINARY);
                bytes += ss.str().size();
                towers = std::max(towers, (size_t)c->GetElements()[0].GetNumOfElements());
            }
            const auto& st = cloud.lastFilterStats();
            std::cout << "filter,query_row," << row << ",stages," << st.stages << ",bootstraps," << st.bootstraps
                      << ",distance_s," << st.distance_s << ",filter_s," << st.filter_s << ",pre_s," << st.pre_s
                      << ",total_s," << total_s << std::endl;
            std::cout << "output,query_row," << row << ",max_err_D_vs_model," << err_d << ",max_err_Y_vs_model," << err_y
                      << ",max_abs_D_minus_1_beyond_Kout," << leak_d << ",max_abs_Y_beyond_Kout," << leak_y
                      << ",sent_ciphertexts," << sent.size() << ",towers," << towers << ",sent_MB," << bytes / 1e6
                      << std::endl;
            std::cout << "vote,query_row," << row << ",encrypted," << win(v_enc) << ",exact_knn," << win(v_exact)
                      << ",true_label," << lab[row];
            for (int c = 0; c < C; ++c)
                if (std::abs(v_enc[c]) > 0.05 || v_exact[c] > 0)
                    std::cout << ",class" << c << "=" << v_enc[c] << "/" << v_exact[c];
            std::cout << std::endl;
        }
        std::cout << "summary,vote_matches_exact_knn," << agree << "/" << rows.size() << std::endl;
    } catch (const std::exception& e) {
        std::cerr << "FATAL: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
