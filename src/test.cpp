#include "openfhe.h" 
#include <iostream>
#include <vector>
#include <map>
#include <algorithm>

using namespace lbcrypto;

// --- 結構定義 (與先前一致) ---

struct FHEParams {
    usint ring_dim = 16384;      // N = 2^14
    int scale_bits = 40;         // Delta = 2^40
    int mult_depth = 20;         // L = 20
    double tau_inv = 1.0;        
    double alpha1 = 0.999;       
    double alpha3 = -0.330;      
};

using CiphertextVector = std::vector<Ciphertext<DCRTPoly>>;
using ReEncryptionKey = LPEKey<DCRTPoly>; 

struct EncryptedRecord {
    Ciphertext<DCRTPoly> ct_d;
    Ciphertext<DCRTPoly> ct_y;
};

// --- CP_kNN 核心類別 (初始化部分) ---

class CP_kNN {
private:
    CryptoContext<DCRTPoly> cc;
    FHEParams params;
    
    // 儲存所有雲和查詢者的公鑰
    std::map<std::string, PublicKey<DCRTPoly>> public_keys; 
    // 儲存重加密金鑰 (rk_{Source -> Destination})
    std::map<std::string, ReEncryptionKey> re_encryption_keys; 
    
    // (省略所有核心運算輔助函數的宣告)

public:
    CP_kNN(const FHEParams& p) : params(p) {
        // --- 1. 定義 CKKS RNS 參數 ---
        CCParams<CryptoContextCKKSRNS> parameters;
        
        // 設定精度和深度參數
        parameters.SetScalingFactorBits(params.scale_bits); [cite_start]// 初始尺度 (Delta) [cite: 326, 340, 755]
        parameters.SetMultiplicativeDepth(params.mult_depth); [cite_start]// 乘法深度 L [cite: 335]
        parameters.SetRingDim(params.ring_dim); [cite_start]// 環維度 N [cite: 320]
        
        // --- 2. 設定 FHE 功能和安全等級 ---
        
        // 啟用安全功能：128-bit 經典安全等級
        parameters.SetSecurityLevel(LatticeSecurity::HEStd_128_classic); 
        
        // 啟用所有必要的 FHE 運算功能：
        // PKE: 公鑰加密 (Encrypt/Decrypt)
        // LEVELEDSHE: 基本同態運算 (EvalAdd, EvalSub)
        // ADVANCEDSHE: Relinearization (EvalMultKeyGen)
        [cite_start]// PRE: 代理重加密 (ReKeyGen/ReEncrypt) [cite: 35, 38, 39, 411, 575]
        [cite_start]// SCHEMEFULL: 循環移位 (EvalRotateKeyGen) [cite: 341]
        parameters.SetKeySwitchTechnique(BV); // 使用 Batch-Variant (BV) 技術 (標準選項)

        // parameters.SetMultiplicationTechnique(HPS); // 選擇乘法優化技術 (可選)

        // --- 3. 建立並初始化上下文 ---
        
        cc = GenCryptoContext(parameters);
        
        // 啟用所有必需的功能
        cc->Enable(PKE);
        cc->Enable(LEVELEDSHE);
        cc->Enable(ADVANCEDSHE);
        cc->Enable(PRE); [cite_start]// 啟用 PRE [cite: 35, 38, 39, 411, 575]
        cc->Enable(SCHEMEFULL); [cite_start]// 啟用 EvalRotate [cite: 341]

        // --- 4. 生成並設定金鑰材料 (KM 的職責) ---
        
        // OpenFHE 需要設定生成金鑰所需的參數
        cc->GenerateKeys(); [cite_start]// 這是 KM (Key Manager) 必須做的第一個動作 [cite: 161]
        
        // 這是 KM 的私鑰，不應洩露。我們在 KM_GenerateKeys 中處理公鑰和輔助金鑰。
        
        // 輸出初始化信息
        std::cout << "--- CP_kNN CKKS Context Initialized ---" << std::endl;
        std::cout << "Ring Dimension (N): " << cc->GetRingDimension() << std::endl;
        std::cout << "Max Slots (N/2): " << cc->GetRingDimension() / 2 << std::endl;
        std::cout << "Multiplicative Depth (L): " << parameters.GetMultiplicativeDepth() << std::endl;
        std::cout << "PRE Enabled: YES" << std::endl;
    }
    
    // (省略所有 public 函數的定義，留待後續實作)
    
};