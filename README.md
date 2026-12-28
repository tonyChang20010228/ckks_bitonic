# CP-kNN（CKKS / OpenFHE）

多個機構各自持有資料和金鑰，在密文下合作完成 kNN 分類，查詢者最後只拿到類別。這個 repo 是論文改稿用的程式、實驗紀錄和比較表。

更新：2026-12-28 18:11。數字以各節連結的原始紀錄為準。

> **目前的 filter（SIMD Bitonic top-K）是建議方案，老師還沒正式同意。**

**標記：** **128-bit** = `HEStd_128_classic`，ring 2¹⁷；**非安全** = 測試參數（沒有另外註明的都是 ring 2¹³），不能當成安全參數的結果；**明文** = 沒有加密的模擬。

## 流程

加密查詢（每朵雲 1 個密文）→ 各雲展開查詢、在密文下算距離 → 各雲用 SIMD Bitonic top-K 留下 K_out 筆 → PRE 轉換金鑰 → Coordinator 從所有候選選出前 K_out 名 → 投票 + ArgMax → PRE 轉給查詢者 → 查詢者解密出類別

全程在密文下計算；實驗中的解密只用來對答案。

## 目前做到了什麼

| 項目 | 狀態 |
|---|---|
| 用 SIMD Bitonic top-K 取代論文的 ObliviousFilter | 完成，128-bit 單雲已實測 |
| 密文下算距離、one-hot label | 完成，已併入上面的實測 |
| 多雲完整流程 | 128-bit 跑通 4 種設定（digits 2 雲、Letter 5 雲和 2 雲、ISOLET 2 雲），各 1 筆查詢；非安全參數測過較多查詢 |
| 更大的資料集（Letter、ISOLET） | 兩個資料集在 128-bit 下，單雲 filter 和完整流程都正確，每種設定各 1 筆；每雲最多 8000 筆 |
| Letter 128-bit、5 雲完整流程 | 1 筆正確。第一次在 Coordinator 失敗（空格都填同一個值），修正後沿用同一組雲端輸出，只重跑 Coordinator |
| C++ 主程式修正（PRE、RotSum、Bitonic、ArgMax） | 完成，原本 PRE 解密全部失敗，改用 HYBRID 金鑰切換後正常 |
| C++ 主程式換成 SIMD Bitonic top-K | 已取代原本只取前 K_out 筆的占位過濾。非安全參數下 digits 2 雲完整流程 1 筆正確；128-bit 還沒跑過完整流程 |
| 改版：查詢壓成 1 個密文、Coordinator 不再從頭排序（2026-12-26） | C++ 和 Python 都完成，加密測試都正確。128-bit 用 Python 版重跑：digits 2 雲和 Letter 2 雲是整個流程，ISOLET 2 雲和 Letter 5 雲只有 Coordinator |
| 和相關論文的比較表（R1 #26、#27） | 草稿完成，見下方 |

### 128-bit 實測

正確 = 單雲留下的前 K_out 名和 label 都對；完整流程則是最後的類別等於明文 kNN。

**單雲過濾**

| 實驗 | 正確 | 時間／筆 |
|---|---|---|
| digits，K_out = 8 | 10/10 | 平均 7993.8 s，約 2 小時 13 分（6 筆） |
| digits，K_out = 16 | 1/1 | 9499.5 s |
| digits，K_out = 32 | 1/1 | 11007.6 s |
| Letter（3200 筆），K_out = 8 | 1/1 | 11296.1 s |
| ISOLET（3119 筆、617 維），K_out = 8 | 1/1 | 中途暫停過，不引用 |

**完整流程**（K_out = 8、k = 5，每組 1 筆，都是查詢 0，四組都正確；箭頭是 2026-12-26 改版前 → 後）

| | 每朵雲過濾 | Coordinator | 查詢，每朵雲 | 傳輸量合計 | RAM + swap 最高 |
|---|---|---|---|---|---|
| digits 2 雲 | 6926.1–7140.4 → **6877.9–6985.8 s** | 2503.1 → **1891.6 s** | 4966.6 → **21.0 MB** | 10.3 → **0.42 GB** | 33.3 GB |
| ISOLET 2 雲（617 維） | 10941.4–10984.9 s | 4227.4 → **3111.9 s** | 47880.8 → **29.4 MB** | 96.8 → **1.09 GB** | 41.2 GB |
| Letter 5 雲 | 11453.0–11784.4 s | 7412.5 → **5526.9 s** | 1241.6 → **16.8 MB** | 8.8 → **2.64 GB** | 41.5 GB |
| Letter 2 雲（每雲 8000 筆，N = 8192） | 16479.7–16676.1 → **16582.9–16586.2 s** | 5450.0 → **4035.2 s** | 1241.6 → **16.8 MB** | 3.1 → **0.61 GB** | 48.2 GB |

- digits 2 雲和 Letter 2 雲改版後是整個流程重跑。各方依序執行，digits 共 4 小時 25 分（改版前約 4 小時 39 分），Letter 2 雲共 10 小時 24 分（改版前 10 小時 48 分）。
- ISOLET 2 雲和 Letter 5 雲只重跑了 Coordinator：沿用改版前存下的雲端輸出，過濾時間是改版前的，傳輸量是把分開量到的檔案大小相加。
- 過濾沒有變快，所以整體差別不大。每朵雲各有一台同樣的機器同時跑的話，過濾加 Coordinator 推算：digits −8%，ISOLET −7%，Letter 5 雲 −10%、2 雲 −7%。
- 改版前後各只跑 1 次，改版後都用到 swap，秒數只能當參考。只有 Letter 2 雲的新版 Coordinator 跑過 2 次：4041.3 和 4035.2 s。

### 非安全參數的完整流程

| 實驗 | 等於明文 kNN |
|---|---|
| digits 2 雲，查詢 0–9 | 10/10 |
| digits 2 雲，只差 1 票的查詢（刻意挑選） | 11/11 |
| digits 2 雲，會平手的 13 筆 × k = 2–8（刻意挑選） | 91/91 |
| Letter 5 雲 | 1/1 |
| ISOLET 2 雲 | 1/1 |
| Letter 2 雲，每雲 8000 筆（N = 8192，ring 2¹⁴） | 1/1 |
| 改版後，digits 2 雲（C++ 和 Python 各跑一次）、5 雲、8 雲（ring 2¹¹） | 4/4 |
| 改版後，沿用改版前存下的雲端輸出、只重跑 Coordinator：ISOLET 2 雲、Letter 2 雲（ring 2¹⁴） | 2/2 |

### 和論文原本的 ObliviousFilter 比較（明文，K_out = 8，500 筆查詢）

| 方法 | 真正的前 5 名全部留下 |
|---|---|
| **SIMD Bitonic top-K** | **100%** |
| 論文原版 | 0–0.2% |
| 修正版（單輪抽樣 pivot） | 17.96%（K_out = 128 時 98.12%） |

## Big-O 比較表

這張只列我們有優勢的項目，比較對象是同樣支援「多個資料擁有者、各自金鑰」的 4 篇。

| 每個查詢 | **我們** | OCkNN [5] | FSkNN [6] | MKHE-kNN | STPkNN |
|---|---|---|---|---|---|
| 線上互動 | **0** | 依序 O(k) 次安全最小值 | 平均 O(log N) 輪 | O(kℓ log N) 輪（與查詢者）† | O(kN) 輪† |
| 雲內伺服器間通訊 | **0** | O((d+k)N) 個群元素 | 平均 O(⌈N/s₁⌉ + ⌈N/s₂⌉ log N) 個密文 | —（只有一台） | 論文沒有給 |
| 每朵雲選近鄰 | **O(log N · log K) 次打包比較**（N ≤ s） | O(kN) 次指數運算 | 平均 O(⌈N/s₂⌉ log N) 次加解密與乘法 | O(kNℓ) 次位元運算† | O(kN(d+ℓ)) 次乘法與指數運算 |
| 跨雲通訊 | **O(MC) 個密文，與 N 無關** | O(Mk) 個候選，與 N 無關 | O(Mk) 筆候選 + O(MN) 筆遮罩† | — | 論文沒有給 |
| 每機構伺服器數 | **1** | 2 | 2 | 1 | 2 |

M 雲數、N 每朵雲筆數、d 維度、C 類別數、k 近鄰數、K = K_out、ℓ 位元長度、s（s₁、s₂）一個密文的格數。† 由我們照該論文的演算法推得，論文沒有直接寫。

- 各篇的運算單位不同。我們一次打包比較含 bootstrapping，成本很高，所以**這張表不代表我們比較快**。
- 「跨雲通訊與 N 無關」不是我們獨有，OCkNN 也是。
- 查詢者加密是 O(M) 個密文（每朵雲 1 個），和 FSkNN 一樣；OCkNN 是 O(d)。

其他比較表：

- [功能、洩漏與複雜度的完整比較，共 9 篇](docs/meeting_1217/01_comparison_table.md)
- [和其他非互動 FHE kNN／top-k 論文的比較](docs/meeting_1217/02_fhe_topk_comparison.md)。打包的截斷 bitonic top-k 已有前人做過（Engorgio），能主張的是「多機構、各自金鑰、不互動、密文下投票」的組合。
- [上面這張 Big-O 表的單獨版本](docs/meeting_1217/03_bigO_advantage.md)

## 限制

- 128-bit 的查詢數還少，不足以宣稱一般的正確率；完整流程只有 4 種設定，各 1 筆，都是查詢 0。
- SIMD Bitonic top-K 每雲 N 最大測到 8192，128-bit 和非安全參數都只測過查詢 0。
- 改版後，ISOLET 2 雲和 Letter 5 雲在 128-bit 下只重跑了 Coordinator，過濾時間還是改版前的程式量的。
- 記憶體需求高：128-bit 下一方要 33–48 GB，超過這台電腦的 32 GB，要靠 swap。
- 早期設定在 128-bit 下出過錯，目前結果都是調整後的設定（`--clean`、精度參數 17、隨機填充），這些調整老師也還沒同意。
- 各方在同一台機器上依序執行，沒有網路延遲。
- PRE 只有 IND-CPA 安全，因為 OpenFHE 的 CKKS 不支援 HRA；也還沒加 noise flooding。
- 舊稿第 7 章的 filter、排序、準確率和時間數字不能沿用，理由見 [revision_audit.md](docs/revision_audit.md)。

## 下一步

1. 請老師決定：是否採用 SIMD Bitonic top-K 和上述調整、K_out 用多少、舊稿無法重現的圖表怎麼處理。
2. 補更多 128-bit 查詢。
3. 把資料集、K_out 和 k 的結果整理成論文表格。

## 檔案位置

| 位置 | 內容 |
|---|---|
| [docs/experiment_status.md](docs/experiment_status.md) | 所有實驗的狀況和重跑指令 |
| [simd_topk/](simd_topk/) | SIMD Bitonic top-K 和多雲流程的程式、log、csv |
| [simd_topk/RESULTS.md](simd_topk/RESULTS.md) | 完整實驗紀錄 |
| [docs/new_datasets.md](docs/new_datasets.md) | Letter、ISOLET |
| [docs/repro_ch7.md](docs/repro_ch7.md) | C++ 版的重現、修正和重跑方式 |
| [src/](src/)、[include/](include/)、[exp/](exp/) | C++ 主程式和實驗程式 |
