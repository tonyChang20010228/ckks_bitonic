# CP-kNN 實驗狀況總覽

更新：2026-12-24 09:45。這份只做統整，細節和原始數字以各節連結的文件、log、csv 為準。

標記：**128-bit** = `HEStd_128_classic`（ring 2¹⁷）；**非安全** = `HEStd_NotSet`，不可當成安全參數的結果；**明文** = 沒有加密的模擬。

## 1. 目前結論

1. **本地 filter 目前的候選方案是 SIMD Bitonic top-K**（[`simd_topk/`](../simd_topk/)）。最終設定在 128-bit 下共跑完 15 次，全部正確，沒有任何一層換錯。**老師還沒正式同意。**
2. **多雲完整流程**（距離 → filter → PRE → Coordinator → 投票 → ArgMax）已在 **128-bit、2 個雲端**下跑通 1 筆；非安全參數下測過較多查詢，也全部正確。
3. **更大的資料集**：Letter 和 ISOLET 都已跑過加密測試，128-bit 下各有 1 筆單雲 filter 正確。Letter 的 128-bit 完整流程（5 雲）**正在跑**，還沒有結果；ISOLET 沒跑過加密的完整流程。
4. **論文原本的 Quick-Select filter 要改**：原程式是占位實作，附錄的演算法也會丟掉真正的鄰居，明文成功率只有 0–5%。
5. **舊的第 7 章 filter、排序、準確率和時間數字不能沿用**，理由見 [`revision_audit.md`](revision_audit.md)。

## 2. SIMD Bitonic top-K（主線）

完整紀錄：[`simd_topk/RESULTS.md`](../simd_topk/RESULTS.md)、[`new_datasets.md`](new_datasets.md)。

最終設定：密文下算距離、one-hot label、`--clean`、`--fill random`；bootstrapping 精度參數在 128-bit 用 17，ring 2¹³ 用 18。

### 128-bit

| 實驗 | 結果 | 時間／筆 | 單一程序記憶體 |
|---|---|---|---|
| digits 單雲，K_out = 8，查詢 0–9 | 10/10 | filter 平均 7993.8 s（查詢 4–9，7861.6–8162.8 s） | 32.16 GB |
| digits 單雲，K_out = 16，查詢 0 | 1/1 | filter 9499.5 s | 32.17 GB |
| digits 單雲，K_out = 32，查詢 0 | 1/1 | filter 11007.6 s | 32.17 GB |
| Letter 單雲（5 雲中的 1 雲，3200 筆），K_out = 8，查詢 0 | 1/1 | filter 11296.1 s | 32.23 GB |
| ISOLET 單雲（2 雲中的 1 雲，3119 筆，617 維），K_out = 8，查詢 0 | 1/1 | 不引用：記錄 18087.2 s，但中途手動暫停過 | 32.19 GB |
| **digits 2 雲完整流程**，K_out = 8，k = 5，查詢 0 | 1/1 等於明文 kNN | 每雲 7140.4／6926.1 s，Coordinator 2241.4 + 261.7 s；依序跑共約 4 小時 39 分 | 32.19 GB |

**進行中：Letter 5 雲完整流程，128-bit，查詢 0**（`multicloud_split_data.py`，2026-12-24 02:05 開始，以下是 09:45 的中途狀態，**不計入上面的次數**）

| 階段 | 狀態 | filter 時間 | 前 8 名 | 換錯的層 |
|---|---|---|---|---|
| 雲端 0 | 完成 | 11453.0 s | 正確 | 無 |
| 雲端 1 | 完成 | 11544.2 s | 正確 | 無 |
| 雲端 2 | 第 15/39 層 | – | – | – |
| 雲端 3、4，Coordinator 排序和投票 | 未開始 | – | – | – |

log：`simd_topk/out_letter_secure_m5_q0.log`。每雲送給 Coordinator 的密文實測 509.7 MB。

### 非安全（ring 2¹³）

| 實驗 | 結果 | 時間／筆 | 記憶體 |
|---|---|---|---|
| digits 單雲，K_out = 8，查詢 0–9 | 10/10 | filter 平均 372.3 s | 2.19 GB |
| digits 單雲，K_out = 16／32，查詢 0–2 | 3/3、3/3 | filter 437–443 s／493–498 s | 2.19 GB |
| digits 2 雲完整流程，查詢 0–9 | 10/10 等於明文 kNN | 每雲平均 331.4 s，Coordinator 119.9 s | 5.99 GB |
| 同上，只差 1 票的 11 筆（刻意挑選） | 11/11 等於明文 kNN | 每雲平均 360.5 s，Coordinator 133.7 s | 5.99 GB |
| 同上，會平手的 13 筆 × k = 2–8（刻意挑選） | 91/91 等於明文 kNN，其中 24 次第一名平手 | 時間不引用 | 2.12 GB（各方分開執行） |
| Letter 單雲，K_out = 8，查詢 0–2 | 3/3 | 三筆同時跑，不代表單獨速度 | 2.16 GB |
| ISOLET 單雲，K_out = 8，查詢 0–2 | 3/3 | 三筆同時跑，不代表單獨速度 | 2.21 GB |
| Letter 5 雲完整流程，查詢 0 | 1/1 等於明文 kNN | 每雲 828–845 s，Coordinator 502.9 s | 9.28 GB |

### 明文模擬（f₃ 疊 28 次，加高斯雜訊 σ = 4e-10）

| 資料 | 精確 kNN 準確率（k = 5） | 標籤等於精確 kNN |
|---|---|---|
| Letter（16,000 筆、16 維、26 類） | 94.47% | 4000/4000 |
| ISOLET 量化到 0–3（6,238 筆、617 維、26 類） | 90.57% | 1559/1559 |
| ISOLET PCA 64 維，0–15 | 88.77% | 1559/1559 |

### 和 ObliviousFilter 比較

- **明文，K_out = 8，保留真正前 5 名的比例：** SIMD Bitonic 100%；論文原版 0–0.2%；修正版單輪抽樣 pivot 17.96%（K_out = 128 時 98.12%）。
- **加密，非安全 ring 2¹³：** SIMD Bitonic（K_out = 8）每筆 372.3 s、300 次 bootstrapping；修正版（K_out = 128）約 731 s、733 次，而且還沒算搬移距離和 label 的成本。
- 固定輪數的修正版在 T = 15 時明文也是 100%，但沒有加密實作。

### 過程中失敗過的設定，以及怎麼解決

| 問題 | 原因 | 處理 |
|---|---|---|
| 128-bit 第一版查詢 0 錯誤（誤差 7.1e-8，大於最小間距 2.68e-8） | 距離從第 5 層起每層都 bootstrapping，誤差累加 | `--clean`，誤差降到約 3e-9 |
| 128-bit 查詢 2 第 14 層換錯一組（最後的集合仍正確） | 空格全填 0.5，bootstrapping 產生共同的負向偏移 | `--fill random`，重跑後不再換錯 |
| 128-bit 多雲在 32 GB 機器上放不下多組金鑰 | 每一方的金鑰約 30 GB | `multicloud_split.py`，各方分開執行，密文經由檔案傳送 |

**通訊量（digits，2 雲，每筆查詢）：** ring 2¹³ 實測 646 MB；128-bit 實測 10.3 GB，其中 96% 是查詢上傳（9933.1 MB）。

## 3. 其他實驗線

| 實驗線 | 狀態 | 重點 | 紀錄 |
|---|---|---|---|
| C++ 主程式修正（PRE、RotSum、Bitonic、ArgMax） | 完成 | 原本的 PRE 解密全部失敗，改用 HYBRID 金鑰切換後正常 | [`repro_ch7.md`](repro_ch7.md) |
| C++ 打包 Bitonic 端到端（近似比較器） | 非安全，ring 32768 | UCI 3823 筆、2 雲、12/12 等於明文 kNN，約 36 分鐘／筆；M = 2／5／10 和 N = 200–3823 也掃過 | [`repro_ch7.md`](repro_ch7.md)、[`results/`](../results/) |
| C++ 打包 filter，MNIST 規模（單雲 6000 筆） | 非安全，1 筆 | 投票正確，1505 s，20.3 GB；不含距離計算和 Coordinator | [`packed_mnist_20261208.txt`](../results/packed_mnist_20261208.txt) |
| 大資料集模擬（近似比較器，10 雲） | **明文** | MNIST 一致率 99.4–99.6%；**Covertype 只有 74–76%，校準值域後 88–90%** | [`repro_ch7.md`](repro_ch7.md) |
| 修正版 Quick-Select（單輪抽樣 pivot） | 128-bit **未完成** | 查詢 0、1 的 pivot 和過濾都保留了真正的前 5 名，但各有 1 筆遮罩翻轉；搬移步驟沒有跑，所以 log 的 `success 0/2` 不代表完整流程的成敗。含 swap 共 12.5 小時 | [`exp/ckks_fullenc/`](../exp/ckks_fullenc/) |
| 固定輪數 Oblivious Quick-Select | 只有**明文** | digits 上 T = 10：K_out = 8 時 92.4%，K_out ≥ 128 時 100%；T = 15 時全部 100%。還沒有 CKKS 實作 | [`oblivious_quickselect_20261214.md`](oblivious_quickselect_20261214.md) |

C++ 打包版和 `simd_topk/` 用的比較器不同：前者是較淺的近似比較器，後者是 f₃ 疊 28 次。兩邊的正確率和時間不能混在一起比較。

## 4. 限制

- 128-bit 只有 15 次：digits 單雲 12 次（10 個不同查詢）、Letter 單雲 1 次、ISOLET 單雲 1 次、digits 2 雲完整流程 1 次（票數 5:0），不足以宣稱一般的正確率。
- 128-bit 的時間，digits 單雲 K_out = 8 有 6 筆可用（查詢 4–9），ISOLET 沒有可用的（中途暫停過），其他設定都只有 1 筆。查詢 1–3 中途暫停過、查詢 0 原因不明地變慢，不列入；查詢 9 後段也略慢，但有列入。
- 只差一票和平手的投票只在非安全參數下測過。
- Letter 的 128-bit 完整流程還沒跑完；N = 8192 和 ISOLET 的加密完整流程都還沒跑過。
- 各方在同一台機器上依序執行，傳輸是檔案或記憶體，沒有網路延遲。
- key 用全域索引，總筆數越多，最小間距越小（digits 2.68e-8，ISOLET 1.98e-8，Letter 1.53e-8）。換資料集時要重新確認 f₃ 次數和誤差。
- PRE 是 INDCPA 模式，因為 OpenFHE 的 CKKS 不支援 HRA；決定維持並寫成限制。也沒有加 noise flooding。

## 5. 待辦

1. **請老師決定：** 是否採用 SIMD Bitonic top-K，以及 `--clean`、精度參數 17、隨機填充這三項調整；K_out 用多少。
2. **請老師決定：** 舊稿無法重現的圖表數據怎麼處理。
3. 等 Letter 的 128-bit 完整流程跑完，核對投票是否等於明文 kNN。`multicloud_split_data.py` 先用縮小的資料（2400 筆，ring 2¹¹，非安全）測過 1 筆，結果正確。整筆推估約 18 小時，**不是實測**。
4. 補更多 128-bit 查詢：digits 單雲 K_out = 8 已有 10 筆，2 雲完整流程、K_out = 16／32、Letter 和 ISOLET 單雲都還只有 1 筆。
5. 把資料集、K_out 和 k 的結果整理成論文表格（R1 #12–#18）。
6. 向宣宇要 R1 #26、#27 原文，核對[比較表](meeting_1217/01_comparison_table.md)的欄位。
7. 降低查詢上傳量（可能做法列在 `RESULTS.md`，都還沒實作）。

**程式碼：** 公開 repo `CPKNN_fix` 的 `main` 已合併 `clean-update`，並更新到 ISOLET 128-bit 單雲的結果（2026-12-24，commit `81c92e0`）。已在 WSL 用 OpenFHE 1.4.2 從乾淨的 `main`（`e3f008c`，之後只改過 README 和 csv）編譯成功，`cpknn_demo` 通過；ObliviousFilter 的比較沒有放上去。

## 6. 重跑

在 WSL Ubuntu 24.04、裝好 `openfhe`、`numpy`、`scikit-learn` 的環境裡，於 `simd_topk/` 執行：

```bash
# 非安全，單雲，10 筆
python3 enc_dist.py run --queries 0 1 2 3 4 5 6 7 8 9 --kout 8 --clean --onehot --fill random
# 128-bit，單雲，1 筆（約 2 小時、32 GB）
python3 enc_dist.py run --secure --prec 17 --queries 0 --kout 8 --clean --onehot --fill random
# 非安全，2 雲完整流程
python3 multicloud.py run --clouds 2 --k 5 --queries 0 --clean --fill random --check
# 128-bit，2 雲完整流程，1 筆（約 4 小時 40 分、32 GB；--dir 會存放私鑰和約 10 GB 密文）
python3 multicloud_split.py run --secure --prec 17 --clouds 2 --k 5 --kout 8 --queries 0 --clean --fill random --dir ~/cpknn/split_t17
# 非安全，Letter 5 雲完整流程，1 筆（約 1 小時 20 分）
python3 multicloud_data.py run --data letter --clouds 5 --k 5 --kout 8 --queries 0 --clean --fill random --check
```

C++ 部分的建置與指令見 [`repro_ch7.md`](repro_ch7.md) 的「重跑方式」。
