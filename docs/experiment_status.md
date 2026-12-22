# CP-kNN 實驗狀況總覽

更新：2026-12-22 16:45。這份只做統整，細節和原始數字以各節連結的文件、log、csv 為準。

標記：**128-bit** = `HEStd_128_classic`（ring 2¹⁷）；**非安全** = `HEStd_NotSet`，不可當成安全參數的結果；**明文** = 沒有加密的模擬。

## 1. 目前結論

1. **本地 filter 目前的候選方案是 SIMD Bitonic top-K**（[`simd_topk/`](../simd_topk/)）。128-bit 下 K_out = 8 跑了 5 筆、K_out = 16 和 32 各跑了 1 筆，全部正確，沒有任何一層換錯。**老師還沒正式同意。**
2. **多雲完整流程**（距離 → filter → PRE → Coordinator → 投票 → ArgMax）在 2 個雲端下跑通，但只有**非安全**參數。
3. **論文原本的 Quick-Select filter 要改**：原程式是占位實作，附錄的演算法也會丟掉真正的鄰居。修正版在 128-bit 下只跑到 pivot 和過濾，沒有完整跑完。
4. **舊的第 7 章 filter、排序、準確率和時間數字不能沿用**，理由見 [`revision_audit.md`](revision_audit.md)。

## 2. SIMD Bitonic top-K（主線）

完整紀錄：[`simd_topk/RESULTS.md`](../simd_topk/RESULTS.md)。資料是 digits，1297 筆，補到 N = 2048。

最終設定：密文下算距離、one-hot label、`--clean`、`--fill random`；bootstrapping 精度參數在 128-bit 用 17，ring 2¹³ 用 18。

| 實驗 | 參數 | 結果 | filter 時間／筆 | 記憶體 |
|---|---|---|---|---|
| 單雲，K_out = 8，查詢 0–4 | **128-bit** | 5/5 | 7861.6 s（只有查詢 4 可用） | 32.16 GB |
| 單雲，K_out = 16，查詢 0 | **128-bit** | 1/1 | 9499.5 s | 32.17 GB |
| 單雲，K_out = 32，查詢 0 | **128-bit** | 1/1 | 11007.6 s | 32.17 GB |
| 單雲，K_out = 8，查詢 0–9 | 非安全，ring 2¹³ | 10/10 | 平均 372.3 s | 2.19 GB |
| 單雲，K_out = 16／32，查詢 0–2 | 非安全，ring 2¹³ | 3/3、3/3 | 437–443 s／493–498 s | 2.19 GB |
| 2 雲完整流程，查詢 0–9 | 非安全，ring 2¹³ | 10/10 等於明文 kNN | 每雲平均 331.4 s，Coordinator 119.9 s | 5.99 GB |
| 2 雲完整流程，只差 1 票的 11 筆（刻意挑選） | 非安全，ring 2¹³ | 11/11 等於明文 kNN | 每雲平均 360.5 s，Coordinator 133.7 s | 5.99 GB |

**過程中失敗過的設定，以及怎麼解決：**

| 問題 | 原因 | 處理 |
|---|---|---|
| 128-bit 第一版查詢 0 錯誤（誤差 7.1e-8，大於最小間距 2.68e-8） | 距離從第 5 層起每層都 bootstrapping，誤差累加 | `--clean`，誤差降到約 3e-9 |
| 128-bit 查詢 2 第 14 層換錯一組（最後的集合仍正確） | 空格全填 0.5，bootstrapping 產生共同的負向偏移 | `--fill random`，重跑後不再換錯 |

**通訊量（2 雲，每筆查詢）：** ring 2¹³ 實測 646 MB。128-bit 約 10.3 GB，是由實測的單個密文大小**計算**得到，其中 96% 是查詢上傳。

## 3. 其他實驗線

| 實驗線 | 狀態 | 重點 | 紀錄 |
|---|---|---|---|
| C++ 主程式修正（PRE、RotSum、Bitonic、ArgMax） | 完成 | 原本的 PRE 解密全部失敗，改用 HYBRID 金鑰切換後正常 | [`repro_ch7.md`](repro_ch7.md) |
| C++ 打包 Bitonic 端到端（近似比較器） | 非安全，ring 32768 | UCI 3823 筆、2 雲、12/12 等於明文 kNN，約 36 分鐘／筆；M = 2／5／10 和 N = 200–3823 也掃過 | [`repro_ch7.md`](repro_ch7.md)、[`results/`](../results/) |
| C++ 打包 filter，MNIST 規模（單雲 6000 筆） | 非安全，1 筆 | 投票正確，1505 s，20.3 GB；不含距離計算和 Coordinator | [`packed_mnist_20261208.txt`](../results/packed_mnist_20261208.txt) |
| 大資料集模擬（近似比較器，10 雲） | **明文** | MNIST 一致率 99.4–99.6%；**Covertype 只有 74–76%，校準值域後 88–90%** | [`repro_ch7.md`](repro_ch7.md) |
| 修正版 Quick-Select（單輪抽樣 pivot） | 128-bit **未完成** | 查詢 0、1 的 pivot 和過濾都保留了真正的前 5 名，但各有 1 筆遮罩翻轉；搬移步驟沒有跑，所以 log 的 `success 0/2` 不代表完整流程的成敗。含 swap 共 12.5 小時 | [`exp/ckks_fullenc/`](../exp/ckks_fullenc/) |
| 固定輪數 Oblivious Quick-Select | 只有**明文** | T = 10 時 digits 上 100%；還沒有 CKKS 實作 | [`oblivious_quickselect_20261214.md`](oblivious_quickselect_20261214.md) |

C++ 打包版和 `simd_topk/` 用的比較器不同：前者是較淺的近似比較器，後者是 f₃ 疊 28 次。兩邊的正確率和時間不能混在一起比較。

## 4. 限制

- 128-bit 只測過單一雲端，共跑 7 次（查詢 0–4；5 筆 K_out = 8，K_out = 16 和 32 各 1 筆），不足以宣稱一般的正確率。
- 128-bit 的可用時間數據，K_out = 8、16、32 各只有 1 筆；其他幾筆中途暫停過或原因不明地變慢。
- 128-bit 多雲在本機跑不了：推估需要 90 GB 以上記憶體，本機 WSL 只有 31 GB。
- 第一名完全平手的投票還沒有在密文下測過。
- `simd_topk/` 只測過 digits。換資料集或 N 時，f₃ 的次數要依最小間距重算。
- PRE 是 INDCPA 模式，因為 OpenFHE 的 CKKS 不支援 HRA；決定維持並寫成限制。也沒有加 noise flooding。

## 5. 待辦

1. 補更多 128-bit 查詢；K_out = 16 和 32 目前各只有 1 筆。
2. 請老師決定：是否採用 SIMD Bitonic top-K，以及 `--clean`、精度參數 17、隨機填充這三項調整。
3. 用更大、類別更多或維度更高的資料集測試（R1 #12–#18），並掃 K_out 和 k。
4. 降低查詢上傳量（可能做法列在 `RESULTS.md`，都還沒實作）。
5. 128-bit 多雲：各方分開執行，或換記憶體更大的機器。

## 6. 重跑

在 WSL Ubuntu 24.04、裝好 `openfhe`、`numpy`、`scikit-learn` 的環境裡，於 `simd_topk/` 執行：

```bash
# 非安全，單雲，10 筆
python3 enc_dist.py run --queries 0 1 2 3 4 5 6 7 8 9 --kout 8 --clean --onehot --fill random
# 128-bit，單雲，1 筆（約 2 小時、32 GB）
python3 enc_dist.py run --secure --prec 17 --queries 0 --kout 8 --clean --onehot --fill random
# 非安全，2 雲完整流程
python3 multicloud.py run --clouds 2 --k 5 --queries 0 --clean --fill random --check
```

C++ 部分的建置與指令見 [`repro_ch7.md`](repro_ch7.md) 的「重跑方式」。
