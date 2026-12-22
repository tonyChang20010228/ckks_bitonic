# CP-kNN（CKKS / OpenFHE）

目前的實驗狀況：[docs/experiment_status.md](docs/experiment_status.md)

// --- 實作步驟流程 ---
// 您需要將以下步驟對應到您的實作中：
// 1. 初始化 CP_kNN 實例。
// 2. 調用 KM_GenerateKeys 建立所有 pk 和 rk (CloudA, CloudB, Coordinator, Querist)。
// 3. 模擬 Querist 加密查詢 ct_q。
// 4. 運行 SingleCloud_kNN 流程，收集 reencrypted_results。
// 5. 運行 MultiCloud_kNN_Aggregation 流程，得到最終結果。
// 6. Querist 使用私鑰解密最終結果。