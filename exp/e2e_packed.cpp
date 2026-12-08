// exp/e2e_packed.cpp
// Multi-cloud end to end with the packed filter, using the src/ classes:
// query -> M x DataCloud::performPackedFilter -> Coordinator::aggregateAndVotePacked -> PRE -> querist decrypts.
// Usage: e2e_packed <data.csv> <records> <clouds> <query_row>... [synthetic] [positions=N]
//   data.csv : label, features in [0,1]; the first <records> rows are the database, row j on cloud j % clouds.
//   synthetic: skip the clouds; their top-16 is computed in plaintext and encrypted to the coordinator
//              (tests the coordinator alone).
//   positions: override FHEParams::filter_positions.
// The parties run one after another and each party's evaluation keys are dropped when it is done (they do not
// fit in 32 GB together). Ring 32768 with this depth is NOT 128-bit secure.
#include "openfhe.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <map>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

// The vote vector is not public; expose it for this translation unit only.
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

struct Plain {  // plaintext model of packed candidates: distance and one-hot labels per position
    std::vector<double> d;
    std::vector<std::vector<double>> y;
    explicit Plain(uint32_t n) : d(n, 1.0), y(C, std::vector<double>(n, 0.0)) {}
};

static void runNetwork(Plain& p, const std::vector<topk::Pairs>& network) {
    for (const auto& pairs : network)
        for (const auto& pr : pairs) {
            const double a = p.d[pr.first], b = p.d[pr.second];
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
            p.d[pr.first] = b - m * (b - a);
            p.d[pr.second] = a + m * (b - a);
            for (int c = 0; c < C; ++c) {
                const double ya = p.y[c][pr.first], yb = p.y[c][pr.second];
                p.y[c][pr.first] = yb - m * (yb - ya);
                p.y[c][pr.second] = ya + m * (yb - ya);
            }
        }
}

static int win(const std::vector<double>& v) { return std::max_element(v.begin(), v.end()) - v.begin(); }

int main(int argc, char** argv) {
    if (argc < 5) {
        std::cerr << "usage: e2e_packed <data.csv> <records> <clouds> <query_row>... [synthetic] [positions=N]\n";
        return 2;
    }
    const size_t records = std::stoul(argv[2]);
    const uint32_t M = std::stoul(argv[3]);
    std::vector<size_t> rows;
    bool synthetic = false;
    uint32_t n = 0;
    for (int i = 4; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "synthetic") synthetic = true;
        else if (a.rfind("positions=", 0) == 0) n = std::stoul(a.substr(10));
        else rows.push_back(std::stoul(a));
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
    if (!M || M > 10 || records < M * kKout) {
        std::cerr << "need 1..10 clouds with at least 16 records each\n";
        return 2;
    }

    try {
        const uint32_t features = X.at(0).size();
        if (!n) {
            const size_t per_cloud = (records + M - 1) / M;
            n = 2 * kKout;
            while (n < per_cloud || n < M * kKout) n *= 2;
        }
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

        KeyManager km(params);
        auto cc = km.getContext();
        const uint32_t slots = cc->GetRingDimension() / 2;
        const uint32_t labels = topk::LabelCiphertexts(slots, n, C), per = slots / n;
        km.generateSingleKeyPair("Querist", false);
        km.generateSingleKeyPair("Coordinator", false);
        std::vector<std::string> names;
        for (uint32_t i = 0; i < M; ++i) {
            names.push_back("Cloud" + std::to_string(i));
            km.generateSingleKeyPair(names[i], false);
        }
        Querist querist(cc, km.getEntityKeys("Querist"));
        std::cout << "# ring=32768 scale=59 depth=" << params.mult_depth << " NOT-128-bit-secure, records=" << records
                  << " clouds=" << M << " positions=" << n << " label_ciphertexts=" << labels << " features=" << features
                  << " Kout=" << kKout << " k=" << K << (synthetic ? " mode=synthetic-candidates" : " mode=full")
                  << std::endl;

        auto enc = [&](const PublicKey<DCRTPoly>& pk, const std::vector<double>& v) {
            return cc->Encrypt(pk, cc->MakeCKKSPackedPlaintext(v));
        };
        auto tile = [&](const std::vector<double>& x) {
            std::vector<double> v(slots, 0.0);
            for (uint32_t s = 0; s < slots; ++s)
                if (s % 1024 < x.size()) v[s] = x[s % 1024];
            return v;
        };
        auto decrypt = [&](const std::string& id, const Ciphertext<DCRTPoly>& ct) {
            Plaintext pt;
            cc->Decrypt(km.getEntityKeys(id).sk, ct, &pt);
            return pt->GetRealPackedValue();
        };
        auto dist = [&](size_t j, size_t row) {
            double s = 0;
            for (uint32_t r = 0; r < features; ++r) s += (X[j][r] - X[row][r]) * (X[j][r] - X[row][r]);
            return s / features;
        };
        auto dropKeys = [&](const std::string& id) {
            const std::string tag = km.getEntityKeys(id).sk->GetKeyTag();
            CryptoContextImpl<DCRTPoly>::ClearEvalMultKeys(tag);
            CryptoContextImpl<DCRTPoly>::ClearEvalAutomorphismKeys(tag);
        };

        std::vector<std::map<std::string, PackedCandidates>> cand(rows.size());
        std::vector<std::vector<Plain>> model(rows.size());

        // --- data clouds ---
        for (uint32_t i = 0; i < M; ++i) {
            std::vector<size_t> own;
            for (size_t j = i; j < records; j += M) own.push_back(j);
            const auto pk = km.getPublicKey(names[i]);

            if (synthetic) {
                for (size_t q = 0; q < rows.size(); ++q) {
                    std::vector<size_t> ord = own;
                    std::stable_sort(ord.begin(), ord.end(),
                                     [&](size_t a, size_t b) { return dist(a, rows[q]) < dist(b, rows[q]); });
                    Plain p(n);
                    for (uint32_t j = 0; j < kKout; ++j) {
                        p.d[j] = dist(ord[j], rows[q]);
                        p.y[lab[ord[j]]][j] = 1.0;
                    }
                    std::vector<double> d(slots);
                    for (uint32_t s = 0; s < slots; ++s) d[s] = p.d[s % n];
                    const auto pkc = km.getPublicKey("Coordinator");
                    PackedCandidates out;
                    out.ct_d = cc->Compress(enc(pkc, d), 2);
                    for (uint32_t l = 0; l < labels; ++l)
                        out.ct_y.push_back(cc->Compress(enc(pkc, topk::LabelSlots(p.y, l, slots)), 2));
                    cand[q][names[i]] = out;
                    model[q].push_back(p);
                }
                continue;
            }

            auto t0 = Clock::now();
            km.generateFHEAuxKeys(names[i], {1, 2, 4, 8, 16, 32, 64, 128, 256, 512});
            km.generateFilterKeys(names[i]);
            const double keygen_s = secs(t0);
            {
                DataCloud cloud(cc, params, pk, names[i]);
                cloud.registerReKey("Coordinator", km.generateReKey(names[i], "Coordinator"));
                t0 = Clock::now();
                std::vector<Ciphertext<DCRTPoly>> cts(own.size());
                for (size_t j = 0; j < own.size(); ++j)
                    cts[j] = cc->Compress(enc(pk, tile(X[own[j]])), DataCloud::kInputTowers);
                Plain data(n);
                std::vector<double> norm(n, 1.0);
                for (size_t j = 0; j < own.size(); ++j) {
                    norm[j] = std::inner_product(X[own[j]].begin(), X[own[j]].end(), X[own[j]].begin(), 0.0) / features;
                    data.y[lab[own[j]]][j] = 1.0;
                }
                std::vector<double> norms(slots);
                for (uint32_t s = 0; s < slots; ++s) norms[s] = norm[s % n];
                std::vector<Ciphertext<DCRTPoly>> ylab;
                for (uint32_t l = 0; l < labels; ++l) ylab.push_back(enc(pk, topk::LabelSlots(data.y, l, slots)));
                cloud.loadPackedData(cts, cc->Compress(enc(pk, norms), DataCloud::kInputTowers), ylab);
                cts.clear();
                std::cout << "keys," << names[i] << ",records," << own.size() << ",keygen_s," << keygen_s
                          << ",data_encrypt_s," << secs(t0) << std::endl;

                for (size_t q = 0; q < rows.size(); ++q) {
                    const PackedCandidates out =
                        cloud.performPackedFilter(querist.encryptQuery(tile(X[rows[q]]), pk), "Coordinator");
                    cand[q][names[i]] = out;

                    Plain p = data;
                    for (size_t j = 0; j < own.size(); ++j) p.d[j] = dist(own[j], rows[q]);
                    runNetwork(p, topk::Network(n, kKout));
                    for (uint32_t j = kKout; j < n; ++j) {
                        p.d[j] = 1.0;
                        for (int c = 0; c < C; ++c) p.y[c][j] = 0.0;
                    }
                    model[q].push_back(p);

                    const auto dv = decrypt("Coordinator", out.ct_d);
                    std::vector<std::vector<double>> yv;
                    for (const auto& ct : out.ct_y) yv.push_back(decrypt("Coordinator", ct));
                    double err_d = 0, err_y = 0;
                    for (uint32_t j = 0; j < kKout; ++j) {
                        err_d = std::max(err_d, std::abs(dv[j] - p.d[j]));
                        for (int c = 0; c < C; ++c)
                            err_y = std::max(err_y, std::abs(yv[c / per][(c % per) * n + j] - p.y[c][j]));
                    }
                    const auto& st = cloud.lastFilterStats();
                    std::cout << "cloud," << names[i] << ",query_row," << rows[q] << ",stages," << st.stages
                              << ",bootstraps," << st.bootstraps << ",distance_s," << st.distance_s << ",filter_s,"
                              << st.filter_s << ",pre_s," << st.pre_s << ",max_err_D_vs_model," << err_d
                              << ",max_err_Y_vs_model," << err_y << std::endl;
                }
            }
            dropKeys(names[i]);
        }

        // --- coordinator and querist ---
        auto t0 = Clock::now();
        km.generateFHEAuxKeys("Coordinator", {1});
        km.generatePackedCoordinatorKeys("Coordinator");
        std::cout << "keys,Coordinator,keygen_s," << secs(t0) << std::endl;
        Coordinator coord(cc, params, km.getPublicKey("Coordinator"), "Coordinator");
        coord.registerFinalReKey("Querist", km.generateReKey("Coordinator", "Querist"));

        uint32_t span = 2;
        while (span < M * kKout || span < 2 * K) span *= 2;
        int agree = 0;
        for (size_t q = 0; q < rows.size(); ++q) {
            t0 = Clock::now();
            const auto result = coord.aggregateAndVotePacked(cand[q], "Querist");
            const double total_s = secs(t0);

            Plain all(n);
            for (uint32_t i = 0; i < M; ++i)
                for (uint32_t j = 0; j < kKout; ++j) {
                    all.d[i * kKout + j] = model[q][i].d[j];
                    for (int c = 0; c < C; ++c) all.y[c][i * kKout + j] = model[q][i].y[c][j];
                }
            runNetwork(all, topk::Network(span, span / 2));
            std::vector<double> v_model(C, 0.0), v_exact(C, 0.0);
            for (int j = 0; j < K; ++j)
                for (int c = 0; c < C; ++c) v_model[c] += all.y[c][j];
            std::vector<size_t> ord(records);
            std::iota(ord.begin(), ord.end(), 0);
            std::stable_sort(ord.begin(), ord.end(),
                             [&](size_t a, size_t b) { return dist(a, rows[q]) < dist(b, rows[q]); });
            for (int j = 0; j < K; ++j) v_exact[lab[ord[j]]] += 1;

            const auto vv = decrypt("Coordinator", coord.last_votes);
            double err_v = 0, other = 0;
            for (size_t s = 0; s < vv.size(); ++s) {
                if (s < C) err_v = std::max(err_v, std::abs(vv[s] - v_model[s]));
                else other = std::max(other, std::abs(vv[s]));
            }
            const auto rv = decrypt("Querist", result);
            const std::vector<double> out(rv.begin(), rv.begin() + C);
            const int got = win(out);
            double dev = 0;
            for (int c = 0; c < C; ++c) dev = std::max(dev, std::abs(out[c] - (c == got ? 1.0 : 0.0)));
            agree += got == win(v_exact);

            const auto& st = coord.lastMergeStats();
            std::cout << "coord,query_row," << rows[q] << ",stages," << st.stages << ",bootstraps," << st.bootstraps
                      << ",sort_s," << st.sort_s << ",vote_s," << st.vote_s << ",pre_s," << st.pre_s << ",total_s,"
                      << total_s << ",max_err_votes_vs_model," << err_v << ",max_abs_other_vote_slots," << other
                      << std::endl;
            std::cout << "result,query_row," << rows[q] << ",encrypted," << got << ",max_dev_from_onehot," << dev
                      << ",model," << win(v_model) << ",exact_knn," << win(v_exact) << ",true_label," << lab[rows[q]];
            for (int c = 0; c < C; ++c)
                if (std::abs(v_model[c]) > 0.05 || v_exact[c] > 0)
                    std::cout << ",votes" << c << "=" << vv[c] << "/" << v_model[c] << "/" << v_exact[c];
            std::cout << std::endl;
        }
        std::cout << "summary,label_matches_exact_knn," << agree << "/" << rows.size() << std::endl;
    } catch (const std::exception& e) {
        std::cerr << "FATAL: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
