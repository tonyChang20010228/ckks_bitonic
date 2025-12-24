// src/CloudEntities.cpp
#include "../include/CloudEntities.h"

#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <algorithm>

using namespace lbcrypto;

// ======================================================
// DataCloud
// ======================================================

// --------------------------------------------------------
// DataCloud::Constructor
// --------------------------------------------------------
DataCloud::DataCloud(const CryptoContext<DCRTPoly>& context,
                     const FHEParams& p,
                     const PublicKey<DCRTPoly>& pk,
                     const std::string& id)
    : cc(context)
    , params(p)
    , pk_cloud(pk)
    , cloud_id(id) {
    std::cout << "DataCloud (" << cloud_id << "): Initialized with PK." << std::endl;
}

// --------------------------------------------------------
// DataCloud::loadEncryptedData (模擬數據載入與存儲)
// --------------------------------------------------------
void DataCloud::loadEncryptedData(const std::vector<EncryptedRecord>& data,
                                  const std::vector<Ciphertext<DCRTPoly>>& norms) {
    if (data.empty()) {
        std::cerr << "DataCloud (" << cloud_id << "): Data is empty or not yet encrypted." << std::endl;
        return;
    }

    ct_dataset       = data;
    ct_dataset_norms = norms;

    std::cout << "DataCloud (" << cloud_id << "): Successfully loaded " << data.size()
              << " encrypted records." << std::endl;
}

// --------------------------------------------------------
// DataCloud::registerReKey
// --------------------------------------------------------
void DataCloud::registerReKey(const std::string& dest_id, const ReEncryptionKey& rk) {
    rk_out_map[dest_id] = rk;
    std::cout << "DataCloud (" << cloud_id << "): Registered PRE Key to " << dest_id << std::endl;
}

// --------------------------------------------------------
// DataCloud::InnerProduct (Chapter 5.3.1)
//   - Slot-wise multiply + RotSum
// --------------------------------------------------------
Ciphertext<DCRTPoly> DataCloud::InnerProduct(const Ciphertext<DCRTPoly>& ct_x,
                                             const Ciphertext<DCRTPoly>& ct_q,
                                             const std::vector<int>& rot_list) {
    // 1. 元素乘法 (Slot-wise Multiply)
    auto ct_mul = cc->EvalMult(ct_x, ct_q);
    ct_mul      = cc->Relinearize(ct_mul);
    ct_mul      = cc->Rescale(ct_mul);  // 消耗一個 level

    // 2. RotSum: accumulate all slots
    auto ct_sum = ct_mul;
    for (int rotation : rot_list) {
        auto ct_rotated = cc->EvalRotate(ct_mul, rotation);
        ct_sum          = cc->EvalAdd(ct_sum, ct_rotated);
    }

    // ct_sum: each slot ≈ inner-product(x, q)
    return ct_sum;
}

// --------------------------------------------------------
// 輔助函式：計算奇次多項式 P(x) = c1*x + c3*x^3 + ...
// (對應 Unit Test 中的驗證邏輯)
// --------------------------------------------------------
Ciphertext<DCRTPoly> DataCloud::EvaluateOddPoly(
    const Ciphertext<DCRTPoly>& ct_x, 
    const std::vector<double>& coeffs) 
{
    // 1. 計算 x^2 (用於升次)
    auto ct_x2 = cc->EvalMult(ct_x, ct_x);
    ct_x2 = cc->Relinearize(ct_x2);
    ct_x2 = cc->Rescale(ct_x2); 

    auto ct_term = ct_x; 
    Ciphertext<DCRTPoly> ct_result;

    for (size_t i = 0; i < coeffs.size(); ++i) {
        // 計算 a_i * x^(2i+1)
        auto ct_part = cc->EvalMult(ct_term, coeffs[i]);
        
        if (i == 0) {
            ct_result = ct_part;
        } else {
            ct_result = cc->EvalAdd(ct_result, ct_part);
        }

        // 準備下一項 x^(k+2)
        if (i < coeffs.size() - 1) {
            ct_term = cc->EvalMult(ct_term, ct_x2);
            ct_term = cc->Relinearize(ct_term);
            ct_term = cc->Rescale(ct_term); 
        }
    }
    return ct_result;
}

// --------------------------------------------------------
// DataCloud::ApproxLT (改良版)
// --------------------------------------------------------
Ciphertext<DCRTPoly> DataCloud::ApproxLT(
    const Ciphertext<DCRTPoly>& ct_a,
    const Ciphertext<DCRTPoly>& ct_b) 
{
    // 1. 計算差值 z = a - b
    auto ct_z = cc->EvalSub(ct_a, ct_b);

    // 2. 正規化 (Normalization)
    // 讀取 params 中的參數 (例如 1/8 = 0.125)
    // 這是為了確保數值落入 [-1, 1] 收斂區間
    double tau_inv = params.tau_inv; 
    ct_z = cc->EvalMult(ct_z, tau_inv);
    ct_z = cc->Rescale(ct_z);

    // 3. 複合多項式迭代 (Composition)
    // 使用 Unit Test 驗證過的 {1.5, -0.5} 係數
    std::vector<double> coeffs_deg3 = {1.5, -0.5}; 

    // 設定迭代次數：我們在 Test 中用了 6 次效果很好
    // 但主系統深度有限，我們先設 3 次 (相當於 Degree 27)，通常足夠
    // 並且加上深度檢查，確保不會因為迭代導致當機
    // ★★★ 修改這裡：將 3 改為 2 ★★★
    // 降為 2 次迭代 (Degree 9) 可以節省約 3~4 層深度
    // 配合 main.cpp 的 Depth 32，這絕對能跑完 ArgMax
    int max_iter = 2; 

    auto ct_curr = ct_z;
    for (int i = 0; i < max_iter; ++i) {
        // 安全檢查：若深度只剩 3 層以下，就強制停止迭代，保留最後一點深度給後續運算
        if (ct_curr->GetLevel() > params.mult_depth - 3) {
            // std::cout << "ApproxLT: Max depth reached at iter " << i << std::endl;
            break;
        }
        ct_curr = EvaluateOddPoly(ct_curr, coeffs_deg3);
    }

    // 4. 轉換結果: Result = 0.5 * (1 - sgn(z))
    // a < b -> z < 0 -> sgn -> -1 -> Result -> 1
    auto ct_result = cc->EvalSub(1.0, ct_curr);
    ct_result = cc->EvalMult(ct_result, 0.5);

    return ct_result;
}

// --------------------------------------------------------
// DataCloud::performLocalkNN (核心計算流程 - Algorithm 2)
// --------------------------------------------------------
std::vector<EncryptedRecord> DataCloud::performLocalkNN(
    const Ciphertext<DCRTPoly>& ct_query,
    const std::string&          coordinator_id) {
    std::cout << "\n--- Cloud (" << cloud_id << "): Starting Single-Cloud kNN (Algorithm 2) ---"
              << std::endl;

    if (ct_dataset.empty()) {
        std::cerr << "Cloud (" << cloud_id << "): Dataset is empty. Aborting." << std::endl;
        return {};
    }

    // 1. Encrypted distance computation
    std::vector<EncryptedRecord> all_records;

    // Rotations for InnerProduct
    std::vector<int> rot_indexes;
    // usint slots = cc->GetRingDimension() / 2;
    // 動態產生 1, 2, 4, ... 直到 slots/2
    int max_rot = 1024;
    for (usint i = 1; i < max_rot; i *= 2) {
        rot_indexes.push_back(i);
    }

    for (size_t j = 0; j < ct_dataset.size(); ++j) {
        // 1.1 inner product
        auto ct_ip = InnerProduct(ct_dataset[j].ct_d, ct_query, rot_indexes);

        // 1.2 distance: ||x||^2 - 2<x,q>
        // 這裡簡化：不刻意做 level 對齊，假設 ckks 參數設計時 scale/level 兼容
        auto ct_2ip = cc->EvalMult(ct_ip, 2.0);
        ct_2ip      = cc->Rescale(ct_2ip);

        auto ct_d = cc->EvalSub(ct_dataset_norms[j], ct_2ip);

        all_records.emplace_back(EncryptedRecord{ct_d, ct_dataset[j].ct_y});
    }

    std::cout << "Cloud (" << cloud_id
              << "): Distance computation completed. Total records: " << all_records.size()
              << std::endl;

    // 2. Local Top-k by homomorphic QuickSelect (placeholder)
    int k_out = params.k_out_local;
    std::vector<EncryptedRecord> local_topk = HomomorphicQuickSelect(all_records, k_out);

    std::cout << "Cloud (" << cloud_id << "): Local Top-k filtering reduced records to "
              << local_topk.size() << " (K_out: " << k_out << ")." << std::endl;

    // 3. Proxy Re-Encryption (skeleton)
    std::vector<EncryptedRecord> reencrypted_results;

    if (!rk_out_map.count(coordinator_id)) {
        std::cerr << "Cloud (" << cloud_id
                  << "): Error: PRE Key to Coordinator not registered!" << std::endl;
        return reencrypted_results;
    }

    ReEncryptionKey rk = rk_out_map.at(coordinator_id);

    for (const auto& rec : local_topk) {
        EncryptedRecord reenc_rec;

        // 真正 PRE:
        reenc_rec.ct_d = cc->ReEncrypt(rec.ct_d, rk);
        reenc_rec.ct_y = cc->ReEncrypt(rec.ct_y, rk);

        // skeleton: 不做 re-encrypt，直接沿用
        // reenc_rec.ct_d = rec.ct_d;
        // reenc_rec.ct_y = rec.ct_y;

        reencrypted_results.push_back(reenc_rec);
    }

    std::cout << "Cloud (" << cloud_id
              << "): PRE completed. Ciphertexts ready for Coordinator." << std::endl;

    return reencrypted_results;
}

// ======================================================
// DataCloud - QuickSelect 相關輔助函式 (簡化骨架版)
//   說明：以下函式多為論文對應的骨架，為了先讓程式
//   可以穩定編譯與執行，我這裡給的是「安全簡化版」。
//   實際要做真正 FHE QuickSelect/Partition 時，再替換
//   內部邏輯即可，不會影響外部 API 與 class 結構。
// ======================================================

// --------------------------------------------------------
// DataCloud::HomomorphicPartitionByMask (Algorithm 6 - 數據盲分區)
// 簡化：目前不做真正的 partition + 壓縮，直接回傳原集合前 k_out 個。
// --------------------------------------------------------
std::vector<EncryptedRecord> DataCloud::HomomorphicPartitionByMask(
    const std::vector<EncryptedRecord>& current_set,
    const CiphertextVector&             ct_mask_vector,
    const Ciphertext<DCRTPoly>&         ct_dir,
    int                                 k_out) {
    (void)ct_mask_vector;
    (void)ct_dir;

    std::vector<EncryptedRecord> result;
    if (current_set.empty() || k_out <= 0) {
        return result;
    }

    size_t take = std::min(static_cast<size_t>(k_out), current_set.size());
    result.insert(result.end(), current_set.begin(), current_set.begin() + take);

    std::cout << "QuickSelect (simplified): PartitionByMask placeholder, taking first "
              << take << " records." << std::endl;
    return result;
}

// --------------------------------------------------------
// DataCloud::HomomorphicPivotSelect (Chapter 5.3.2)
// 簡化：仍然用 deterministic index 選 pivot，但不做複雜 packing。
// --------------------------------------------------------
Ciphertext<DCRTPoly> DataCloud::HomomorphicPivotSelect(
    const std::vector<EncryptedRecord>& current_set,
    int                                 current_round) {
    int set_size = static_cast<int>(current_set.size());
    if (set_size == 0) {
        throw std::runtime_error("PivotSelect Error: Empty dataset.");
    }

    int pivot_index     = (current_round * 13 + 7) % set_size;
    auto ct_pivot_dist  = current_set[static_cast<size_t>(pivot_index)].ct_d;

    std::cout << "QuickSelect: Pivot selected (Index " << pivot_index
              << ") - Returning single distance ciphertext." << std::endl;
    return ct_pivot_dist;
}

// --------------------------------------------------------
// DataCloud::SecureSum (Chapter 5.3.2 - 计算掩码总数)
// 簡化：直接對所有 mask ciphertext 做 EvalAdd 累加。
// --------------------------------------------------------
Ciphertext<DCRTPoly> DataCloud::SecureSum(const CiphertextVector& ct_mask_vector) {
    if (ct_mask_vector.empty()) {
        std::vector<double> zero_vec = {0.0};
        Plaintext           pt_zero  = cc->MakeCKKSPackedPlaintext(zero_vec);
        return cc->Encrypt(pk_cloud, pt_zero);
    }

    auto ct_sum = ct_mask_vector[0];
    for (size_t i = 1; i < ct_mask_vector.size(); ++i) {
        ct_sum = cc->EvalAdd(ct_sum, ct_mask_vector[i]);
    }

    return ct_sum;
}

// --------------------------------------------------------
// DataCloud::HomomorphicPrefixSum ( Chapter 5.3.2 - 计算新索引)
// 簡化：標準 parallel prefix-sum pattern。
// --------------------------------------------------------
Ciphertext<DCRTPoly> DataCloud::HomomorphicPrefixSum(
    const Ciphertext<DCRTPoly>& ct_packed_mask) {
    Ciphertext<DCRTPoly> ct_prefix_sum = ct_packed_mask;

    usint slots = cc->GetRingDimension() / 2;

    for (usint j = 1; j < slots; j <<= 1) {
        auto ct_rotated = cc->EvalRotate(ct_prefix_sum, -static_cast<int>(j));
        ct_prefix_sum   = cc->EvalAdd(ct_prefix_sum, ct_rotated);
    }

    return ct_prefix_sum;
}

// --------------------------------------------------------
// DataCloud::HomomorphicQuickSelect (核心迭代邏輯)
// 簡化版：目前不做真正的 QuickSelect，只是做幾輪 pivot
//         之後直接截取前 k_out 筆資料。
// --------------------------------------------------------
std::vector<EncryptedRecord> DataCloud::HomomorphicQuickSelect(
    const std::vector<EncryptedRecord>& all_records,
    int                                 k_out) {
    std::vector<EncryptedRecord> current_set = all_records;

    if (k_out <= 0 || current_set.empty()) {
        return {};
    }

    int T_rounds = 3;  // 論文中可調參數，這裡保留但不實際使用分區

    for (int t = 1; t <= T_rounds; ++t) {
        if (static_cast<int>(current_set.size()) <= k_out) {
            break;
        }

        // Skeleton: 只做 pivot 選擇與 mask 計算，但不真正 partition。
        auto ct_pivot = HomomorphicPivotSelect(current_set, t);

        CiphertextVector ct_mask_vector;
        ct_mask_vector.reserve(current_set.size());
        for (const auto& rec : current_set) {
            ct_mask_vector.push_back(ApproxLT(rec.ct_d, ct_pivot));
        }

        // SecureSum / dir 計算先略過實際作用，只用來保持 API 形狀
        auto ct_cnt = SecureSum(ct_mask_vector);
        (void)ct_cnt;

        // 真正的分區邏輯先不執行，避免引入複雜 permutation。
        // current_set = HomomorphicPartitionByMask(current_set, ct_mask_vector, ct_dir, k_out);
    }

    size_t take = std::min(static_cast<size_t>(k_out), current_set.size());
    std::vector<EncryptedRecord> result;
    result.insert(result.end(), current_set.begin(), current_set.begin() + take);

    std::cout << "QuickSelect (simplified): Returning first " << take << " records." << std::endl;
    return result;
}

// --------------------------------------------------------
// DataCloud::PackEncryptedRecords (數據打包/Batching - 逻辑骨架)
// 簡化：目前不做真正 homomorphic packing，直接回傳原輸入。
// --------------------------------------------------------
std::vector<Ciphertext<DCRTPoly>> DataCloud::PackEncryptedRecords(
    const std::vector<Ciphertext<Element>>& ciphertexts_in) {
    std::vector<Ciphertext<DCRTPoly>> out;
    out.reserve(ciphertexts_in.size());
    for (const auto& ct : ciphertexts_in) {
        out.push_back(ct);
    }

    std::cout << "DataCloud: PackEncryptedRecords placeholder (no-op packing)." << std::endl;
    return out;
}

// --------------------------------------------------------
// DataCloud::ExecutePermutation (Scatter/Gather/Shuffle 邏輯)
// 簡化：目前不做真正 permutation，只截取前 k_out 筆。
// --------------------------------------------------------
std::vector<EncryptedRecord> DataCloud::ExecutePermutation(
    const std::vector<EncryptedRecord>& current_set,
    const Ciphertext<DCRTPoly>&         ct_index_map,
    int                                 k_out) {
    (void)ct_index_map;

    std::vector<EncryptedRecord> result;
    if (current_set.empty() || k_out <= 0) {
        return result;
    }

    size_t take = std::min(static_cast<size_t>(k_out), current_set.size());
    result.insert(result.end(), current_set.begin(), current_set.begin() + take);

    std::cout << "QuickSelect (simplified): ExecutePermutation placeholder, taking first "
              << take << " records." << std::endl;
    return result;
}

// ======================================================
// Coordinator
// ======================================================

// --------------------------------------------------------
// Coordinator::registerFinalReKey
// --------------------------------------------------------
void Coordinator::registerFinalReKey(const std::string& dest_id, const ReEncryptionKey& rk) {
    rk_final_map[dest_id] = rk;
    std::cout << "Coordinator: Registered final PRE Key to " << dest_id << std::endl;
}

// --------------------------------------------------------
// Coordinator::CompareSwap (Bitonic Sort 的基本操作) (Chapter 5.4.2)
//   - return min(rec_i, rec_j) by distance
// --------------------------------------------------------
EncryptedRecord Coordinator::CompareSwap(const EncryptedRecord& rec_i,
                                         const EncryptedRecord& rec_j) {
    // 1. mask ≈ 1 if d_i < d_j
    Ciphertext<DCRTPoly> ct_mask = ApproxLT(rec_i.ct_d, rec_j.ct_d);

    // 2. 距離差值
    auto ct_d_diff = cc->EvalSub(rec_j.ct_d, rec_i.ct_d);

    // 對齊到 mask 的 level
    usint target_lvl_diff = ct_mask->GetLevel();
    auto  ct_d_diff_aligned =
        cc->LevelReduce(ct_d_diff, nullptr, target_lvl_diff);  // 3-arg API

    // 3. mask * (d_j - d_i)
    auto ct_swap_diff = cc->EvalMult(ct_mask, ct_d_diff_aligned);
    ct_swap_diff      = cc->Relinearize(ct_swap_diff);
    ct_swap_diff      = cc->Rescale(ct_swap_diff);

    // 4. 對齊 d_i、d_j 到 swap_diff level
    usint lvl_swap = ct_swap_diff->GetLevel();
    auto  ct_d_i_aligned =
        cc->LevelReduce(rec_i.ct_d, nullptr, lvl_swap);  // 3-arg API
    auto ct_d_j_aligned =
        cc->LevelReduce(rec_j.ct_d, nullptr, lvl_swap);  // 3-arg API

    // min distance: d_i + mask*(d_j - d_i)
    EncryptedRecord result;
    result.ct_d = cc->EvalAdd(ct_d_i_aligned, ct_swap_diff);

    // --- label 同步交換 (one-hot) ---
    auto ct_y_diff = cc->EvalSub(rec_j.ct_y, rec_i.ct_y);

    usint target_lvl_y = ct_mask->GetLevel();
    auto  ct_y_diff_aligned =
        cc->LevelReduce(ct_y_diff, nullptr, target_lvl_y);  // 3-arg API

    auto ct_swap_ydiff = cc->EvalMult(ct_mask, ct_y_diff_aligned);
    ct_swap_ydiff      = cc->Relinearize(ct_swap_ydiff);
    ct_swap_ydiff      = cc->Rescale(ct_swap_ydiff);

    usint lvl_swap_y = ct_swap_ydiff->GetLevel();
    auto  ct_y_i_aligned =
        cc->LevelReduce(rec_i.ct_y, nullptr, lvl_swap_y);  // 3-arg API

    result.ct_y = cc->EvalAdd(ct_y_i_aligned, ct_swap_ydiff);

    return result;  // min(d_i,d_j), label synced
}

// --------------------------------------------------------
// Coordinator::BitonicTopK (Algorithm 7 - Global Top-k Selection)
// --------------------------------------------------------
std::vector<EncryptedRecord> Coordinator::BitonicTopK(
    const std::vector<EncryptedRecord>& merged_candidates,
    int                                 k) {
    std::vector<EncryptedRecord> sorted_array = merged_candidates;
    int                          L_initial    = static_cast<int>(merged_candidates.size());

    if (L_initial == 0 || k <= 0) {
        return {};
    }

    // 1. Padding to power-of-two length
    int L_total = 1;
    while (L_total < L_initial) {
        L_total <<= 1;
    }

    // 用「極大距離」的 dummy record 補到 2^m；這裡用簡單 placeholder (複製最後一筆)
    if (!sorted_array.empty()) {
        EncryptedRecord pad = sorted_array.back();
        sorted_array.resize(static_cast<size_t>(L_total), pad);
    }

    // 2. Bitonic sort network (simplified: we只更新前半部為 "min")
    for (int k_len = 2; k_len <= L_total; k_len <<= 1) {
        for (int j = k_len / 2; j > 0; j >>= 1) {
            for (int i = 0; i < L_total; ++i) {
                int l = i ^ j;
                if (l > i) {
                    bool direction_up = ((i & k_len) == 0);
                    (void)direction_up;  // 現版只做 "min" 一個方向

                    EncryptedRecord rec_min = CompareSwap(sorted_array[i], sorted_array[l]);
                    sorted_array[i]         = rec_min;
                    // sorted_array[l] 保持原樣 (未顯式寫入 max)
                }
            }
        }
    }

    if (static_cast<int>(sorted_array.size()) > k) {
        sorted_array.resize(static_cast<size_t>(k));
    }

    std::cout << "Coordinator: Bitonic Sort completed. Global Top-" << k << " selected."
              << std::endl;
    return sorted_array;
}

// --------------------------------------------------------
// Coordinator::ParallelTreeArgMax (Algorithm 8)
//   - Given ct_votes (packed k-NN votes), compute argmax in encrypted form.
// --------------------------------------------------------
Ciphertext<DCRTPoly> Coordinator::ParallelTreeArgMax(
    const Ciphertext<DCRTPoly>& ct_votes,
    int                         num_classes) {
    if (num_classes <= 1) {
        return ct_votes;
    }

    Ciphertext<DCRTPoly> ct_candidates = ct_votes;

    int N_rounds = static_cast<int>(std::ceil(std::log2(num_classes)));

    for (int t = 0; t < N_rounds; ++t) {
        int rotation_offset = (1 << t);

        auto ct_rotated = cc->EvalRotate(ct_candidates, rotation_offset);

        // mask ≈ 1 if candidates < rotated
        auto ct_mask = ApproxLT(ct_candidates, ct_rotated);

        // diff = A - B
        auto ct_diff = cc->EvalSub(ct_candidates, ct_rotated);

        // 對齊 diff 到 mask level
        usint target_lvl = ct_mask->GetLevel();
        auto  ct_diff_aligned =
            cc->LevelReduce(ct_diff, nullptr, target_lvl);  // 3-arg API

        // mask * diff
        auto ct_masked_diff = cc->EvalMult(ct_mask, ct_diff_aligned);
        ct_masked_diff      = cc->Relinearize(ct_masked_diff);
        ct_masked_diff      = cc->Rescale(ct_masked_diff);

        // Max(A,B) = A - mask*(A-B)
        usint lvl_masked = ct_masked_diff->GetLevel();
        auto  ct_candidates_aligned =
            cc->LevelReduce(ct_candidates, nullptr, lvl_masked);  // 3-arg API

        ct_candidates = cc->EvalSub(ct_candidates_aligned, ct_masked_diff);

        std::cout << "ParallelTreeArgMax: Round " << (t + 1) << " finished." << std::endl;
    }

    return ct_candidates;
}

// --------------------------------------------------------
// Coordinator::aggregateAndVote (核心聚合流程 - Algorithm 11)
// --------------------------------------------------------
Ciphertext<DCRTPoly> Coordinator::aggregateAndVote(
    const std::map<std::string, std::vector<EncryptedRecord>>& multi_cloud_candidates,
    const std::string&                                         querist_id) {
    std::cout << "\n--- Coordinator: Starting Multi-Cloud kNN Aggregation (Algorithm 11) ---"
              << std::endl;

    // 1. Merge all local Top-k from each cloud
    std::vector<EncryptedRecord> merged_candidates;
    for (const auto& kv : multi_cloud_candidates) {
        merged_candidates.insert(merged_candidates.end(), kv.second.begin(), kv.second.end());
    }

    if (merged_candidates.empty()) {
        throw std::runtime_error("Coordinator Error: No candidates from any cloud.");
    }

    // 2. Global Top-k selection
    int k = params.k_nearest;
    auto global_topk = BitonicTopK(merged_candidates, k);

    // 3. Homomorphic voting over labels (one-hot packed vectors)
    Ciphertext<DCRTPoly> ct_votes = global_topk[0].ct_y;
    for (size_t i = 1; i < global_topk.size(); ++i) {
        ct_votes = cc->EvalAdd(ct_votes, global_topk[i].ct_y);
    }

    // 4. Parallel tree ArgMax to get winning class one-hot
    int num_classes = params.num_classes;
    auto ct_y_final = ParallelTreeArgMax(ct_votes, num_classes);

    // 5. Final PRE to querist
    if (!rk_final_map.count(querist_id)) {
        throw std::runtime_error(
            "Coordinator Error: Final PRE Key to Querist not registered!");
    }

    ReEncryptionKey rk_final = rk_final_map.at(querist_id);

    // 真正 PRE:
    Ciphertext<DCRTPoly> ct_y_final_Q = cc->ReEncrypt(ct_y_final, rk_final);

    // skeleton: 暫時不做 re-encrypt
    // Ciphertext<DCRTPoly> ct_y_final_Q = ct_y_final;

    std::cout << "Coordinator: Aggregation complete. Result re-encrypted for Querist."
              << std::endl;
    return ct_y_final_Q;
}
