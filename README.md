# CP-kNN（CKKS / OpenFHE）

多個機構各自持有資料和金鑰，在密文下合作完成 kNN 分類，查詢者最後只拿到類別。這個 repo 是論文改稿用的程式、實驗紀錄和比較表。

更新：2026-12-24 20:50。數字以各節連結的原始紀錄為準。

> **目前的 filter（SIMD Bitonic top-K）是建議方案，老師還沒正式同意。**

**標記：** **128-bit** = `HEStd_128_classic`，ring 2¹⁷；**非安全** = ring 2¹³ 的測試參數，不能當成安全參數的結果；**明文** = 沒有加密的模擬。

## 流程

加密查詢 → 各雲在密文下算距離 → 各雲用 SIMD Bitonic top-K 留下 K_out 筆 → PRE 轉換金鑰 → Coordinator 合併排序 → 投票 + ArgMax → PRE 轉給查詢者 → 查詢者解密出類別

全程在密文下計算；實驗中的解密只用來對答案。

## 目前做到了什麼

| 項目 | 狀態 |
|---|---|
| 用 SIMD Bitonic top-K 取代論文的 ObliviousFilter | 完成，128-bit 單雲已實測 |
| 密文下算距離、one-hot label | 完成，已併入上面的實測 |
| 多雲完整流程 | 128-bit、2 雲跑通 1 筆；非安全參數測過較多查詢 |
| 更大的資料集（Letter、ISOLET） | 128-bit 單雲 filter 各 1 筆正確 |
| Letter 128-bit、5 雲完整流程 | **還沒成功**：5 朵雲都正確，但第一次在 Coordinator 失敗，修正後重跑中 |
| C++ 主程式修正（PRE、RotSum、Bitonic、ArgMax） | 完成，原本 PRE 解密全部失敗，改用 HYBRID 金鑰切換後正常 |
| 和相關論文的比較表（R1 #26、#27） | 草稿完成，見下方 |

### 128-bit 實測

正確 = 單雲留下的前 K_out 名和 label 都對；完整流程則是最後的類別等於明文 kNN。

| 實驗 | 正確 | 時間／筆 | 記憶體峰值 |
|---|---|---|---|
| digits 單雲，K_out = 8 | 10/10 | filter 平均 7993.8 s，約 2 小時 13 分（6 筆） | 32.16 GB |
| digits 單雲，K_out = 16 | 1/1 | filter 9499.5 s | 32.17 GB |
| digits 單雲，K_out = 32 | 1/1 | filter 11007.6 s | 32.17 GB |
| Letter 單雲（3200 筆），K_out = 8 | 1/1 | filter 11296.1 s | 32.23 GB |
| ISOLET 單雲（3119 筆、617 維），K_out = 8 | 1/1 | 中途暫停過，不引用 | 32.19 GB |
| **digits 2 雲完整流程**，K_out = 8、k = 5 | 1/1 | 依序跑共約 4 小時 39 分 | 32.19 GB |

digits 2 雲完整流程每筆查詢的傳輸量是 10.3 GB，其中 96% 是查詢上傳。

### 非安全參數（ring 2¹³）的完整流程

| 實驗 | 等於明文 kNN |
|---|---|
| digits 2 雲，查詢 0–9 | 10/10 |
| digits 2 雲，只差 1 票的查詢（刻意挑選） | 11/11 |
| digits 2 雲，會平手的 13 筆 × k = 2–8（刻意挑選） | 91/91 |
| Letter 5 雲 | 1/1 |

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
- 我們較差的一項：查詢者加密是 O(Md)，OCkNN 是 O(d)，FSkNN 是 O(M)。

其他比較表：

- [功能、洩漏與複雜度的完整比較，共 9 篇](docs/meeting_1217/01_comparison_table.md)
- [和其他非互動 FHE kNN／top-k 論文的比較](docs/meeting_1217/02_fhe_topk_comparison.md)。打包的截斷 bitonic top-k 已有前人做過（Engorgio），能主張的是「多機構、各自金鑰、不互動、密文下投票」的組合。
- [上面這張 Big-O 表的單獨版本](docs/meeting_1217/03_bigO_advantage.md)

## 限制

- 128-bit 的查詢數還少，不足以宣稱一般的正確率；完整流程只有 1 筆成功。
- 早期設定在 128-bit 下出過錯，目前結果都是調整後的設定（`--clean`、精度參數 17、隨機填充），這些調整老師也還沒同意。
- 各方在同一台機器上依序執行，沒有網路延遲。
- PRE 只有 IND-CPA 安全，因為 OpenFHE 的 CKKS 不支援 HRA；也還沒加 noise flooding。
- 舊稿第 7 章的 filter、排序、準確率和時間數字不能沿用，理由見 [revision_audit.md](docs/revision_audit.md)。

## 下一步

1. 請老師決定：是否採用 SIMD Bitonic top-K 和上述調整、K_out 用多少、舊稿無法重現的圖表怎麼處理。
2. 等 Letter 128-bit 的 Coordinator 重跑完，核對結果。
3. 補更多 128-bit 查詢，優先補完整流程。
4. 把資料集、K_out 和 k 的結果整理成論文表格。

## 檔案位置

| 位置 | 內容 |
|---|---|
| [docs/experiment_status.md](docs/experiment_status.md) | 所有實驗的狀況和重跑指令 |
| [simd_topk/](simd_topk/) | SIMD Bitonic top-K 和多雲流程的程式、log、csv |
| [simd_topk/RESULTS.md](simd_topk/RESULTS.md) | 完整實驗紀錄 |
| [docs/new_datasets.md](docs/new_datasets.md) | Letter、ISOLET |
| [docs/repro_ch7.md](docs/repro_ch7.md) | C++ 版的重現、修正和重跑方式 |
| [src/](src/)、[include/](include/)、[exp/](exp/) | C++ 主程式和實驗程式 |
