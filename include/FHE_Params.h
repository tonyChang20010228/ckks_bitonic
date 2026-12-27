// include/CPkNN/FHE_Params.h
// include/FHE_Params.h
#pragma once

#include "openfhe.h"


#include <functional>
#include <vector>
#include <map>
#include <string>
#include <iostream>

using namespace lbcrypto;
using Element = DCRTPoly; // 統一 Element 類型

// --------------------------------------------------------
// A. 參數結構：FHEParams
// --------------------------------------------------------

struct FHEParams {
    usint ring_dim=16384;
    int scale_bits=40;
    int mult_depth=20;

    // ApproxLT 校準參數 
    double tau = 1.0;
    double tau_inv = 1.0;
    double alpha1 = 0.999;
    double alpha3 = -0.330;
    
    // 演算法參數
    int k_nearest = 5;
    int k_out_local = 10;
    int num_classes = 3;

    // Public range of the score ||x||^2 - 2<x,q>; the coordinator maps it to [0,1] before sorting.
    // Must be set by the caller (score_hi > score_lo). Scores outside it give wrong results silently.
    double score_lo = 0.0;
    double score_hi = 0.0;

    // Bootstrapping at the coordinator; 0 = off. When on:
    //  * mult_depth is the TOTAL depth = levels wanted after a refresh
    //    + FHECKKSRNS::GetBootstrapDepth(boot_level_budget, UNIFORM_TERNARY), and scale_bits should be 59;
    //  * every vector that may be refreshed (scores, one-hot labels) MUST repeat with period boot_slots,
    //    a power of two >= 2 * num_classes. Otherwise the refresh silently corrupts it.
    uint32_t boot_slots = 0;
    std::vector<uint32_t> boot_level_budget = {4, 4};

    // Comparator of the coordinator's sort. false: gap 0.01, error 0.05, 11 levels per compare-swap.
    // true: gap 0.003, error 0.01, 13 levels, about 4x fewer labels differing from exact k-NN in the
    // plaintext model (exp/sim_soft_sort.py). Needs 13 levels after a bootstrap, or a deeper chain.
    bool fine_comparator = false;

    // Shrink candidates before they leave a data cloud; 0 = send full ciphertexts. When set (>= 2),
    // the cloud maps its scores to [0,1] itself (the range is public), compresses scores and labels to
    // this many towers and re-encrypts; the coordinator then bootstraps them, so boot_slots must be on.
    // Clouds and coordinator must be built from the same value.
    uint32_t send_towers = 0;

    // Slot-packed Bitonic top-K local filter (DataCloud::performPackedFilter), an alternative to the
    // paper's Quick-Select; 0 = off. The value is the number of positions per cloud: a power of two,
    // >= 2 * k_out_local, <= ring_dim / 4, and >= the records of the cloud. When on:
    //  * k_out_local is a power of two >= k_nearest;
    //  * scale_bits 59 and mult_depth = 15 + FHECKKSRNS::GetBootstrapDepth(boot_level_budget, UNIFORM_TERNARY);
    //  * distance_bound is a PUBLIC upper bound of ||x - q||^2 (the number of features for features in
    //    [0,1]). Distances above it give wrong results silently.
    // The result is approximate k-NN: records closer than the comparator resolves are blended.
    uint32_t filter_positions = 0;
    double distance_bound = 0.0;

    // SIMD Bitonic top-K (include/simd_topk.h), the current local filter: DataCloud::performSimdFilter and
    // Coordinator::aggregateAndVoteSimd. 0 = off; call useSimdTopK to switch it on. Features are INTEGERS and
    // distance_bound is the public upper bound of the squared distance, itself an integer.
    uint32_t simd_slots = 0;       // N: positions per cloud, a power of two >= records of the largest cloud
    uint32_t key_space = 0;        // power of two >= total number of records over all clouds
    int simd_iterations = 28;      // compositions of f3 per comparison; checked against the smallest key gap
    uint32_t boot_precision = 18;  // precision argument of the two-iteration bootstrapping
    bool secure = false;           // true: HEStd_128_classic, OpenFHE chooses the ring. false: NOT 128-bit secure

    // The settings measured in simd_topk/RESULTS.md. Set k_out_local (a power of two >= k_nearest), k_nearest and
    // num_classes as well.
    void useSimdTopK(uint32_t slots, uint32_t keys, double bound, bool secure128 = false, usint test_ring = 8192) {
        simd_slots = slots;
        key_space = keys;
        distance_bound = bound;
        secure = secure128;
        ring_dim = secure128 ? 0 : test_ring;
        scale_bits = 59;
        mult_depth = 36;
        boot_level_budget = {3, 3};
        boot_precision = secure128 ? 17 : 18;
    }
};


// --------------------------------------------------------
// B. 數據結構：加密記錄與金鑰
// --------------------------------------------------------

// 加密記錄結構 (Encrypted Record)
struct EncryptedRecord {
    Ciphertext<Element> ct_d; // 使用 Element
    Ciphertext<Element> ct_y; // 使用 Element
};

// Output of the packed local filter: the layout of include/packed_topk.h, positions 0..k_out_local-1
// hold the cloud's nearest records (ascending); all other positions are distance 1 and label 0.
struct PackedCandidates {
    Ciphertext<Element> ct_d;               // distance / distance_bound
    std::vector<Ciphertext<Element>> ct_y;  // one-hot labels, filter_positions per class
};

// Output of DataCloud::performSimdFilter: slots 0..k_out_local-1 hold the cloud's nearest records, keys first ascending
// then descending (the coordinator relies on this); all other slots are 0.
struct SimdCandidates {
    Ciphertext<Element> ct_d;               // keys, see include/simd_topk.h
    std::vector<Ciphertext<Element>> ct_y;  // one ciphertext per class
};

// Feature f of the records -> its ciphertext. A source instead of a vector, so that at 128 bits (about 78 MB per
// ciphertext) the features need not all be in memory at once.
using CiphertextSource = std::function<Ciphertext<Element>(uint32_t)>;

// 實體金鑰結構 (Entity Keys)
struct EntityKeys {
    // 修正：使用 Element 別名，並確保是正確的 OpenFHE 類型
    PublicKey<Element> pk;
    PrivateKey<Element> sk;   // ★ 改成 PrivateKey
    
    // Relinearization Keys 和 Rotation Keys 通常不直接儲存於此，但為了符合您原結構保留
    EvalKey<Element> relin_key; 
    std::map<usint, EvalKey<Element>> rot_keys;
    
    // 輔助函式，用於檢查金鑰是否有效 (修正 pk/sk 檢查)
    bool isValid() const {
        return pk != nullptr && sk != nullptr;
    }
};

// 類型別名，讓程式碼更簡潔
using CiphertextVector = std::vector<Ciphertext<Element>>;
using EncryptedRecordVector = std::vector<EncryptedRecord>;

// 修正：PRE 鍵的 OpenFHE 類型。使用 EvalKey 替換 LPEKey
// LPEKey 在某些 OpenFHE 版本中已被 EvalKey 取代，用於通用的評估金鑰（包含PRE）
using ReEncryptionKey = EvalKey<Element>;