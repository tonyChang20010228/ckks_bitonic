// src/test_quick_select_core.cpp
#include "openfhe.h"
#include <iostream>
#include <vector>
#include <random>
#include <iomanip>

using namespace lbcrypto;

// --------------------------------------------------------
// 複製我們改良過的 ApproxLT (使用複合多項式)
// --------------------------------------------------------
Ciphertext<DCRTPoly> EvaluateOddPoly(
    Ciphertext<DCRTPoly> ct_x, 
    const std::vector<double>& coeffs,
    const CryptoContext<DCRTPoly>& cc) 
{
    auto ct_x2 = cc->EvalMult(ct_x, ct_x);
    ct_x2 = cc->Relinearize(ct_x2);
    ct_x2 = cc->Rescale(ct_x2); 

    auto ct_term = ct_x; 
    Ciphertext<DCRTPoly> ct_result;

    for (size_t i = 0; i < coeffs.size(); ++i) {
        auto ct_part = cc->EvalMult(ct_term, coeffs[i]);
        if (i == 0) ct_result = ct_part;
        else ct_result = cc->EvalAdd(ct_result, ct_part);

        if (i < coeffs.size() - 1) {
            ct_term = cc->EvalMult(ct_term, ct_x2);
            ct_term = cc->Relinearize(ct_term);
            ct_term = cc->Rescale(ct_term); 
        }
    }
    return ct_result;
}

// src/test_quick_select_core.cpp

Ciphertext<DCRTPoly> TestApproxLT(
    Ciphertext<DCRTPoly> ct_a,
    Ciphertext<DCRTPoly> ct_b,
    const CryptoContext<DCRTPoly>& cc,
    int depth)
{
    // 1. z = a - b
    auto ct_z = cc->EvalSub(ct_a, ct_b);

    // 2. Normalization (略)
    
    // 3. Composition Iteration 
    // ★★★ 修改這裡：將迭代次數增加到 6 ★★★
    std::vector<double> coeffs_deg3 = {1.5, -0.5}; 
    auto ct_curr = ct_z;
    
    // 原本是 i < 2，改為 i < 6 以確保 0.1 這種小差距也能被拉開
    int max_iter = 6; 

    for(int i=0; i < max_iter; ++i) {
        // 安全檢查：保留最後 3 層做後續運算，若深度不夠就提早停
        if(ct_curr->GetLevel() > depth - 4) { 
            std::cout << "Warning: Iteration stopped early at round " << i << " due to depth limit." << std::endl;
            break; 
        }
        ct_curr = EvaluateOddPoly(ct_curr, coeffs_deg3, cc);
    }

    // 4. Result = 0.5 * (1 - sgn(z))
    std::vector<double> ones(ct_a->GetSlots(), 1.0);
    auto ct_one = cc->Encrypt(cc->KeyGen().publicKey, cc->MakeCKKSPackedPlaintext(ones));
    
    auto ct_res = cc->EvalSub(1.0, ct_curr);
    ct_res = cc->EvalMult(ct_res, 0.5);
    
    return ct_res;
}

int main() {
    std::cout << "\n--- Verifying Quick Select Core Logic (Compare & Filter) ---" << std::endl;

    // 1. 參數設定
    CCParams<CryptoContextCKKSRNS> parameters;
    parameters.SetMultiplicativeDepth(20); 
    parameters.SetScalingModSize(40);
    parameters.SetRingDim(16384);
    parameters.SetSecurityLevel(HEStd_NotSet);

    CryptoContext<DCRTPoly> cc = GenCryptoContext(parameters);
    cc->Enable(PKE);
    cc->Enable(KEYSWITCH);
    cc->Enable(LEVELEDSHE);

    auto keys = cc->KeyGen();
    cc->EvalMultKeyGen(keys.secretKey);

    // 2. 準備數據 (模擬 5 個加密距離)
    // 我們想要找出比 Pivot 小的數值
    std::vector<double> distances = {0.8, 0.1, 0.5, 0.2, 0.9}; 
    double pivot_val = 0.4; // Pivot 設定為 0.4

    // 預期結果: 0.1 和 0.2 應該被保留 (Mask=1)，其他應該被過濾 (Mask=0)
    
    size_t n = distances.size();
    Plaintext pt_data = cc->MakeCKKSPackedPlaintext(distances);
    auto ct_data = cc->Encrypt(keys.publicKey, pt_data);

    // 製作 Pivot 密文 (全都是 0.4)
    std::vector<double> pivots(n, pivot_val);
    Plaintext pt_pivot = cc->MakeCKKSPackedPlaintext(pivots);
    auto ct_pivot = cc->Encrypt(keys.publicKey, pt_pivot);

    std::cout << "Data: [0.8, 0.1, 0.5, 0.2, 0.9]" << std::endl;
    std::cout << "Pivot: " << pivot_val << std::endl;
    std::cout << "---------------------------------" << std::endl;

    // 3. 執行比較 (ApproxLT)
    // Mask[i] = 1 if Data[i] < Pivot, else 0
    std::cout << "Computing Mask (Data < Pivot)..." << std::endl;
    auto ct_mask = TestApproxLT(ct_data, ct_pivot, cc, 20);

    // 4. 執行過濾 (Masking)
    // Filtered = Data * Mask + Dummy * (1 - Mask)
    // 這裡我們簡單做：Filtered = Data * Mask (不符合的會變成 0)
    // 在真實 Quick Select 中，不符合的通常會變成一個極大值 (Dummy)，以免干擾後續排序
    auto ct_filtered = cc->EvalMult(ct_data, ct_mask);
    ct_filtered = cc->Relinearize(ct_filtered);
    ct_filtered = cc->Rescale(ct_filtered);

    // 5. 解密驗證
    Plaintext pt_mask_res;
    cc->Decrypt(keys.secretKey, ct_mask, &pt_mask_res);
    pt_mask_res->SetLength(n);
    auto vec_mask = pt_mask_res->GetRealPackedValue();

    Plaintext pt_filtered_res;
    cc->Decrypt(keys.secretKey, ct_filtered, &pt_filtered_res);
    pt_filtered_res->SetLength(n);
    auto vec_filtered = pt_filtered_res->GetRealPackedValue();

    // 6. 輸出結果
    std::cout << std::fixed << std::setprecision(4);
    std::cout << "Index\t Data\t Mask (Expect 1 if < 0.4)\t Filtered Result" << std::endl;
    
    bool success = true;
    for(size_t i=0; i<n; ++i) {
        double val = distances[i];
        double mask = vec_mask[i];
        double res = vec_filtered[i];
        
        std::cout << i << "\t " << val << "\t " << mask << "\t\t " << res << std::endl;

        // 簡單驗證
        if (val < pivot_val) {
            if (mask < 0.8) success = false; // 應該接近 1
        } else {
            if (mask > 0.2) success = false; // 應該接近 0
        }
    }

    if(success) {
        std::cout << "\n[SUCCESS] Quick Select Core Logic verified!" << std::endl;
        std::cout << "Smaller elements (0.1, 0.2) were correctly identified and kept." << std::endl;
    } else {
        std::cout << "\n[FAILURE] Precision issues or logic error in ApproxLT." << std::endl;
    }

    return 0;
}