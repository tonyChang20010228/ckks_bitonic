// exp/comm_level.cpp
// How small can a candidate (distance, one-hot label) get if the cloud compresses it before PRE?
// For each tower count: Compress -> ReEncrypt(cloud -> coordinator) -> serialize -> decrypt and compare,
// plus one squaring at the coordinator to show the remaining level is usable.
// Usage: comm_level <digits.csv> [records=100]
// Same encoding and distance steps as DataCloud::performLocalkNN (period-1024 tiling, ||x||^2 - 2<x,q>).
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
#include <sstream>
#include <string>
#include <vector>

// InnerProduct is not public; expose it for this translation unit only.
#define private public
#define protected public
#include "../include/CloudEntities.h"
#include "../include/KeyManager.h"
#undef private
#undef protected

using Clock = std::chrono::steady_clock;
static double secs(Clock::time_point a) { return std::chrono::duration<double>(Clock::now() - a).count(); }

static size_t ctBytes(const Ciphertext<DCRTPoly>& ct) {
    std::stringstream ss;
    Serial::Serialize(ct, ss, SerType::BINARY);
    return ss.str().size();
}
static size_t towers(const Ciphertext<DCRTPoly>& ct) { return ct->GetElements()[0].GetNumOfElements(); }

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: comm_level <digits.csv> [records]\n";
        return 2;
    }
    const int N = argc > 2 ? std::stoi(argv[2]) : 100;

    std::vector<std::vector<double>> X;
    std::vector<int> y;
    std::ifstream f(argv[1]);
    for (std::string line; std::getline(f, line);) {
        std::stringstream ss(line);
        std::string tok;
        std::getline(ss, tok, ',');
        y.push_back(std::stoi(tok));
        std::vector<double> x;
        while (std::getline(ss, tok, ',')) x.push_back(std::stod(tok));
        X.push_back(x);
    }
    if ((int)X.size() <= N) {
        std::cerr << "not enough rows in " << argv[1] << "\n";
        return 2;
    }

    FHEParams params;
    params.ring_dim = 16384;
    params.scale_bits = 50;
    params.mult_depth = 21;
    params.num_classes = 10;
    KeyManager km(params);
    auto cc = km.getContext();
    const int slots = cc->GetRingDimension() / 2;
    km.generateSingleKeyPair("Coordinator", true);
    km.generateSingleKeyPair("Cloud0", true);
    ReEncryptionKey rk = km.generateReKey("Cloud0", "Coordinator");
    DataCloud cloud(cc, params, km.getPublicKey("Cloud0"), "Cloud0");

    auto st = std::dynamic_pointer_cast<CryptoParametersRNS>(cc->GetCryptoParameters())->GetScalingTechnique();
    std::cout << "# ring=16384 scale=50 depth=21 HYBRID, records=" << N << ", scaling_technique=" << st << "\n";

    auto enc = [&](const std::vector<double>& v) {
        return cc->Encrypt(km.getPublicKey("Cloud0"), cc->MakeCKKSPackedPlaintext(v));
    };
    auto tile = [&](const std::vector<double>& v) {
        std::vector<double> out(slots, 0.0);
        for (int s = 0; s < slots; ++s)
            if (s % 1024 < (int)v.size()) out[s] = v[s % 1024];
        return out;
    };
    std::vector<int> rot;
    for (int i = 1; i < 1024; i *= 2) rot.push_back(i);

    const std::vector<double>& qx = X.back();
    auto ct_q = enc(tile(qx));
    std::vector<EncryptedRecord> recs;
    std::vector<std::vector<double>> truth_d, truth_y;
    for (int j = 0; j < N; ++j) {
        double norm = 0, ip = 0;
        for (size_t i = 0; i < X[j].size(); ++i) {
            norm += X[j][i] * X[j][i];
            ip += X[j][i] * qx[i];
        }
        std::vector<double> onehot(slots, 0.0);
        onehot[y[j]] = 1.0;
        auto ct_ip = cloud.InnerProduct(enc(tile(X[j])), ct_q, rot);
        auto ct_2ip = cc->Rescale(cc->EvalMult(ct_ip, 2.0));
        auto ct_d = cc->EvalSub(enc(std::vector<double>(slots, norm)), ct_2ip);
        recs.push_back({ct_d, enc(onehot)});
        truth_d.push_back(std::vector<double>(slots, norm - 2 * ip));
        truth_y.push_back(onehot);
    }
    std::cout << "# towers before any compression: distance=" << towers(recs[0].ct_d)
              << " label=" << towers(recs[0].ct_y) << "\n";
    auto lr = cc->LevelReduce(recs[0].ct_y, nullptr, 10);
    std::cout << "# LevelReduce(label, 10 levels): towers " << towers(recs[0].ct_y) << " -> " << towers(lr) << "\n";

    // max |decrypted - truth| over all slots; +inf if not finite
    auto err = [&](const Ciphertext<DCRTPoly>& ct, const std::vector<double>& t) {
        Plaintext pt;
        cc->Decrypt(km.getEntityKeys("Coordinator").sk, ct, &pt);
        pt->SetLength(slots);
        auto v = pt->GetRealPackedValue();
        double e = 0;
        for (int s = 0; s < slots; ++s) {
            double d = std::abs(v[s] - t[s]);
            if (!std::isfinite(d)) return HUGE_VAL;
            e = std::max(e, d);
        }
        return e;
    };

    std::cout << "comm,towers_requested,towers_d,towers_y,bytes_d,bytes_y,bytes_per_candidate,"
                 "max_err_d,max_err_y,failures,max_err_d_squared,t_compress_ms,t_reencrypt_ms\n";
    for (int target : {0, 12, 8, 4, 2, 1}) {  // 0 = no compression (current behaviour)
        double max_d = 0, max_y = 0, max_sq = -1, t_comp = 0, t_pre = 0;
        size_t td = 0, ty = 0, bd = 0, by = 0;
        int failures = 0;
        for (int j = 0; j < N; ++j) {
            try {
                auto d = recs[j].ct_d;
                auto lab = recs[j].ct_y;
                auto ta = Clock::now();
                if (target) {
                    d = cc->Compress(d, target);
                    lab = cc->Compress(lab, target);
                }
                t_comp += secs(ta);
                ta = Clock::now();
                auto rd = cc->ReEncrypt(d, rk);
                auto ry = cc->ReEncrypt(lab, rk);
                t_pre += secs(ta);
                td = towers(rd);
                ty = towers(ry);
                bd = ctBytes(rd);
                by = ctBytes(ry);
                double ed = err(rd, truth_d[j]), ey = err(ry, truth_y[j]);
                max_d = std::max(max_d, ed);
                max_y = std::max(max_y, ey);
                if (ed > 1e-3 || ey > 1e-3) ++failures;
                if (target != 1) {  // one multiplication under the coordinator key (needs at least 2 towers)
                    std::vector<double> sq(truth_d[j]);
                    for (double& v : sq) v *= v;
                    max_sq = std::max(max_sq, err(cc->EvalMult(rd, rd), sq));
                }
            } catch (const std::exception& ex) {
                if (!failures) std::cout << "# first failure at towers=" << target << ": " << ex.what() << "\n";
                ++failures;
            }
        }
        std::cout << "comm," << target << "," << td << "," << ty << "," << bd << "," << by << "," << bd + by << ","
                  << max_d << "," << max_y << "," << failures << "," << max_sq << "," << 1000 * t_comp / N << ","
                  << 1000 * t_pre / N << "\n"
                  << std::flush;
    }
    return 0;
}
