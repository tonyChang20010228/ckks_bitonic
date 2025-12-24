// src/test_approx_lt.cpp
#include "openfhe.h"
#include <iostream>
#include <vector>
#include <cmath>
#include <iomanip>

using namespace lbcrypto;

int main() {
    std::cout << "\n--- OpenFHE ApproxLT (Comparison) Unit Test ---" << std::endl;

    // 1. 設定參數 (需足夠的 Depth 來計算 x^3)
    CCParams<CryptoContextCKKSRNS> parameters;
    parameters.SetMultiplicativeDepth(12); // ApproxLT 需要較深 (x^3 + Rescales)
    parameters.SetScalingModSize(50);      // 較大的 Scale 保持精度
    parameters.SetRingDim(32768);          // 較大的 RingDim 支援深層運算
    parameters.SetSecurityLevel(HEStd_NotSet); // 測試用，略過安全檢查

    CryptoContext<DCRTPoly> cc = GenCryptoContext(parameters);
    cc->Enable(PKE);
    cc->Enable(KEYSWITCH);
    cc->Enable(LEVELEDSHE);

    std::cout << "CKKS Context Initialized. Depth: " << parameters.GetMultiplicativeDepth() << std::endl;

    // 2. 生成金鑰
    auto keys = cc->KeyGen();
    cc->EvalMultKeyGen(keys.secretKey); 
    // ApproxLT 純運算不需要 Rotation Key，除非你要做 Masking

    // 3. 準備測試數據 (a, b)
    // Case 1: 0.3 < 0.5 (Expect ~1.0)
    // Case 2: 0.8 > 0.2 (Expect ~0.0)
    // Case 3: 0.5 == 0.5 (Expect ~0.5)
    std::vector<double> vec_a = {0.3, 0.8, 0.5, -0.5};
    std::vector<double> vec_b = {0.5, 0.2, 0.5, -0.1}; 
    
    Plaintext pt_a = cc->MakeCKKSPackedPlaintext(vec_a);
    Plaintext pt_b = cc->MakeCKKSPackedPlaintext(vec_b);
    
    auto ct_a = cc->Encrypt(keys.publicKey, pt_a);
    auto ct_b = cc->Encrypt(keys.publicKey, pt_b);

    std::cout << "Data Encrypted." << std::endl;

    // 4. 執行 ApproxLT 邏輯 (模擬 CloudEntities::ApproxLT)
    // 參數設定 (論文建議值)
    double alpha1 = 20.0;  // 係數需根據 Range 調整，這裡用簡單係數測試邏輯
    double alpha3 = -10.0; // 示意用，通常需要 Minimax 最佳化係數
    // 為了測試方便，我們直接用 sign(x) 近似函數 f(x) = 1.5x - 0.5x^3 (在 [-1,1] 範圍)
    // Sign(z) ~ 1.5z - 0.5z^3
    // LT(a,b) = 0.5 * (1 - Sign(a-b))
    
    // (A) 計算 Diff = a - b
    auto ct_diff = cc->EvalSub(ct_a, ct_b); // { -0.2, 0.6, 0.0, -0.4 }

    // (B) 為了讓數值落在 [-1, 1] 區間以利多項式近似，通常會除以一個 tau
    // 這裡假設 tau=1.0 (因為我們的數值都很小)
    auto ct_z = ct_diff; 

    // (C) 計算 z^3
    auto ct_z2 = cc->EvalMult(ct_z, ct_z);
    ct_z2 = cc->Relinearize(ct_z2);
    ct_z2 = cc->Rescale(ct_z2); // Depth -1

    // 對齊 z 到 z^2 的層級 (LevelReduce)
    // *注意：OpenFHE 自動處理 LevelReduce 通常足夠，但手動對齊更安全*
    // 這裡我們先讓 OpenFHE 自動處理，若報錯再加 LevelReduce

    auto ct_z3 = cc->EvalMult(ct_z2, ct_z);
    ct_z3 = cc->Relinearize(ct_z3);
    ct_z3 = cc->Rescale(ct_z3); // Depth -1

    // (D) 多項式 P(z) = 1.5 * z - 0.5 * z^3 (簡單的 Sigmoid 近似)
    // 注意：z 和 z^3 現在層級不同，OpenFHE 的 EvalAdd 會嘗試自動對齊
    auto term1 = cc->EvalMult(ct_z, 1.5);
    auto term2 = cc->EvalMult(ct_z3, 0.5); 
    
    // 這裡 term1 需要 Rescale 才能跟 term2 相加嗎？
    // EvalMult(ct, double) 不會改變 Scale，但 EvalMult(ct, ct) 會。
    // 實作上，我們通常會讓 term1 手動 Rescale 或 LevelReduce 來匹配。
    // 為簡化，我們直接依賴 OpenFHE。
    
    auto ct_sign = cc->EvalSub(term1, term2); // 1.5z - 0.5z^3

    // (E) Result = 0.5 * (1 - Sign)
    auto ct_one = cc->EvalAdd(ct_sign, 0.0); // Dummy add to get ciphertext
    // 建立一個全是 1 的密文
    std::vector<double> ones(vec_a.size(), 1.0);
    auto ct_const_one = cc->Encrypt(keys.publicKey, cc->MakeCKKSPackedPlaintext(ones));
    
    // 1 - Sign
    auto ct_res = cc->EvalSub(ct_const_one, ct_sign);
    
    // * 0.5
    ct_res = cc->EvalMult(ct_res, 0.5);

    // 5. 解密驗證
    Plaintext pt_res;
    cc->Decrypt(keys.secretKey, ct_res, &pt_res);
    pt_res->SetLength(vec_a.size());
    std::vector<double> final_vec = pt_res->GetRealPackedValue();

    std::cout << "\n--- Results (ApproxLT) ---" << std::endl;
    std::cout << std::fixed << std::setprecision(4);
    std::cout << "Index\t A\t B\t Diff\t Result (Expect 1 if A < B)" << std::endl;
    for(size_t i=0; i<vec_a.size(); ++i) {
        double diff = vec_a[i] - vec_b[i];
        std::cout << i << "\t" << vec_a[i] << "\t" << vec_b[i] << "\t" << diff << "\t" << final_vec[i] << std::endl;
    }

    return 0;
}