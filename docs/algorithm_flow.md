# CP-kNN 運作流程與演算法整理（2026-12-07）

依據：碩論第 5 章 `chapter5-Proposed-scheme (7)_nobf_fix.tex`、投稿版 `PPkNN_MS__IEEE_(1).pdf`、本 repo 的 `src/`、`exp/`。

## 1. 角色與金鑰

| 角色 | 持有 | 工作 |
|---|---|---|
| KM/HSM（可信） | 所有私鑰 | 產生金鑰、發 `rk_{i→ζ}`、`rk_{ζ→Q}` |
| 資料雲 Cloud_i（M 朵） | `pk_i`、加密資料、`rk_{i→ζ}` | 算距離、本地過濾、轉加密 |
| 協調雲 Cloud_ζ | `pk_ζ`、`rk_{ζ→Q}` | 合併、全域 Top-k、投票、ArgMax |
| 查詢者 Q | `sk_Q` | 加密查詢、解密最後結果 |

## 2. 整體流程

```
離線  每筆 (x_j, y_j) 加密成 ( Enc(x_j), Enc(||x_j||^2), Enc(OneHot(y_j)) )
      預先加密常數：0、1、大距離 Δ、各類別 one-hot e_c

線上
 Q ──Enc(pk_i, q)──▶ Cloud_i
                      ① d_j = ||x_j||^2 − 2<x_j, q>
                      ② ObliviousFilter → 固定 K_out 筆 (距離, 標籤)
                      ③ PRE 轉到 pk_ζ
                            │
                            ▼
                    Cloud_ζ
                      ④ MergeCandidates（共 L = M·K_out 筆）
                      ⑤ BitonicTopK → 最近的 k 筆
                      ⑥ OneHotSum → 各類別票數
                      ⑦ ArgMax → 最高票類別
                      ⑧ PRE 轉到 pk_Q
                            │
 Q ◀──一個密文──────────────┘ 解密得到類別
```

分數省略 `||q||^2`，因為它對每筆都相同，不影響排序。

### Algorithm 1　SingleCloud_kNN（每朵資料雲）

```
輸入：ct_q、{(ct_x, ct_||x||², ct_y)}_{j=1..N}、K_out、T、seed_i、rk_{i→ζ}
1  for j = 1..N:
2      ct_ip ← RotSum(ct_x_j ⊙ ct_q)
3      ct_d_j ← ct_||x_j||² − 2·ct_ip
4  C ← ObliviousFilter({(ct_d_j, ct_y_j)}, K_out, T, seed_i)
5  回傳 { (ReEnc(ct_d), ReEnc(ct_y)) : C 中每一筆 }      // 恰好 K_out 筆
```

### Algorithm 2　MultiCloud_kNN（協調雲）

```
1  D ← C_1 || C_2 || … || C_M
2  {(ct_d_t, ct_y_t)}_{t=1..k} ← BitonicTopK(D, k)      // 長度補到 2 的次方，補 (Δ, 0)
3  ct_cnt ← Σ_t ct_y_t                                   // slot c = 類別 c 的票數
4  ct_out ← ArgMax(ct_cnt)
5  回傳 ReEnc(rk_{ζ→Q}, ct_out)
```

比較器：`ApproxLT(a,b) = (1 − P(( a − b)/τ)) / 2 ≈ 1[a<b]`，P 是近似 sign 的奇多項式。
CompareSwap：`m = ApproxLT(d_a, d_b)`，距離與標籤用同一個 m 做 `min = a·m + b·(1−m)`、`max = a·(1−m) + b·m`。

## 3. 本地過濾 ObliviousFilter

目的：每朵雲從 N 筆中固定回傳 K_out 筆，流程不能依密文內容分支。

### 3.1 論文現行寫法

```
for t = 1..T:
    p    ← 公開索引 PRF(seed||t) 取到的距離
    m_j  ← ApproxLT(d_j, p)
    cnt  ← Σ_j m_j
    dir  ← ApproxLT(K_out, cnt)
    m_s  ← dir·m + (1−dir)·(1−m)
    C    ← 依 m_s 壓縮（PrefixSum + ScatterByIndex），取前 K_out 筆，不足補 (Δ,0)
回傳 C
```

**這個寫法是錯的：** 距離 {1,2,3,4,5}、K_out=3、pivot=2 時，cnt=1 < 3，所以 dir=0，保留 {2,3,4,5}，最近的那筆 1 被丟掉。
另外 `ApproxLT(K_out, cnt)` 是 `cnt > K_out`，和文字寫的 `cnt ≥ K_out` 差一。

### 3.2 修正版（草稿：`docs/meeting_1210/oblivious_filter.tex`，只在本機，沒有放進 repo；尚未併入稿件）

參數分成兩個：剪枝目標 K（≥ k）、輸出容量 K_out（≥ K）。每輪獨立問一件事：「pivot 下面是否至少有 K 筆？」

```
輸入：{(s_j, y_j)}_{j=1..N}、K、K_out、T、公開 pivot 位置 π_1..π_T
1  for t = 1..T:                                  // 各輪互相獨立，可平行
2      b_jt ← ApproxLT(s_j, s_{π_t})；自己那筆設 0
3      c_t  ← ApproxLT(K − ½, Σ_j b_jt)           // 1 = 這個 pivot 合格
4  for j = 1..N:
5      m_j ← Π_t (1 − c_t·(1 − b_jt))             // 比所有合格 pivot 都小才留
6      m_j ← sharpen(m_j)                          // x²(3−2x)，重複數次
7  idx_j ← Σ_{ℓ≤j} m_ℓ
8  for r = 1..K_out:
9      e_jr ← ApproxEQ(idx_j, r)
10     f_r  ← Σ_j e_jr·m_j
11     ŝ_r  ← Σ_j e_jr·m_j·s_j + (1 − f_r)·Δ
12     ŷ_r  ← Σ_j e_jr·m_j·y_j
13 回傳 {(ŝ_r, ŷ_r)}
```

可主張的性質（精確比較下，證明在草稿裡）：

- **不誤刪：** 每朵雲留下的筆數 ≤ K_out 時，全域前 k 名（含同分）都在候選裡。
- **溢出機率：** `(1−p)^T`，分數相異時 `p = (K_out − K + 1)/N`。固定 K_out 時，T 要隨 N 線性成長。
- **成本：** 約 T·N 次距離比較，加 N·K_out 次等值判斷。

限制：遮罩部分加密實測正確；**壓縮（第 7–12 行）不穩定**，n=16 兩個查詢都對，n=32 錯一個。

## 4. 投票取最高類別 ArgMax

投票本身只是加法：`ct_cnt = Σ ct_y_t`。難的是在密文裡找最大值。

### 4.1 論文現行寫法（比較樹）

```
for c = 1..C:  v_c ← RotSum(ct_cnt ⊙ E[c])，葉節點 = (v_c, e_c)
while 節點數 > 1:
    兩兩合併：m = ApproxLT(u, v)
              值   = u·(1−m) + v·m
              標籤 = e_u·(1−m) + e_v·m
    落單的直接晉級
回傳根節點的標籤
```

**問題：** m 不是乾淨的 0/1，標籤會被混在一起。以下是明文模型的結果（P 用程式預設的 `0.999z − 0.330z³`，τ = k）：

| 票數 | 輸出向量 | 說明 |
|---|---|---|
| (2,1,0) | (0.49, 0.25, 0.25) | 取最大值仍對，但不是 one-hot |
| (1,1,1) | (0.25, 0.25, 0.50) | 平手時偏向落單晉級的類別 |

- C=10 時，在「只有一個最高票」的所有票數組合中，k=3 錯 16/100，k=5 錯 808/1390（每種組合算一次，不代表實際資料上的錯誤率）。
- 輸出的混合比例和票數有關，查詢者解密後可能推得票數分布，超出「只洩漏標籤」。

用更陡的比較器可以減輕，但平手仍會得到各半的混合。

### 4.2 現在程式用的版本（`include/onehot_argmax.h`）

想法：類別 c 勝出 ⇔ 它贏過其他每一個類別。把票數向量旋轉，一次比完所有類別。

```
輸入：ct_v，slot 0..C−1 是票數，其餘為 0
1  σ ← k+1；v' ← ct_v / σ
2  u ← v' + Rot(v', −C)                       // 票數區塊複製一份
3  for s = 1..C−1:                            // 可平行
4      r_s ← Rot(u, s)                        // slot c 放類別 (c+s) mod C 的票數
5      off_s[c] ← +0.5/σ 若 c+s < C，否則 −0.5/σ；c ≥ C 的 slot 設 −1/σ
6      m_s ← 0.5 + 0.5·Sign(v' − r_s + off_s)
7  回傳 Π_s m_s                               // 平衡乘法樹
```

- 輸出：勝出類別的 slot ≈ 1，其餘 ≈ 0。平手固定取編號小的。
- 深度：`1 + Sign 層數 + ⌈log2(C−1)⌉`，C=10 時共 13 層。
- 限制：`(k+1)·0.03 ≤ 0.5`，即 k ≤ 15。
- 測試：3×100 組隨機整數票數全對。**前提是票數接近整數**；Bitonic 的近似交換會混合標籤，票數偏離整數時的容忍度還沒單獨量過。

## 5. 實作現況

**2026-12-25 更新：** 主程式的過濾、合併排序和投票已換成 SIMD Bitonic top-K（[`include/simd_topk.h`](../include/simd_topk.h)），測試結果見 [`repro_ch7.md`](repro_ch7.md)。2026-12-26 起，查詢每朵雲只送 1 個密文，由雲端展開；Coordinator 接著各雲的結果做，不再從頭排序。下表是舊流程（`performLocalkNN`、`aggregateAndVote`），程式還留著，但主程式不再使用。

| 步驟 | `src/` 現況 |
|---|---|
| 距離、PRE | 已修好（RotSum、HYBRID key switching） |
| 本地過濾 | **占位**：直接回傳前 K_out 筆；pivot 版在 `exp/qs_filter.*`，未接上 |
| BitonicTopK | 真的排序網路；每次 CompareSwap 11 層，depth 21 不夠 |
| OneHotSum + ArgMax | 4.2 的版本 |

端到端只在很小的設定驗證過（M=2、每雲 2 筆、ring 32768、depth 52，12/12 標籤相符），不是論文的參數。

## 6. 論文要跟著改的地方

1. ObliviousFilter / PartitionByMask：換成 3.2。
2. ParallelTreeArgMax：換成 4.2，成本段落（C−1 次比較、深度 O(log C)）一起改。
3. ApproxLT：文字是單次三次多項式，程式是設計過的複合多項式，要統一。
4. 第 5 章協調端的小節標題寫成「Local Top-K_out Filtering」，內容其實是全域 Top-k。
