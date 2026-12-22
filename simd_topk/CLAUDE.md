# CP-kNN 本地 filter 實驗：SIMD Bitonic top-K

給 Claude Code 的任務說明。整理日期：2026-12-15。請用繁體中文回報，簡短直接。

## 目標

用 SIMD Bitonic top-K 取代論文裡的 ObliviousFilter，在本機用 CKKS 跑出可以放進論文的實驗數據。
要回應的審稿意見：R1-1（filter 的正確性與複雜度）、R1-2（會不會漏掉鄰居）、R1-3／R1-21（K_out 怎麼選）、R1-4（不再需要 T）。

**狀態：這是目前的建議方案，老師還沒正式拍板。** 不要修改論文，也不要覆蓋 repo 裡原本的程式，實驗放在獨立資料夾。

## 演算法

採用老師的 Non-Interactive CKKS Bitonic Partitioning 的 Phase 1、2，並做以下調整：

| 項目 | 做法 |
|---|---|
| Phase 1 | 切成 K_out 大小的區塊，各自 bitonic 排序，升降序交替（同老師） |
| Phase 2 | 區塊兩兩比較，留較小的一半，再 merge，直到剩一塊（同老師） |
| Phase 3 | 拿掉 |
| 結尾 | 直接取前 K_out 格，順序不保證 |
| 密文放法 | 全部距離放同一個密文（SIMD），用 rotation 對齊要比較的兩格 |
| 平手 | 距離 × N + 索引，每筆都不同 |
| label | 用同一個交換位元 w 跟著距離換 |

限制：N 和 K_out 都是 2 的次方，且 K_out ≤ N/2；資料不足 N 筆時補 dummy（距離設成公開上界）。

每一層：

    diff = lo遮罩 · (D − rot(D, h))
    s    = sign(diff)，沒用到的格子先填 0.5
    w    = (1 ± s)/2 · lo遮罩
    t    = w · diff
    D'   = D − t + rot(t, −h)        # label 同樣處理，共用 w

層數（r = log2 K_out，m = log2 N）：r(r+1)/2 + (m−r) + (m−r−1)·r。N = 2048 時，K_out = 8／16／32 分別是 35／41／46 層。

**正確性：** 只要 K_out ≥ k 且比較器精度足夠，全域前 k 名一定會留在各雲的 K_out 筆裡。

## 不能違反的規則（前面都踩過）

1. **sign 的輸入不能是 0。** 沒用到的格子填 0.5，平手用索引打破。實測過：不處理平手時，最後的密文會解密失敗。
2. **bootstrapping 用兩次迭代版**（`EvalBootstrap(ct, 2, 18)`）。單次的誤差約 3×10⁻⁶，比最小間距 2.7×10⁻⁸ 大。
3. **f₃ 疊 28 次。** 這是 N = 2048、digits 距離範圍下的設定。換資料集或 N 時要依最小間距重算。
4. **sign 的輸入要落在 [−1, 1]**，dummy 也要算進範圍。
5. **解密只能用來對答案**，不能把解密後的值餵回計算。
6. **實測和推估要分開寫。** 不要外推後當成實測，也不要手填數字。用 `HEStd_NotSet` 跑的結果一律標「非 128-bit 安全」。

## 檔案

| 檔案 | 用途 |
|---|---|
| `simd_topk.py` | 主程式：`plain`／`probe`／`run` 三種模式 |
| `reference/teacher_bitonic_partition_ckks.py` | 老師原版（一筆一個密文）的小規模對照 |
| `reference/*.txt` | 雲端跑過的原始紀錄 |

## 環境

OpenFHE 的 Python 套件只有 Linux 版，Windows 上要在 WSL（Ubuntu 24.04）裡跑。

    python3 -m venv ~/ckks && source ~/ckks/bin/activate
    pip install openfhe scikit-learn numpy
    nproc; free -g

雲端用的是 openfhe 1.6.1.1.24.4、Python 3.13。WSL 預設只能用主機一半的記憶體，不夠時在 `%UserProfile%\.wslconfig` 設定，再執行 `wsl --shutdown`：

    [wsl2]
    memory=28GB
    swap=16GB

改 `.wslconfig` 和 `wsl --shutdown` 之前先問使用者。

## 實驗步驟

照順序做。每一步都先回報結果，沒通過就停下來，不要往下跑。

### 步驟 1：明文檢查（約 1 分鐘）

    python3 simd_topk.py plain --kout 8 16 32

通過條件：六行都是 500/500。

### 步驟 2：單層測試，不安全參數（約 1–2 分鐘）

    python3 simd_topk.py probe --logring 13

通過條件：errD、errY 都在 10⁻¹⁰ 以下，bootstrapping 後剩約 15 層。記下這台機器的每層秒數。

### 步驟 3：完整流程，不安全參數

    python3 simd_topk.py run --queries 0 1 2 3 4 5 6 7 8 9 --kout 8 2>&1 | tee out_k8.log

- 雲端 2 核心一筆約 28 分鐘。先用步驟 2 的結果估總時間，跟使用者確認再跑。
- 測試集已經打亂，用 0–9 即可，**不要挑查詢**。
- 通過條件：`out/results.csv` 的 correct 全部是 True。只要有一筆錯，就找出第一個誤差變大的層再回報。

### 步驟 4：安全參數單層測試（最重要）

    /usr/bin/time -v python3 simd_topk.py probe --secure 2>&1 | tee out_secure_probe.log

- 預期 OpenFHE 會選 ring 2¹⁷。**外推**約需 32 GB、每層約 13–17 分鐘（2 核心），沒有實測過。
- 要記錄：ring、記憶體峰值、單次 bootstrapping 秒數和誤差、每層秒數。
- 被 Killed 就是記憶體不足，先回報，再依序試：`--budget 4 4`（金鑰可能較小，但 bootstrapping 後剩的層數會變少）、換記憶體更大的機器。
- **不要改成 ring 2¹⁶ 硬跑。** 128-bit 下 ring 2¹⁶ 在 scale 50 時最多約深度 24，而這組設定的 bootstrapping 自己就用掉約 21 層，剩下的不夠做一次 f₃。

### 步驟 5：依步驟 4 的結果決定規模

把估計時間告訴使用者，由他決定安全參數要跑幾筆：

    python3 simd_topk.py run --secure --queries 0 --kout 8

### 步驟 6：K_out 的影響（不安全參數）

    python3 simd_topk.py run --queries 0 1 2 --kout 16 32

### 步驟 7：one-hot label

論文的 label 是 one-hot，要 10 個密文，每個都要 bootstrapping，會慢很多：

    python3 simd_topk.py probe --onehot

先看單層時間，再跟使用者討論要用 one-hot，還是先帶類別編號、最後再轉成 one-hot。

## 之後才做（還沒有程式，開始前先跟使用者確認）

1. **密文下算距離。** 目前的輸入是明文算好再加密的距離。可參考 `exp/ckks_fullenc/ckks_fullenc.py` 的做法：64 個特徵欄位各一個密文。
2. **接上多雲流程。** 另有 `multicloud.py` 跑過 PRE → Coordinator 排序 → 投票 → argmax，但候選是用明文選的。把本實驗的輸出接進去，才是完整流程。每個雲的資料要各自切分，索引要用全域編號。
3. **PRE 換成 HRA 安全模式**（目前是 `INDCPA`）。
4. **更大的資料集**和不同的 k。

上面兩支舊程式可能在 `C:\Users\cwacwacat\Desktop\ckks\ckks_bitonic\exp\` 底下，請先確認是否存在。

## 已有的結果（雲端，2 核心，ring 2¹³，非 128-bit 安全）

| 實驗 | 結果 |
|---|---|
| 明文，500 筆查詢，K_out = 8／16／32，精確比較器和 f₃ 疊 28 次 | 全部 500/500 |
| SIMD 版，N = 2048、K_out = 8，1 筆查詢 | 正確；35 層共 1687 秒；誤差 5.4×10⁻¹¹ |
| 單層，穩定狀態 | 約 48–51 秒，8 次 bootstrapping，佔 95% 時間 |
| one-hot label，N = 16、K_out = 4，2 筆查詢 | 都正確；每層約 85 秒，17 次 bootstrapping（只帶類別編號時 8 次） |
| 老師原版，N = 16、K_out = 3 | 8/8 正確，47 次比較，2788 秒（單執行緒） |
| 老師原版，N = 8、K_out = 6 | 8/8 正確 |
| 老師原版，有平手且不處理 | 解密失敗 |
| 老師原版，有平手但加上索引 | 8/8 正確 |

## 回報格式

每個步驟完成後回報：指令、機器規格（CPU、執行緒數、記憶體）、通過與否、關鍵數字、跟上表的差異。最後整理成一份 `RESULTS.md`，實測和推估分開列。
