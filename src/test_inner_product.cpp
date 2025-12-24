// src/test_inner_product.cpp
#include "openfhe.h"
#include <iostream>
#include <vector>
#include <cmath>
#include <numeric>

using namespace lbcrypto;

// --------------------------------------------------------
// 輔助函式：RotSum (與你的 CloudEntities::InnerProduct 邏輯一致)
// --------------------------------------------------------
Ciphertext<DCRTPoly> RotSum(
    Ciphertext<DCRTPoly> ct, 
    const CryptoContext<DCRTPoly>& cc) 
{
    // 取得槽位數量 (Ring Dimension / 2)
    usint slots = cc->GetRingDimension() / 2;
    
    // 執行 log2(slots) 次旋轉與加總
    // 例如 slots=4: 
    // 初始: [x0, x1, x2, x3]
    // Rot(1): [x1, x2, x3, x0] -> Add -> [x0+x1, x1+x2, ...]
    // Rot(2): ... -> Add -> [Sum, Sum, Sum, Sum]
    for (usint i = 1; i < slots; i *= 2) {
        auto ct_rot = cc->EvalRotate(ct, i);
        ct = cc->EvalAdd(ct, ct_rot);
    }
    return ct;
}

int main() {
    std::cout << "--- OpenFHE Inner Product / RotSum Unit Test ---" << std::endl;

    // 1. 設定參數 (與你的 FHE_Params 保持一致的邏輯)
    CCParams<CryptoContextCKKSRNS> parameters;
    parameters.SetMultiplicativeDepth(5); // 測試用，深度不需要設太高
    parameters.SetScalingModSize(40);
    parameters.SetRingDim(16384); // 確保足夠的 slots
    
    // ★★★ 新增這一行：關閉安全檢查，強制使用我們指定的 16384 ★★★
    parameters.SetSecurityLevel(HEStd_NotSet);

    CryptoContext<DCRTPoly> cc = GenCryptoContext(parameters);
    cc->Enable(PKE);
    cc->Enable(KEYSWITCH);
    cc->Enable(LEVELEDSHE);
    
    std::cout << "CKKS Context Generated." << std::endl;
    std::cout << "Ring Dimension: " << cc->GetRingDimension() << std::endl;
    usint numSlots = cc->GetRingDimension() / 2;

    // 2. 生成金鑰
    auto keys = cc->KeyGen();
    cc->EvalMultKeyGen(keys.secretKey); // Relinearization Key

    // 生成 Rotation Keys (這是 RotSum 的關鍵！)
    // 我們需要 1, 2, 4, 8... 直到 numSlots/2 的旋轉索引
    std::vector<int> rot_indices;
    for (usint i = 1; i < numSlots; i *= 2) {
        rot_indices.push_back(i);
    }
    cc->EvalRotateKeyGen(keys.secretKey, rot_indices);
    std::cout << "Keys Generated (Public, Secret, Relin, Rotation)." << std::endl;

    // 3. 準備數據 (模擬 Query 和 Dataset Record)
    // 為了方便驗證，我們只填入前幾個數值，其餘補 0
    std::vector<double> v1 = {1.0, 2.0, 3.0, 4.0}; // Query
    std::vector<double> v2 = {0.5, 0.5, 1.0, 1.0}; // Database Record
    
    // 補齊到 numSlots 長度
    v1.resize(numSlots, 0.0);
    v2.resize(numSlots, 0.0);

    // 4. 編碼與加密
    Plaintext pt1 = cc->MakeCKKSPackedPlaintext(v1);
    Plaintext pt2 = cc->MakeCKKSPackedPlaintext(v2);
    
    auto ct1 = cc->Encrypt(keys.publicKey, pt1);
    auto ct2 = cc->Encrypt(keys.publicKey, pt2);

    std::cout << "\n--- Computing Encrypted Inner Product ---" << std::endl;

    // 5. 執行運算: <v1, v2>
    // 5.1 Element-wise Multiplication
    auto ct_mul = cc->EvalMult(ct1, ct2);
    ct_mul = cc->Relinearize(ct_mul); // 減少密文大小
    ct_mul = cc->Rescale(ct_mul);     // 調整 Scale (CKKS 必須)

    // 5.2 RotSum (將所有槽位加總)
    // 此時 ct_mul 的每個槽位是 v1[i]*v2[i]
    // RotSum 後，每個槽位都會變成 Sum(v1*v2)
    auto ct_result = RotSum(ct_mul, cc);

    // 6. 解密驗證
    Plaintext pt_result;
    cc->Decrypt(keys.secretKey, ct_result, &pt_result);
    // 設定輸出精度
    pt_result->SetLength(5); // 只看前 5 個槽位

    // 7. 計算預期結果 (明文)
    double expected_inner_product = 0.0;
    for(size_t i=0; i<numSlots; ++i) {
        expected_inner_product += v1[i] * v2[i];
    }

    std::cout << "\n--- Results ---" << std::endl;
    std::cout << "Expected Inner Product: " << expected_inner_product << std::endl;
    
    // 輸出解密後的前幾個槽位 (理論上每個槽位的值都應該一樣，等於內積結果)
    std::vector<double> final_vec = pt_result->GetRealPackedValue();
    std::cout << "Decrypted Result (Slot 0): " << final_vec[0] << std::endl;

    // 簡單誤差檢查
    if (std::abs(final_vec[0] - expected_inner_product) < 1e-4) {
        std::cout << "SUCCESS: Encrypted computation matches plaintext!" << std::endl;
    } else {
        std::cout << "FAILURE: Result mismatch!" << std::endl;
    }

    return 0;
}