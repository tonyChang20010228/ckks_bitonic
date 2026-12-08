# 第 7 章實驗還原：git HEAD 程式在論文參數下的實際結果

> **2026-12-07 更新：** PRE、RotSum、Bitonic、ArgMax 的修正已寫回 `src/` 與 `include/`（本機分支 `fix/core-pipeline` 的 commit `112d66e`，未推送；本地過濾仍是占位程式）。下文提到「HEAD」指 git commit `931fed3` 的原始碼，各項實測描述的是寫回之前的狀態。替換前的未提交修改備份在 `backup_src_20261207/`。

環境：WSL Ubuntu-24.04（16 核、31 GB）、OpenFHE 1.4.2、論文參數 ring 16384 / scale 50 bit / depth 21 / 8192 slots，HEAD 的 `KeyManager`（BV 金鑰切換、`FirstModSize=60`、`HEStd_NotSet`）。資料：sklearn 內建 UCI optdigits 測試集（1797×64，除以 16）。
測試程式：[exp/repro_ch7.cpp](../exp/repro_ch7.cpp)（HEAD 原始碼未改，只用 `#define private public` 取用私有函式），建置：[exp/repro_build.sh](../exp/repro_build.sh)。
編碼假設（HEAD 沒有規定）：記錄與查詢補零到 1024 slot 後平鋪 8 次，範數複製到所有 slot，標籤 one-hot 放 slot 0..9。這是 HEAD 的旋轉金鑰（1..512）唯一能得到「每個 slot 都是純量」的版面。

## 對照表

| 項目 | 論文第 7 章 | HEAD 實測 | 原始檔 |
|---|---|---|---|
| Encrypt→PRE→Decrypt（100 次零失敗） | 零失敗 | **10/10 失敗**（解碼錯誤或 NaN）。試過 ring 16384 的 depth 21/10/5、ring 32768 depth 38、傳入目的公鑰、BV digit size 25，全部失敗；不經 PRE 的對照組誤差約 8e-12（先前這裡還列了「先降到 2–20 個 tower」，**那項測試無效，已刪**：程式用的 `LevelReduce` 在此模式下不會降層，見「PRE 前壓縮」一節） | `results/repro_ch7_pre_check.txt` |
| 距離誤差（平均絕對誤差 3.75e-11） | 3.75e-11 | HEAD 原樣：**平均 19.4**（最大 27.4）。原因是 `InnerProduct` 的 RotSum 對 `ct_mul` 而非累加中的 `ct_sum` 旋轉，只加到 slot 0,1,2,4,8,…；單元測試 `test_inner_product.cpp` 用的是正確寫法。改成旋轉 `ct_sum` 後：平均 8.4e-7、最大 2.3e-6，且每個 slot 都是同一個值 | `results/repro_ch7_dist_head.txt`、`results/repro_ch7_dist_rotfix.txt` |
| 單雲時間對 N 線性 | R²>0.99 | 成立：每筆記錄約 0.77–0.80 s（N=10/20/40/80 → 8.0/15.4/31.3/61.0 s），N=1000 約 770 s。這個數字含 PRE | `results/repro_ch7_local_time.txt` |
| 本地過濾輸出 K_out 筆 | 固定 K_out=2048 | 回傳 min(N,K_out) 筆：N=10/20/40/80 就回 10/20/40/80 筆，沒有過濾也沒有補齊 | 同上 |
| Cloud→Coordinator 通訊量 | M=10 約 13.5 GB | 每筆候選（距離＋標籤兩個密文）實測 11.54 MB。若每朵雲送 2048 筆，單雲約 23.6 GB、M=10 約 236 GB（外推，假設密文層級相同） | 同上 |
| Coordinator 全域 Bitonic | N=1000 時占約 4% | `CompareSwap` 每次消耗 9 層、0.42 s；串接第 1、2、3 次後 level 為 9、18、21，**第 4 次拋出例外**（`DropLastElement`）。所以 depth 21 下最多連續 3 次比較交換，只夠排 4 筆（L=4 需 3 階）；L=2048 需 66 階 | `results/repro_ch7_unit.txt` |
| ApproxLT 比較器 | 近似 0/1 | 每次 8 層、約 0.3 s。差距 0.05 時輸出：`tau_inv=1.0` → 0.444/0.556（等於沒比出來），`tau_inv=8.0`（HEAD main 的值，註解卻寫 0.125）→ 0.120/0.880，`tau_inv=1/64` → 0.499/0.501 | 同上 |
| 決策一致率 100% | 100% | HEAD 原樣：**無法量測**（PRE 解不出來，Bitonic 在 L≥8 就耗盡深度）。PRE、RotSum、Bitonic、ArgMax 都修正後，在**非論文參數**下 L=4 的小規模端到端為 12/12 一致，見下方「修正版端到端」；論文規模（N=200–1000）仍未量測 | `results/repro_ch7_bitonic_fixed_n8_e2e.txt` |

## PRE 修復後（HYBRID 金鑰切換＋RotSum 一行修正）

PRE 的失敗來自 HEAD `KeyManager` 的 `SetKeySwitchTechnique(BV)`。OpenFHE 在 HYBRID 且 PRE 模式不是 NOT_SET 時，公鑰放在擴張後的 QP 模數上（`rns-cryptoparameters.h` 的 `GetParamsPK`），重加密金鑰的噪聲才夠小；BV 的公鑰在 Q 上，噪聲大於 scale。CKKS 只支援 INDCPA 模式（`NOISE_FLOODING_HRA` 在 CKKS 會被拒絕）。改成 HYBRID 後：

| 項目 | 論文 | 修復版實測 | 原始檔 |
|---|---|---|---|
| Encrypt→PRE→Decrypt ×100 | 零失敗 | **0/100 失敗**（depth 21/10/5 都是），PRE 後最大誤差 8.6e-12，無 PRE 對照 1.0e-11 | `results/repro_ch7_fix_hybrid_rotfix.txt` |
| 距離誤差 ×100 | 3.75e-11 | 平均 **3.37e-11**、最大 9.4e-11（slot 0 與 slot 7 一致） | 同上 |
| 單雲每筆記錄時間 | 線性 | 約 0.33–0.37 s（HEAD 的 BV 版 0.77 s）；N=10/20/40 → 3.7/6.8/13.0 s | 同上 |
| ApproxLT / CompareSwap | — | 0.14 s／0.24 s，仍是 8 層／9 層；串 3 次後 level 21，第 4 次例外 | 同上 |
| PRE 單次時間 | — | 0.024 s（BV 版 0.13 s） | 同上 |

距離誤差 3.37e-11 與論文的 3.75e-11 同一量級，而 BV 版是 19.4，這強烈暗示論文數據用的是 HYBRID（OpenFHE 預設）與正確的 RotSum，HEAD 的 BV 與 RotSum 寫法是後來才改壞的。這是推論，不是證明。

注意：不要把目的公鑰傳進 `ReEncrypt(ct, rk, pk)`；HYBRID 下這樣做會得到 NaN（10/10）。HEAD 本來就沒傳，維持即可。

### 修復後端到端（M=2、每朵雲 N=1，非論文參數）
**更正：** 下面這組執行當時我傳了 `--k 1`，但測試程式沒有解析 `--k`，實際用的是預設 k=5（只有 2 筆候選，所以投票是兩筆標籤相加）。因此下面「argmax 標籤與明文不一致」的比較**無效**，只有「輸出不是 one-hot」與深度的結論有效。測試程式已修正（現在未知選項會直接報錯）。一位元 ArgMax 的驗證見下一節。
- ring 16384 / depth 21：**全部失敗**，訊息 `multiplicative depth [21] is insufficient`，連 L=2 都一樣。
- ring 32768 / scale 45 / depth 40：同樣失敗。
- depth 50 以上才跑得完。深度的主要消耗來自 `ParallelTreeArgMax`：C=10 要 4 輪，每輪 ApproxLT 8 層加 1 層乘法，約 36 層；加上距離 2 層、一次 CompareSwap 9 層，已超過 40。HEAD 的 `main.cpp` 把 depth 設成 38 並只用 3 個類別（2 輪），所以沒踩到。
- depth 50、`tau_inv=0.125` 時 4/4 查詢能解密，但輸出向量**不是 one-hot**（slot 0–6 約 0.23、slot 7–9 約 0.06），取 argmax 的標籤與明文 4/4 不一致。N=1 只是冒煙測試，不能當正確率；但 ArgMax 輸出的語意（每個 slot 是視窗內的最大值，而不是類別 id）與論文敘述的「最終標籤」不一致，需要你確認原意。
- depth 50 且 `tau_inv=8.0`（HEAD main 的值）時最終解密失敗：投票差值乘 8 後落在多項式有效區間之外，值發散。這是我的推測，沒有逐步驗證。

## 輸出 one-hot 類別的 ArgMax（[exp/onehot_argmax.h](../exp/onehot_argmax.h)）

HEAD 的 `ParallelTreeArgMax` 輸出的是各 slot 的視窗最大值，不是類別。新寫的版本對 C−1 個旋轉副本並行比較，再用平衡乘法樹合併：類別 c 勝出的條件是贏過其他所有類別，同票時索引小者勝（票數為整數，所以用 ±0.5 的偏移區分嚴格與非嚴格比較）。比較器用 `sign_design.py` 設計的複合奇多項式（間隙 0.03、誤差 ≤0.01）。需要旋轉金鑰 1..C−1 與 −C，由測試程式為 Coordinator 額外產生。

驗證（ring 16384 / scale 50 / depth 21，C=10，每組 100 筆隨機投票向量，含大量同票）：

| k | 類別正確 | 與 one-hot 最大偏差（所有 slot） | 贏家值範圍 | 層數 | 時間 |
|---|---|---|---|---|---|
| 1 | 100% | 0.0151 | 1.013–1.014 | 13 | 2.7 s |
| 5 | 100% | 0.0128 | 0.987–0.998 | 13 | 2.8 s |
| 10 | 100% | 0.0159 | 0.984–0.989 | 13 | 2.7 s |

13 層對比 HEAD 約 36 層，放得進 depth 21。原始輸出：`results/repro_ch7_onehot_argmax.txt`。
更正：先前一版同名檔案的三組數字完全相同，是因為測試程式沒有解析 `--k`；已修正並重跑，現在的結果才有效。

## 修正版 Bitonic 排序（[exp/bitonic_fixed.h](../exp/bitonic_fixed.h)）

HEAD 的 `BitonicTopK` 有五個問題：只寫回 min、不寫 max；忽略方向位元；補齊用「複製最後一筆」而不是最大距離；比較器太弱（`ApproxLT` 2 次迭代）；層數不足時 `ApproxLT` 靜默停止迭代而輸出非 0/1 的遮罩。修正版：min/max 都寫回、依 `(i & k)` 決定方向、用距離 1（正規化後的最大值）加零標籤的假資料補到 2 的次方、標籤經同一個遮罩移動、比較器用設計多項式（間隙 0.01、誤差 ≤0.05，10 層，連同遮罩乘法每次比較交換 11 層）、層數不夠時直接丟錯誤而不是降級。距離先用公開的分數範圍正規化到 [0,1]。層數不足時要靠 bootstrapping 重新整理，這部分沒有做。

驗證（ring 32768 / scale 45 / depth 36，隨機距離＋隨機 one-hot 標籤，5 組）：

| n | 比較交換次數 | 消耗層數 | 距離最大誤差 | 標籤位置正確（相鄰差 >0.02） | 時間 |
|---|---|---|---|---|---|
| 2 | 1 | 11 | 0.0050 | 100% | 8.4 s |
| 4 | 6（3 階） | 33 | 0.0108 | 100% | 17.1 s |
| 8（depth 70，3 組） | 24（6 階） | 66 | 0.0112 | 100% | 72.3 s，記憶體約 8.9 GB |

depth 21 下連 n=4 都做不到（33 層），所以論文參數下 Bitonic 只能排 2 筆；要排更多必須 bootstrapping 或提高深度。層數隨階數線性成長：n=2^m 需要 11·m(m+1)/2 層，n=16 要 110 層，n=2048 要 726 層，這是 Bitonic 無法直接放在 M×K_out 上的根本原因。

## 修正版端到端（PRE＋RotSum＋Bitonic＋one-hot ArgMax 都修正；非論文參數）

設定：ring 32768、scale 45、depth 52（論文是 ring 16384、scale 50、depth 21，depth 21 跑不完這條流程）。M=2 朵雲、每朵雲 N=2 筆（候選共 L=4）、6 個查詢；分數用公開範圍 [−23.4, 8.4]（取資料集的最小最大值加 1% 邊界）正規化到 [0,1]；明文參考是同樣 4 筆資料的 kNN 多數決（同票取最低索引，與 ArgMax 規則一致）。

| k | 查詢成功 | 標籤與明文一致 | 輸出向量 | 每查詢時間（雲端／Coordinator／合計） | Cloud→Coordinator |
|---|---|---|---|---|---|
| 1 | 6/6 | **6/6（100%）** | 贏家 slot 約 1.01，其餘絕對值 < 0.002 | 5.3 s／31.9 s／37.3 s | 222 MB |
| 3 | 6/6 | **6/6（100%）** | 贏家 slot 0.993–1.006，其餘絕對值 < 0.002 | 6.3 s／32.4 s／38.9 s | 222 MB |

輸出已經是 one-hot 類別向量（先前 HEAD 的 ArgMax 輸出不是）。查詢涵蓋標籤 6、7、9。
這只證明修正後的流程在最小規模上邏輯正確，**不能**取代論文第 7 章 N=200–1000、20 個查詢的一致率：L=4 時 Bitonic 只比較 4 筆，k=1 幾乎是「兩個距離比大小」。

## 本地過濾：slot 打包的加密 Bitonic（[exp/packed_sort.h](../exp/packed_sort.h)、[exp/packed_filter.cpp](../exp/packed_filter.cpp)）

**定位：備案，不是論文的演算法。** 論文的 ObliviousFilter 是下一節的 pivot Quick-Select。這一節是另一種做法：整朵雲的記錄打包進 slot，用 Bitonic 排序，排完前 K_cap 個位置就是壓縮好的輸出。我先前寫的「Quick-Select 需要約 770 層」估算是錯的（它假設各輪要串接；改寫成區間形式後各 pivot 檢定彼此獨立，遮罩只要 36 層）。

**設計。** 記錄 pos 佔 slot `pos*C .. pos*C+C-1`；`D` 放正規化距離（每筆重複 C 次），`Y` 放 one-hot 標籤。每階：用 ±j·C 的旋轉與公開 0/1 遮罩取得夥伴值，`z = τ(p−X)`（τ 依方向與位置為 ±1，折進遮罩不多花層），`g = 0.5+0.5·P(z)`，`X' = X + (p−X)·g`，D 與 Y 用同一個 g，標籤跟著距離走。每階 12 層（遮罩 1＋sign 10＋乘積 1），不夠層數就 bootstrap D 與 Y。補齊用 Δ=1、標籤 0。

**結果**（ring 32768、非 128-bit 安全參數、depth 48、sign 設計 `0.01_0.05`、16 執行緒；輸入以加密的距離模擬 InnerProduct 輸出，原始輸出在 [results/packed_filter_n8_n64.txt](../results/packed_filter_n8_n64.txt)）：

| n | 階數 | 每查詢排序時間 | 每階 | 尖峰記憶體 | 前 k 距離最大誤差 | 標籤質量誤差 | 查詢數 |
|---|---|---|---|---|---|---|---|
| 8（K_cap=4，k=3） | 6 | 44 s | 7.3 s | 6.7 GB | 0.009 | 1.3e-4 | 2 |
| 64（K_cap=16，k=5） | 21 | 193 s、323 s | 12.3 s | 10.3 GB | 0.026 | 0.010 | 2 |

- 標籤質量守恆（軟交換只搬動、不產生）：誤差 ≤ 0.01，符合預期。
- **n=64 沒有全部通過**：2 個查詢中 1 個的「真前 5 名都有落在保留的前 16 個 slot（距離容差 0.02）」失敗，原因是距離誤差 0.026 超過容差 0.02。多數投票 2/2 一致，但軟投票向量與明文差 0.33–0.41（L1），也就是投票接近但不乾淨。
- 誤差隨 n 變大（0.009 → 0.026），推測來自每階的混合（距離差小於 sign 設計 gap 0.01 的兩筆會被混合而不是交換）加上 bootstrap 雜訊累積；我沒有拆開量化兩者各占多少。
- 兩個查詢的時間差一倍（193 s vs 323 s），我沒有查原因，因此每階時間只能當量級。
- 只測了 2 個查詢，結論不能當統計。

**還沒做／不能下的結論。**
- n=200 以上（slot 數 4096、16384）沒有跑，記憶體在 n=64 已用到 10.3 GB，n=1024 的 slot 數是它的 16 倍，是否放得下要實測。**不要用 n=64 外推 n=1000 的時間。**
- 最壞情況下，每階 12 秒、1000 筆需 55 階，單朵雲單查詢可能超過 10 分鐘；而論文是以秒計。
- 誤差問題要先解決才能談「不會誤刪」：可試更小的 gap 設計、降低 bootstrap 次數（加大 `--after`），或把前 k 的比對容差改成與 gap 一致。
- Coordinator 還沒改成吃 slot 打包的輸入（目前 `bitonic_fixed.h` 是一筆一密文）。

## 本地過濾：論文的 pivot Quick-Select（加密版，[exp/qs_filter.h](../exp/qs_filter.h)、[exp/qs_filter.cpp](../exp/qs_filter.cpp)）

這是論文第 5 章 ObliviousFilter 的實作（一筆一密文、公開 PRF pivot、PrefixSum＋ScatterByIndex 壓縮），含 A3/A4 修正。演算法推導與明文等價證據見 [docs/revision_audit.md](revision_audit.md) 第六節（區間形式：T 個 pivot 檢定彼此獨立，過濾遮罩不需要 bootstrap）。

**實作。** 遮罩：`b_jt=ApproxLT(d_j,v_t)`（pivot 自身排除）→ `B_t=Σ_j b_jt` → `c_t≈1[B_t≥K_t]` → `m_j=Π_t(1−c_t(1−b_jt))`，再做 6 次 `m←m²(3−2m)` 銳化。壓縮：`idx_j=Σ_{ℓ≤j}m_ℓ`，`e_jr=1−P(z)²`、`z=(idx_j−r)/N`，再平方 2 次壓低非匹配項的誤差，`out_r=Σ_j e_jr m_j (d_j,y_j)+(1−Σ_j e_jr m_j)(Δ,0)`。參數：ring 16384、scale 50、**depth 55**（遮罩 36 層＋壓縮 17 層；論文是 21）、非 128-bit 安全、16 執行緒、無 bootstrapping。輸入以加密的距離模擬 InnerProduct 的輸出。每次量測的原始輸出在 [results/qs_filter_n16_v2.txt](../results/qs_filter_n16_v2.txt)、[results/qs_filter_n32.txt](../results/qs_filter_n32.txt)、[results/qs_mask_n64.txt](../results/qs_mask_n64.txt)。

| n | T | K_t | K_cap | 模糊記錄數 | 遮罩最大誤差（只算非模糊記錄） | 壓縮成功 | 遮罩 pass1＋pass2 | 壓縮 | 尖峰記憶體 |
|---|---|---|---|---|---|---|---|---|---|
| 16 | 8 | 4 | 8 | 3、4（共 16） | 1e-12 | 2/2 | 140＋132 s | 41 s | 3.6 GB |
| 32 | 8 | 8 | 16 | 24、8（共 32） | 9e-13 | 1/2 | 260＋259 s | 142 s | 4.1 GB |
| 64（只跑遮罩，depth 39，1 個查詢） | 16 | 16 | 32 | 50（共 64） | 4e-13 | 未測 | 678＋745 s | 未測 | 3.5 GB |

「壓縮成功」＝真前 k 名（n=16 為 3、n=32 為 5）都在輸出裡（距離容差 0.02 且標籤正確）。「模糊記錄」＝距離落在比較器 gap 內，或位於某個計數檢定無法分辨的 pivot 之上的記錄（定義偏保守）。

- **遮罩的精度只驗證了非模糊記錄**：這些記錄誤差在 1e-12 量級。模糊記錄的遮罩值我沒有拿任何基準比對，而它們在 n=64 佔 50/64，所以不能說「整個遮罩正確」。另一個較弱但完整的檢查是：明文基準下真前 k 名都在保留集合內（5/5 查詢），這檢查的是 pivot 選得夠不夠鬆，不是加密精度。
- **壓縮不穩定**：n=32 的第 2 個查詢失敗（10 筆保留只放進 3 筆，標籤質量誤差約 7）。原因已診斷，見下一小節。
- **成本**：遮罩 pass1 每次 ApproxLT 的牆鐘時間（16 執行緒）約 1.05 s（n=32、depth 55）與 0.67 s（n=64、depth 39）；壓縮每次等值求值約 0.28–0.33 s（共 N×K_cap 次）。pass2 為了省記憶體重算 b_jt，遮罩的比較次數因此是兩倍。我沒有隔離單次 ApproxLT 的 CPU 時間，也沒有查平行效率。
- **外推（只是線性外推，沒有量測）**：n=1000、T=32、K_cap=256、depth 55 時，遮罩約 2×32000×1.05 s≈19 小時，壓縮 256000×0.28 s≈20 小時，合計每朵雲每查詢約 40 小時。論文的時間以秒計。次數（N×T 次比較、N×K_cap 次等值求值）由設計決定，實作改善預期只能換常數倍。
- 樣本很少（n=16、32 各 2 個查詢，n=64 1 個），不能當統計。

### 壓縮失敗的原因（n=32 第 2 個查詢，重跑診斷）
原始輸出：[results/qs_diag_n32_q1.txt](../results/qs_diag_n32_q1.txt)（`--only 1 --debug 1`，失敗與第一次相同）。分析：[exp/diag_compact.py](../exp/diag_compact.py)。

- 有效門檻是第 14 筆 pivot 的距離 0.3517。第 17 筆的距離 0.3490，只差 0.0027，小於比較器的 gap 0.01，銳化 6 次後遮罩值仍是 **0.4576**。
- 其後所有記錄的 `idx` 因此都是「整數＋0.458」。等值選擇器在 `|idx−r|=0.01` 時是 0.93、0.02 時 0.74、0.05 時 0.14，所以第 17 筆之後（依儲存順序）的記錄全部放不進任何輸出位置。
- 丟掉的記錄包括真正的第 1 近和第 5 近鄰居：失敗與該記錄離查詢多近無關，只看它排在壞記錄之前還是之後。
- 用解密出的遮罩值在明文重做壓縮，各輸出位置與加密結果最大差 4e-6；整個「遮罩＋壓縮」的明文模型與加密遮罩最大差 6e-10。所以失敗來自演算法本身，不是 CKKS 雜訊。

**發生頻率**（[exp/sim_compact_fail.py](../exp/sim_compact_fail.py)：同一組多項式的明文模型，Digits 隨機子集與隨機 pivot，每列 2000 次；輸出 [results/sim_compact_fail.txt](../results/sim_compact_fail.txt)。**不是加密量測**）。數字是漏掉任一真前 k 名的比例：

| n（T、K_t、K_cap、k） | 精確比較（只剩截斷造成的漏失） | 銳化 6 次（目前） | 銳化 10 次（多 8 層） | 銳化 14 次（多 16 層） |
|---|---|---|---|---|
| 16（8、4、8、3） | 1.9% | 4.3% | 2.1% | 1.7% |
| 32（8、8、16、5） | 4.0% | 10.1% | 3.9% | 2.7% |
| 64（16、16、32、5） | 0.1% | 17.8% | 4.5% | 1.2% |

- 目前的設定下，失敗率隨 n 上升（n=64 約 18%）。
- 加銳化能壓低機率但不能歸零：遮罩是距離的連續函數，一定有某個距離對應到 0.5。n=64 即使銳化 14 次仍有 1.2%，而精確比較是 0.1%。
- 更大的 n 沒有模擬。

## 單雲「距離＋PRE」時間對 N（修正版 src，2026-12-07）
ring 16384、scale 50、depth 21、單一雲、每個 N 3 個查詢、16 執行緒。原始輸出：[results/local_scaling_20261207.txt](../results/local_scaling_20261207.txt)。

| N | 每查詢時間 | 每筆 | 尖峰記憶體（含測試程式） |
|---|---|---|---|
| 100 | 31.6 s | 0.316 s | 4.2 GB |
| 200 | 63.2 s | 0.316 s | 7.7 GB |
| 500 | 157.1 s | 0.314 s | 18.0 GB |

- 對 N 線性。N=1000 線性外推約 315 s（沒有量測）；照記憶體趨勢約需 35 GB，超過 WSL 的 31 GB，要量得改成分批。
- 範圍只有距離計算與兩個密文的 PRE。**不含**本地過濾（N ≤ K_out=2048，占位程式原樣通過）、Coordinator、加解密。
- 記錄之間是依序處理（只有 OpenFHE 內部的多執行緒）。
- 每個候選（距離＋標籤）11.55 MB。

## PRE 前壓縮：候選密文能縮到多小（2026-12-07，[exp/comm_level.cpp](../exp/comm_level.cpp)）
ring 16384、scale 50、depth 21、HYBRID、FLEXIBLEAUTOEXT。100 筆 Digits 記錄、1 個查詢。每朵雲先用 `cc->Compress` 丟掉多餘的 RNS tower，再重加密給 Coordinator。原始輸出：[results/comm_level_20261207.txt](../results/comm_level_20261207.txt)。

| tower 數（距離／標籤） | 每個候選 | 相對不壓縮 | 解密最大誤差 | 失敗 | M=10、K_out=2048 的總量（**外推**） |
|---|---|---|---|---|---|
| 21／23（不壓縮，目前做法） | 11.55 MB | 1 | 2e-10 | 0/100 | 236 GB |
| 12 | 6.30 MB | 1/1.8 | 2.4e-9 | 0/100 | 129 GB |
| 8 | 4.20 MB | 1/2.7 | 2.4e-9 | 0/100 | 86 GB |
| 4 | 2.10 MB | 1/5.5 | 2.6e-9 | 0/100 | 43 GB |
| 2 | 1.05 MB | 1/11 | 2.6e-9 | 0/100 | 21.6 GB |
| 1 | 0.53 MB | 1/22 | 2.7e-9 | 0/100 | 10.8 GB |

- 解密誤差是對所有 slot 取最大值。tower ≥2 時另外在 Coordinator 金鑰下做一次平方，誤差 ≤6e-8，表示剩下的層可以用。
- 壓縮每個候選約 5 ms；兩個密文的重加密從 47 ms 降到 6–19 ms。
- **這一節只是傳輸大小。** tower 數−1 就是 Coordinator 剩下可用的層數，而一次比較交換要 11 層。要壓到 1–2 層，Coordinator 必須能 bootstrapping，那是另一組參數；端到端的實測見後面「壓縮接上端到端」一節。本表的 ring 16384 大小**不能**直接當成端到端的通訊量。
- **更正：** `LevelReduce` 只在 `FIXEDMANUAL` 下有作用；本專案是 `FLEXIBLEAUTOEXT`，實測降 10 層後 tower 數仍是 23。`exp/repro_ch7.cpp` 的 `lr` 選項因此沒有作用，先前「BV 下降到 2–20 個 tower 仍失敗」的結論撤回（BV 搭配少量 tower 其實沒測過）。

## Coordinator 加 bootstrapping：排 8 筆（2026-12-07，[exp/boot_coord.cpp](../exp/boot_coord.cpp)）

**做了什麼。** `src/` 的 Coordinator 多了可選的 bootstrapping（`FHEParams::boot_slots`，預設 0 就是原本行為，原本的 demo 仍通過）。排序的每一階之前、以及 ArgMax 之前，層數不夠的密文就 bootstrap。用稀疏 slot（32），所以**距離和 one-hot 標籤都必須以 32 為週期重複編碼**，不照做會算錯而且不會報錯。這是資料端要配合的新條件。

參數：ring 32768、scale 59、深度 37（bootstrap 後剩 15 層）、**不是 128-bit 安全**、16 執行緒。原始輸出：[results/boot_coord_20261207.txt](../results/boot_coord_20261207.txt)。

| 測試 | 結果 |
|---|---|
| 壓到 2 層 → 重加密 → bootstrap（5 次） | 距離誤差 1.7e-5、標籤誤差 2.0e-5、回到 15 層、每次約 4.1 s |
| 8 筆排序（3 組隨機資料） | 每組 48 次 bootstrap、約 127 s；距離最大誤差 0.011；標籤位置 6/8、8/8、8/8 |
| 端到端（2 朵雲各 4 筆 Digits、k=3、10 類、6 個查詢） | **標籤 6/6 和明文一致**；與 one-hot 最大偏差 0.0034；每查詢 51 次 bootstrap；雲端 7–11 s、Coordinator 140–142 s；尖峰記憶體 12.4 GB |

- 第 1 組排序有兩筆放錯位置（兩者距離只差 0.017）。同一組多項式的明文模型放錯一模一樣的位置，加密結果和模型最多差 7e-4，所以原因是**近似比較器**：每次軟交換會讓距離偏移最多約 0.01，差距小於約 0.02 的兩筆可能顛倒。
- 端到端有 3 個查詢的第 3、4 名差距小於比較器的 gap 0.01，標籤仍然一致，但這不保證每次都會。
- 只確認層數很低的密文會真的 bootstrap；`EvalBootstrap` 遇到層數還很多的密文會原樣回傳。
- 這組端到端沒有用壓縮（雲端送完整密文）；加上壓縮的結果見後面「壓縮接上端到端」一節。

**近似比較器多常改變分類結果**（[exp/sim_soft_sort.py](../exp/sim_soft_sort.py)，**明文模型，不是加密量測**；每列 20000 次、候選是 Digits 隨機抽的記錄；輸出 [results/sim_soft_sort.txt](../results/sim_soft_sort.txt)）：

| 候選數 L | 標籤與精確 kNN 不同 | 輸出不是乾淨的 one-hot | 距離最大誤差（最壞） |
|---|---|---|---|
| 8 | 2.3% | 3.7% | 0.015 |
| 16 | 3.4% | 4.9% | 0.020 |
| 32 | 3.4% | 4.4% | 0.031 |

- 對照組（精確排序後同一個 ArgMax 多項式）是 0%，所以這些差異都來自比較器。
- 因此**不能宣稱標籤 100% 一致**。換比較精細的比較器可以降低，但不會歸零，見下方。
- 實際的候選是各雲過濾後的近鄰，距離分布和隨機抽樣不同，這個比例可能不同，沒有評估。
- L=16 的加密成本估計（**外推**）：原比較器約 224 次 bootstrap、每查詢約 10 分鐘；精細比較器約 256 次、約 11 分鐘。

### 換成較精細的比較器（`FHEParams::fine_comparator`，預設關閉）

**明文模擬**，同一批 20000 次試驗（[results/sim_soft_sort.txt](../results/sim_soft_sort.txt) 有全部 6 組設計）。數字是標籤與精確 kNN 不同的比例：

| 比較器（可分辨差距／誤差上限） | 每次比較交換層數 | L=8 | L=16 | L=32 |
|---|---|---|---|---|
| 0.01／0.05（原本） | 11 | 2.28% | 3.36% | 3.37% |
| 0.01／0.01 | 11 | 1.99% | 2.90% | 2.77% |
| 0.003／0.01（選用） | 13 | 0.53% | 0.78% | 0.73% |

**加密實測**（L=8，其餘設定與上面相同；[results/boot_coord_fine_20261207.txt](../results/boot_coord_fine_20261207.txt)）：

| 項目 | 原比較器 | 精細比較器 |
|---|---|---|
| 排序 3 組的標籤位置 | 6/8、8/8、8/8 | 8/8、8/8、8/8 |
| 排序距離最大誤差 | 0.010–0.011 | 0.0009–0.0018 |
| 端到端標籤一致 | 6/6 | 6/6 |
| bootstrap 次數／查詢 | 51 | 67 |
| Coordinator 時間／查詢 | 約 141 s | 約 180 s（多約 28%） |
| 尖峰記憶體 | 12.4 GB | 12.6 GB |

- 預設仍是原比較器：不用 bootstrapping 的 demo（depth 52）放不下 13 層的版本；demo 已重跑通過。
- 精細版有一組（兩筆距離只差 0.0006）加密結果和明文模型差到 0.003，比原比較器的最大差 7e-4 大。推測是多項式較陡、CKKS 雜訊被放大，沒有驗證。
- 加密只有 3 組排序和 6 個查詢，看不出 0.5% 和 2.3% 的差別；比例的結論來自明文模擬。

## 壓縮接上端到端（2026-12-08，`FHEParams::send_towers`，預設關閉）

**做了什麼。** 開啟時，雲端先把分數用公開範圍正規化到 [0,1]，把距離和標籤密文壓到指定的 tower 數，再重加密；Coordinator 收到後在需要時 bootstrap。正規化移到雲端是因為壓到 2 層後，Coordinator 沒有多的層可以先做這一步。預設 0 就是原本行為，原本的 demo 仍通過。

設定和上一節相同（ring 32768、深度 37、**非 128-bit**、原比較器、2 朵雲各 4 筆、k=3）。傳輸量是 16 個密文序列化後的實際大小。原始輸出：[results/comm_e2e_20261208.txt](../results/comm_e2e_20261208.txt)。

| 送出的 tower 數 | 雲端送出（8 個候選） | bootstrap／查詢 | Coordinator | 雲端＋Coordinator | 標籤一致 |
|---|---|---|---|---|---|
| 38（不壓縮） | 314.7 MB | 51 | 136.3 s | 144.4 s | 6/6 |
| 24 | 201.4 MB | 67 | 160.3 s | 169.3 s | 2/2 |
| 13 | 109.1 MB | 83 | 189.1 s | 196.6 s | 2/2 |
| 2 | 16.8 MB | 99 | 223.1 s | 232.2 s | 6/6 |

時間是各查詢的平均；尖峰記憶體約 12.1–12.5 GB，四組相近。

- **壓到 2 層：傳輸量少約 19 倍，計算多約 88 s（61%）。** 不壓縮時密文帶來的層數夠做前 3 階排序；壓縮後這 3 階也要 bootstrap（多 48 次）。
- **網路快的時候壓縮反而比較慢。** 只算計算加傳輸（**推算**，假設兩朵雲的資料依序經過 Coordinator 的同一條連線）：頻寬高於約 36 Mbit/s 時不壓縮最快；低於約 21 Mbit/s 時壓到 2 層最快。
- 每個候選：不壓縮 39.3 MB、2 層 2.10 MB。外推到 M=10、K_out=2048 是約 806 GB 和 43 GB（**外推**；Coordinator 目前也排不了那麼多筆）。
- 19 倍是跟「同一組參數的不壓縮密文」比。跟稿件參數（ring 16384、depth 21）的 11.55 MB 比，2.10 MB 是少 5.5 倍。
- 24 層和 13 層各只跑 2 個查詢。

## 準確率：明文基準（2026-12-07，[exp/plain_accuracy.py](../exp/plain_accuracy.py)）
**明文 k-NN，不是加密量測。** Digits、500 筆測試／1297 筆資料庫、k=5。原始輸出：[results/plain_accuracy_digits.txt](../results/plain_accuracy_digits.txt)。

| 指標 | 稿件 | 100 組隨機切分：平均（最小–最大） |
|---|---|---|
| Top-1 | 98.2% | 98.43%（97.4–99.6） |
| Top-3（得票前 3 名的類別） | 98.8% | 99.66%（98.8–100） |
| Top-3（最近 3 筆的標籤） | 98.8% | 99.51%（98.6–100） |

- Top-1 的 98.2% 在正常範圍內。Top-3 的 98.8% 偏低，落在隨機切分分布的最底端。
- 100 組切分裡沒有一組同時得到 98.2% 和 98.8%（兩種 Top-3 定義都沒有）；另外試的 6 種常見固定切分也沒有。稿件沒寫切分方式和 Top-3 定義，所以不能說稿件的數字一定錯，只能說目前重現不出來。

### 改用 UCI 訓練集當資料庫（[exp/plain_accuracy_uci.py](../exp/plain_accuracy_uci.py)）
**明文，不是加密量測。** 資料庫是 UCI `optdigits.tra`（3823 筆，下載網址寫在腳本開頭，沒有收進 repo），查詢來自 UCI test set（1797 筆）。原版碩論寫的是 k=3、從 test set 抽 500 個查詢。原始輸出：[results/plain_accuracy_uci.txt](../results/plain_accuracy_uci.txt)；只用 1797 筆的 k=3 版本：[results/plain_accuracy_digits_k3.txt](../results/plain_accuracy_digits_k3.txt)。

| 設定 | Top-1 | Top-3（得票前 3 類） | 10000 組 500 筆抽樣中，剛好 98.2／98.8 的組數 |
|---|---|---|---|
| k=3，1797 個查詢全跑 | 97.83% | 99.17% | 60 |
| k=5，1797 個查詢全跑 | 97.89% | 99.44% | 8（Top-3 改算最近 3 筆時為 70） |

- 稿件的兩個數字和這種切法相容。這不能證明當初就是這樣算的。
- 修訂版建議直接報官方切分、1797 個查詢全部的結果，不用抽樣，別人才能重現。

## 還沒解決的事
- **規模**：不用 bootstrapping 時 depth 52 只夠 L=4；加了 bootstrapping 已跑通 L=8（約 141 s）。論文規模（L 到數千）仍做不到：每次比較交換 11 層、階數 O(log²L)；plan B 的量測是每次比較交換約 3.2 次 bootstrap，所以 Coordinator 不可能直接排 M×K_out 筆，必須先由本地過濾把候選壓到很小。
- **本地過濾**：論文的 pivot Quick-Select 已有加密版（上一節），非模糊記錄的遮罩正確、壓縮會因門檻附近的單筆記錄而整批失敗（見上一節的診斷）、成本外推每朵雲每查詢約 40 小時；packed Bitonic 是另一條備案（更快，但準確度在 n=64 也不足）。兩者都還沒接上 Coordinator，HEAD 的占位程式沒有動。
- **論文參數**：ring 16384／depth 21 下，這條流程只能排 2 筆候選。

## 不確定與限制
- 修復版是 WSL 裡的變體（`varfix`：HYBRID＋RotSum），repo 與 HEAD 原始碼都沒動。KeyManager 那一行與 RotSum 那一行是否要寫回正式程式，由你決定。
- `t_inner_product` 的單次計時包含加密與編碼，約高估 0.1–0.2 s；每筆 0.77 s 的端到端數字不受影響。
- 距離誤差只量 20 組、N=20，不是論文的 100 組。N 掃描只做到 80（每個點約 1 分鐘以上），1000 是線性外推。
- 依你的要求沒有改動 HEAD 的演算法。唯一的修補版本是 RotSum 一行（`varrot`，只存在於 WSL 的 `~/cpknn/repro`），目的是確認誤差來源。

## 重跑方式
先在 WSL 匯出資料與建置：

```
python3 exp/export_digits.py ~/cpknn/repro/digits.csv
bash exp/repro_build.sh <repo 的 /mnt 路徑> <HEAD 原始碼目錄>
```

執行檔在 `~/cpknn/repro/repro_ch7`，模式：`pre`、`unit`、`dist`、`local`、`e2e`，參數見檔頭註解。

本地過濾（packed）建置與執行：`bash exp/build_packed.sh <repo 的 /mnt 路徑>`，再 `bash exp/run_packed_mid.sh <n> <查詢數> <K_cap>`（從 WSL 執行，輸出在 `~/cpknn/repro/packed_filter`）。

本地過濾（pivot Quick-Select）：`bash exp/build_qs.sh <repo 的 /mnt 路徑>`，再 `bash exp/run_qs.sh <輸出名> --n 32 --queries 2 --T 8 --Kt 8 --kcap 16 --k 5 --compact 1 --sharpen 6 --esq 2`（從 WSL 執行）。診斷：加 `--only 1 --debug 1`，再 `python3 exp/diag_compact.py results/<輸出名>.txt exp/sign_eq.h 32 16 2`；失敗頻率：`python3 exp/sim_compact_fail.py ~/cpknn/repro/digits.csv exp results/qs_diag_n32_q1.txt 2000`。
