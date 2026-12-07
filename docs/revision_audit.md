# CP-kNN TCC 修訂：程式 vs 論文稽核（對應待辦 1、2、4、5）

稽核對象：git HEAD 的 `src/CloudEntities.cpp`（633 行完整版；工作樹與 WSL 內的 180 行是縮減骨架）、`src/main.cpp`、`include/FHE_Params.h`，以及 Downloads 內 `chapter5-Proposed-scheme (7).tex`、`chapter7-experiments (3).tex`。
限制：我無法確認論文數據是哪個版本的程式跑出來的。下列「程式」結論僅針對 HEAD 這份。

## 一、必須先處理（會影響論文宣稱）

| # | 發現 | 位置 | 影響 |
|---|------|------|------|
| A1 | `HomomorphicQuickSelect` 是占位實作：算完 mask 與 SecureSum 後直接丟棄，回傳前 `k_out` 筆（註解自述 "simplified"）。 | HEAD `CloudEntities.cpp` ~L340–375 | 程式沒有做任何本地過濾；待辦 2 的「100% 一致」不能當證據。 |
| A2 | `BitonicTopK` 不是排序網路：只把 `min` 寫回位置 i，從不寫 `max` 到位置 l，`direction_up` 被忽略；補齊用「複製最後一筆」而非 Δ。 | HEAD ~L487–535 | 結果不保證是全域前 k；與第 5 章 Δ 補齊敘述不符。 |
| A3 | 文字版 `PartitionByMask`（Alg. 6）在 `cnt < K_out` 時保留「≥ pivot」那側，丟掉「< pivot」那側。小於 pivot 的正是前 K 名，會被誤刪。 | ch5 約 L380–407 | 演算法本身不正確，不只是實作問題。正確做法：`cnt < K` 時把 `< pivot` 全部收進輸出，在 `≥ pivot` 側以 `K − cnt` 繼續；`cnt ≥ K` 時丟 `≥ pivot` 側。 |
| A4 | 文字 `SecureCmp(cnt,K) = ApproxLT(K, cnt)` 得到 `1[cnt > K]`（嚴格），但文字宣稱 `cnt ≥ K`。 | ch5 L340–343 | 邊界差一。整數計數可改 `ApproxLT(K − 0.5, cnt)`。 |

## 二、待辦 5（距離與縮放）逐項

- **分數式與正負號：一致。** 文字 `ct_d = ‖x‖² − 2·ip`；程式 `EvalSub(norms[j], 2·ip)`。`ApproxLT(a,b)≈1[a<b]`，程式用 `z=a−b`、輸出 `0.5(1−sgn z)`，也一致。
- **多項式不一致。** 文字：單次 `P3(z)=α1 z+α3 z³`，α 由離線校準（預設 0.999 / −0.330）。程式：固定 `{1.5,−0.5}` 的複合多項式迭代 2 次，且深度不足時提早停止。要改文字或改程式。
- **縮放沒做。** `FHEParams::tau_inv` 預設 1.0，`main.cpp` 從未設定；程式註解寫「1/8」但沒有程式碼支持。UCI Digits 的 `‖x‖²−2⟨x,q⟩` 若未正規化，數值遠超 [−1,1]，多項式會發散。需確認實驗資料是否先正規化到小範圍，並在文字中寫明 τ 的選法（τ ≥ 分數最大差的上界）。
- **參數不符。** `main.cpp` 設 `k_out_local = 10`、`k_nearest = 5`，預設 ring 與 depth 也不是論文的 16384 / depth 21 / 50 bit。論文的 K_out = 2048 沒有對應的程式設定。
- **打包說法互相衝突。** ch5 與程式：一筆記錄一個密文、特徵維度放 slot、一次一個查詢。ch7：一個密文服務 8192 個查詢，並以此攤提 13.5 GB。兩者要擇一：
  - 若維持「一筆一密文」，ch7 的 1.69 MB/query 攤提要刪掉。
  - 若要「slot = 查詢」，每個特徵維度需要獨立密文（d=64 個），內積改為 64 次乘加而非 RotSum，ch5 的 InnerProduct 與 `ScatterByIndex` 都要重寫。

## 三、待辦 2（不會誤刪）可直接寫進論文的部分

**引理（精確比較下）。** 設各雲 i 回傳其本地分數最小的 K_out 筆，K_out ≥ k。令 S 為全域前 k 名。若某個 s ∈ S 屬於雲 i 但不在其本地前 K_out，則雲 i 內至少有 K_out ≥ k 筆排序在 s 之前（分數較小，或同分但依破同分規則在前）。這些記錄的全域排名也都在 s 之前，所以 s 的全域排名 > K_out ≥ k，與 s ∈ S 矛盾。
**同分：** 以固定的公開規則（雲編號、本地序號）破同分，則本地前 K_out 與全域前 k 在同一全序下成立，引理照常。若同分兩筆都要保留（會議記錄 #5 的立場），需寫成「回傳的是 ≤ 第 K_out 小分數的所有筆，上限 K_out」，但固定形狀要求此集合大小恆為 K_out，兩者無法同時成立，要選一個。
**近似比較的風險：** 成立的前提是 ApproxLT 在 |a−b| ≥ ε 時誤差 < 0.5。分數差 < ε 的兩筆可能被錯序。誤刪僅發生在「第 K_out 名與第 K_out+1 名分數差 < ε」且後者其實屬於全域前 k，因 K_out ≥ k 且通常 K_out ≫ k，需要該邊界附近的分數落在全域前 k 內，機率極低但非零。應給出 ε 與多項式誤差的關係式，並以實驗量化。
**實驗缺口：** K_out=2048 ≥ N ≤ 2000，過濾沒有作用。證據必須用 N ≫ K_out（例如 N=2000、K_out=64/128/256）並對比明文 kNN。

## 四、各待辦的建議做法與依賴

1. **ObliviousFilter 重寫**：先決定走記憶中的 plan A（Quick-Select，K_cap 與剪枝目標 K 分開）還是 plan B（本地 Bitonic）。B 已量測，每次 compare-swap 約 3.2 次 bootstrap，n≥32 不可行，所以 B 只能當小 n 的對照組。重寫須含：正確性（見 A3 修正）、深度（每輪 ApproxLT + SecureSum + PrefixSum 的層數 × T）、比較次數（每輪 n 次）、固定形狀（輸出恆為 K_out、輪數 T 公開、不洩漏 N_i 須將 N_i 補到公開上限 N_max）。
2. **MergeCandidates**：輸入 M×K_out 筆已轉到 pk_ζ 的密文；Δ 須大於任何有效分數且在 ApproxLT 有效區間內；標籤以同一組 selector mask 與分數一起移動（CompareSwap 對 d 與 y 使用同一個 mask）；補到 2 的次方用 Δ 與零標籤。PRE 方案與 CKKS 的搭配（OpenFHE PRE 的噪聲與可再加密次數）要補，目前文字沒有。
3. **多 Coordinator 與樹狀結構**：深度是瓶頸。以 L=M·K_out、一次排序，Bitonic 約 log²L 階，每階一個 ApproxLT；depth 21 撐不住。樹狀合併每節點只排 2·K_out 筆，每層深度固定，但層數 log₂M，且每層都要 PRE 或 bootstrap。需要先量測 ApproxLT 單次深度（複合 2 次約 7–8 層）與 PRE 後剩餘深度。
4. **大資料集**：依你的估計 N=6 萬約 40 小時，需要先把本地距離計算平行化（記錄間獨立，可直接多執行緒）。
5. **公開程式碼**：先修掉 A1/A2 再公開，否則審稿人讀到占位實作會直接否定實驗。
6. 第 9、10 項（四種 kNN 變體、九篇文獻）是文獻整理，不依賴程式，可由宣宇獨立進行。

## 五、需要你確認的事

- 論文數據來自哪個版本的程式？HEAD 的過濾與排序是占位，若論文數據來自它，過濾與排序的時間與正確率都不能引用。
- 打包模型選哪一種（見二）。
- 同分策略選哪一種（見三）。

## 六、ObliviousFilter（pivot Quick-Select）修正版的區間形式（2026-12-07）

**修正後的語意。** 每輪取公開位置 `π_t` 的值 `v_t`；`cnt = #{存活且 < v_t}`。`cnt ≥ r`：丟棄 `≥ v_t` 側（pivot 一併丟棄）；`cnt < r`：把 `< v_t` 側收進輸出、`r -= cnt`、`≥ v_t` 側（含 pivot）繼續。這取代 ch5 Alg. 6 的 `m_s = dir·m + (1−dir)(1−m)`（`cnt<K` 時保留 `≥pivot` 側，A3）。

**等價的區間形式。** 令 `B(v) = #{d_j < v}`、`c_t = 1[B(v_t) ≥ K_t]`，則 T 輪後存活＋已收的集合恰為
`{ j : d_j < hi }`，`hi = min{ v_t : c_t = 1 }`，
遮罩 `m_j = Π_t (1 − c_t·(1 − b_jt))`，`b_jt = ApproxLT(d_j, v_t)`。
`cnt ≥ r ⇔ B(v) ≥ K_t`（`r = K_t − 已收數`），`v` 低於已收邊界者必有 `c=0`、高於 hi 者不改變 hi，所以不必追蹤 lo 與已收計數。pivot 本身以嚴格 `<` 排除在自己的計數之外。
**證據：** `exp/sim_filter_interval.py` 對 Digits（100 個查詢）、`K_t ∈ {32,64,128,256}`、`T ∈ {8,24,48}` 共 1200 組設定，與逐輪狀態機版（V1）的輸出集合逐一比對，0 組不一致（`results/sim_filter_interval.csv` 的 partA 列）。限制：V1 指「pivot 取原清單位置、不逐輪壓縮」，逐輪壓縮的版本（論文每輪 TakeFirstK）不在此等價範圍內。
**意義：** T 個 pivot 檢定彼此獨立，過濾遮罩沒有跨輪狀態，不需要為它 bootstrap。
**近似比較的明文模型**（同檔 partB，ApproxLT 在 gap 內輸出 0.5）：`K_t=64, K_cap=256, T=32` 漏掉率 0%、超出 K_cap 的比例 1–2%；`K_cap=128` 時 T=32 仍有 6–16% 漏掉，來自輸出超過 K_cap 後依位置截斷。K_cap 與 K_t 的比例要在 4 倍左右。
