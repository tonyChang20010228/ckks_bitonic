# SIMD Bitonic top-K 本機實驗結果

更新：2026-12-30。以下「實測」皆來自本機 log／csv，「推估」另列，未混用。

## 機器

| 項目 | 值 |
|---|---|
| CPU | AMD Ryzen 7 9800X3D，16 執行緒（OMP 預設，全用） |
| 記憶體 | WSL 可用 31 GB + 64 GB swap（`.wslconfig` 未改） |
| 系統 | WSL2 Ubuntu 24.04，Python 3.12.3 |
| OpenFHE | openfhe 1.6.1.0.24.4（雲端為 1.6.1.1.24.4） |
| venv | `~/ckks`（`--without-pip --system-site-packages`，因缺 python3.12-venv） |

## 實測

### 步驟 1：明文檢查 — 通過

`python3 simd_topk.py plain --kout 8 16 32`，500 筆查詢，50 秒。

| K_out | 層數 | exact | f₃^28 | 最大 label 誤差 |
|---|---|---|---|---|
| 8 | 35 | 500/500 | 500/500 | 2.2e-16 |
| 16 | 41 | 500/500 | 500/500 | 2.2e-16 |
| 32 | 46 | 500/500 | 500/500 | 2.5e-16 |

### 步驟 2：單層 probe，ring 2¹³ — 通過（非 128-bit 安全）

`python3 simd_topk.py probe --logring 13`，log：`out_probe13.log`。

| 項目 | 值 |
|---|---|
| 參數 | ring 2¹³，depth 36，scale 59，HEStd_NotSet |
| keygen | 0.6 s |
| 單次 bootstrapping | 1.8 s，剩 15 層，誤差 1.0e-11（最小間距 2.7e-8） |
| 單層（穩定狀態） | 12.2 s，8 次 bootstrapping（11.5 s，94%） |
| errD / errY | 8.0e-12 / 8.9e-12 |
| 記憶體峰值 | 2.07 GB |

### 步驟 3：完整流程，N = 2048、K_out = 8，查詢 0–9 — 通過（非 128-bit 安全）

`python3 simd_topk.py run --queries 0 1 2 3 4 5 6 7 8 9 --kout 8`，log：`out_k8.log`，csv：`out/results.csv`。

| 項目 | 值 |
|---|---|
| 正確 | 10/10（correct 全為 True） |
| 每筆時間 | 平均 352.4 s（348.1–367.7），35 層 |
| bootstrapping | 每筆 274 次，佔 94.6% 時間 |
| 最終距離誤差 | 4.4e-11 – 5.9e-11 |
| 最終 label 誤差 | 4.2e-11 – 5.5e-11 |
| 逐層 errD 最大值 | 6.2e-11（最小間距 2.68e-8，餘裕約 430 倍） |
| 記憶體峰值 | 2.10 GB |
| 總牆鐘時間 | 58 分 50 秒 |

### 與雲端（2 核心）比較

| 項目 | 雲端 | 本機 |
|---|---|---|
| 單層穩定狀態 | 48–51 s | 12.2 s（probe）；完整流程約 10 s/層 |
| 一筆完整查詢 | 1687 s（1 筆） | 352 s 平均（10 筆） |
| 最終誤差 | 5.4e-11 | 4.4–5.9e-11 |

### 步驟 4：單層 probe，128-bit 安全（HEStd_128_classic）— 跑完，未被 Killed

`/usr/bin/time -v python3 simd_topk.py probe --secure`，log：`out_secure_probe.log`。

| 項目 | 值 |
|---|---|
| 參數 | OpenFHE 選 ring 2¹⁷，depth 36，scale 59，budget 3 3 |
| keygen | 9.6 s，RSS 30.98 GB |
| 單次 bootstrapping | 28.8 s，剩 15 層，誤差 2.7e-9 |
| 單層（穩定狀態） | 210.1 s，8 次 bootstrapping（200.2 s，95%） |
| errD / errY | 2.6e-9 / 8.8e-10 |
| 記憶體峰值 | 32.16 GB（超過實體 31 GB，少量用到 swap，major page faults 1540） |
| CPU 使用 | 1465%（約 14.7 執行緒） |
| 總牆鐘時間 | 4 分 12 秒 |

注意：bootstrapping 誤差 2.7e-9 與最小間距 2.68e-8 只差約 10 倍（ring 2¹³ 時約 2700 倍）。

### 步驟 5：完整流程，128-bit，查詢 0 — **未通過（correct = False）**

`python3 simd_topk.py run --secure --queries 0 --kout 8`，log：`out_secure_q0.log`（第一次跑被中斷，只到第 2 層，log 保留為 `out_secure_q0_interrupted.log`）。

| 項目 | 值 |
|---|---|
| 參數 | ring 2¹⁷，depth 36，scale 59，HEStd_128_classic |
| 結果 | correct = False |
| 時間 | 7462 s（2 小時 4 分），每層約 215 s，274 次 bootstrapping（95%） |
| 記憶體峰值 | 32.15 GB |
| 最終誤差 | 距離 7.09e-8（= 最小間距 2.68e-8 的 2.6 倍），label 4.0e-9 |

逐層 errD（摘錄）：

| 層 | 1–4 | 5 | 6 | 10 | 15 | 16 | 20 | 25 | 30 | 35 |
|---|---|---|---|---|---|---|---|---|---|---|
| errD | ≤2.2e-12 | 3.0e-9 | 5.9e-9 | 1.5e-8 | 2.6e-8 | 2.9e-8 | 4.0e-8 | 5.1e-8 | 6.0e-8 | 7.1e-8 |

- 第一個誤差變大的層：**第 5 層**（sort h=2），2.2e-12 → 3.0e-9，量級等於單次 bootstrapping 誤差（步驟 4 為 2.7e-9）。
- 之後每層穩定增加約 2.2e-9，沒有突然跳動；第 16 層超過最小間距。
- 研判（未驗證）：D 從第 5 層起每層 bootstrapping 一次，誤差逐層累加。最終解碼用 round(D·S)，誤差 2.6 個單位就會把鍵值四捨五入錯，所以 correct = False。比較器有沒有換錯，目前的輸出無法區分。

### 步驟 5 後續：調高 bootstrapping 精度參數（128-bit probe）— 失敗

`probe --secure --prec 22`／`--prec 25`，log：`out_secure_probe_prec22.log`、`out_secure_probe_prec25.log`。

| prec | 單次 bootstrapping 誤差 | 秒數 | 單層 |
|---|---|---|---|
| 18（步驟 4） | 2.7e-9 | 28.8 s | 210 s，errD 2.6e-9 |
| 22 | 7.9e-7 | 33.9 s | 解密失敗（approximation error too high） |
| 25 | 1.5e-5 | 28.7 s | 解密失敗（同上） |

調高 prec 反而讓誤差變大 300–5000 倍。研判（未驗證）：`EvalBootstrap(ct, 2, prec)` 的 prec 是「單次 bootstrapping 實際精度」的估計值，要跟實際值相符；設得比實際高，第二次迭代就修正過頭。ring 2¹⁷ 下單次 bootstrapping 的實際精度還沒量過。

### bootstrapping 精度量測（`boot_prec.py`）

輸入為查詢 0 的距離向量（值域 [0, 0.9)），每組 2 次取最大誤差。log：`out_bootprec13.log`、`out_bootprec_secure.log`。

| 設定 | ring 2¹³（非 128-bit 安全） | ring 2¹⁷（128-bit） |
|---|---|---|
| 單次 | 2.6e-6（18.5 bit），0.8 s | 1.1e-4（13.1 bit），15.9 s |
| 兩次，prec 12 | — | 3.2e-8（24.9 bit） |
| 兩次，prec 14 | — | 7.9e-9（26.9 bit） |
| 兩次，prec 15 | — | 3.4e-9（28.1 bit） |
| 兩次，prec 16 | 3.7e-11（34.7 bit） | 2.0e-9（28.9 bit） |
| 兩次，prec 17 | 1.9e-11（35.6 bit） | **1.4e-9（29.4 bit，最佳）** |
| 兩次，prec 18 | 9.5e-12（36.6 bit） | 2.9e-9（28.3 bit） |
| 兩次，prec 19 | 4.8e-12（37.6 bit） | 1.4e-8（26.1 bit） |
| 兩次，prec 20 | 3.4e-12（38.1 bit） | 4.6e-8（24.4 bit） |

- 兩次迭代 bootstrapping 剩 15 層，每次約 25.5 s（ring 2¹⁷）。記憶體峰值 29.5 GB（此程式只產生 1 組 rotation key）。
- OpenFHE 只支援 1 或 2 次迭代。
- ring 2¹⁷ 下單次 bootstrapping 只有 13 bit，兩次迭代最好約 29 bit（1.4e-9），只比 prec 18 好約 2 倍。最小間距 2.68e-8 只有約 25 bit 的餘裕。

### 誤差來源診斷與 `--clean`（2026-12-16）

追蹤每次 bootstrapping 的位置（ring 2¹³，暫存診斷程式）：v1 從第 5 層起，**D 與 label 每層都被 bootstrapping**，因為 t = w·diff 的層數被 sign 輸出的低層數 w 拉低。sign 之後對 g 補做的 bootstrapping 實際上沒有發生（先前推論錯誤）。

`simd_topk.py --clean`（v1 備份於 `reference/simd_topk_v1.py`，精確算術下結果相同）：
- t 改用未乘遮罩的 diff（w 已含遮罩）→ D 每層只用 1 層。
- 若 w 會把 t 拉到比 D 低，就先刷新 g：bootstrapping + 1 次 f₃（f₃ 在 ±1 附近消去 bootstrapping 誤差）。
- 結果：D 約每 9 層才 bootstrapping 一次，每層 bootstrapping 總數不變（約 8 次）。

| 實驗 | 結果 |
|---|---|
| ring 2¹³（非 128-bit 安全），`--clean`，查詢 0 完整 35 層 | correct = True；誤差 1.7e-11／1.3e-11；368 s；273 次 bootstrapping（`out_clean13_q0.log`，`out/results_v2.csv`） |
| ring 2¹⁷（128-bit），prec 17，`--clean`，查詢 0 前 12 層 | 見下表；每層 183–241 s（平均約 213 s）；記憶體峰值 32.15 GB；42 分 36 秒（`out_secure_clean_l12.log`） |

ring 2¹⁷ 逐層 errD，v1（步驟 5，prec 18）對 `--clean`（prec 17）：

| 層 | 1–4 | 5 | 9 | 10 | 11 | 12 |
|---|---|---|---|---|---|---|
| v1 | ≤2.2e-12 | 3.0e-9 | 1.3e-8 | 1.5e-8 | 1.8e-8 | 2.0e-8 |
| `--clean` | ≤3.8e-12 | 3.8e-12 | 3.5e-12 | 1.1e-9 | 1.1e-9 | 1.0e-9 |

第 10 層（D 的第一次 bootstrapping）跳到 1.1e-9，之後不再增加。第 12 層誤差比 v1 小 20 倍。

### 128-bit，prec 17，`--clean`，查詢 0 完整 35 層 — **通過（correct = True）**

`python3 simd_topk.py run --secure --prec 17 --clean --queries 0 --kout 8`，log：`out_secure_clean_q0.log`，csv：`out/results_v2.csv`。

| 項目 | 值 |
|---|---|
| 參數 | ring 2¹⁷，depth 36，scale 59，HEStd_128_classic，`EvalBootstrap(ct, 2, 17)` |
| 結果 | correct = True |
| 最終誤差 | 距離 3.17e-9（最小間距 2.68e-8 的 0.12 倍），label 1.52e-9 |
| 時間 | 7397.7 s（2 小時 3 分），每層 188–243 s，273 次 bootstrapping（7036 s，95%） |
| 記憶體峰值 | 32.16 GB |

逐層 errD：第 1–9 層約 6e-12；第 10 層 1.6e-9；第 19 層 2.8e-9；第 28 層 3.3e-9；之後到第 35 層維持約 3.1–3.6e-9。只在 D 被 bootstrapping 的三層（10、19、28）上升。

與 v1（步驟 5，prec 18）比較：最終誤差 7.09e-8 → 3.17e-9（小 22 倍），時間 7462 s → 7398 s，bootstrapping 次數 274 → 273。

### 步驟 6：K_out 的影響，`--clean`，ring 2¹³ — 通過（非 128-bit 安全）

`python3 simd_topk.py run --queries 0 1 2 --kout 16 32 --clean`，log：`out_step6_clean.log`，csv：`out/results_v2.csv`。總牆鐘 1 小時 12 分。

| K_out | 層數 | 正確 | 最終距離誤差 | 最終 label 誤差 | bootstrapping／筆 | 記憶體峰值 |
|---|---|---|---|---|---|---|
| 8（查詢 0，前一節） | 35 | 1/1 | 1.73e-11 | 1.33e-11 | 273 | 2.08 GB |
| 16 | 41 | 3/3 | 1.60–1.66e-11 | 1.49–1.70e-11 | 321 | 2.09 GB |
| 32 | 46 | 3/3 | 1.76–1.90e-11 | 1.89–2.00e-11 | 361 | 3.36 GB |

- 逐層 errD 最大 2.1e-11，層數增加後誤差沒有明顯變大。
- 每層 bootstrapping 約 7.8 次，與 K_out 無關；總次數隨層數線性增加。
- **時間不可靠**：K16 查詢 0、1 為 436／430 s（每層約 10.5 s，正常）；K16 查詢 2 從第 19 層起、以及 K32 全部三筆，每層變成 12–58 s（同樣的 bootstrapping 次數），研判是跑的期間機器有其他負載。這 4 筆的秒數（847、998、845、752 s）不要當成 K_out 的效能數據。

### 步驟 7：one-hot label（10 個 label 密文），ring 2¹³（非 128-bit 安全）

log：`out_probe_onehot_clean.log`、`out_probe_onehot.log`、`out_onehot_l12_clean.log`、`out_onehot_l12.log`。

單層 probe（`probe --onehot`）：probe 一開始會把 11 個密文全部 bootstrapping，是最差情況。

| 版本 | 單層 | bootstrapping | errD／errY |
|---|---|---|---|
| `--clean` | 25.4 s | 18 次 | 8.6e-12／1.0e-11 |
| v1 | 22.1 s | 17 次 | 1.0e-11／1.1e-11 |

實際跑前 12 層（`run --onehot --queries 0 --kout 8 --layers 12`）：

| 版本 | 12 層合計 | 平均每層 | bootstrapping | 第 12 層 errD／errY |
|---|---|---|---|---|
| `--clean` | 142.5 s | 11.9 s | 102 次（8.5／層） | 8.9e-12／9.4e-12 |
| v1 | 226.3 s | 18.9 s | 162 次；第 5 層起每層 17 次、約 23.5 s | 2.3e-11／2.6e-11 |

- `--clean` 下，11 個距離／label 密文只在第 10 層一起 bootstrapping（該層 23.8 s、18 次），其餘層 8–12.6 s。
- v1 從第 5 層起 11 個密文每層都 bootstrapping，與雲端「one-hot 每層 17 次」一致。
- `--clean` + one-hot 每層約 11.9 s，只比不帶 one-hot（約 10.5 s）多約 15%。

**決定（2026-12-17）：label 直接用 one-hot**，不先帶類別編號再轉。

完整一筆（`run --onehot --clean --queries 0 --kout 8`，log：`out_onehot_clean_q0.log`）：

| 項目 | 值 |
|---|---|
| 結果 | correct = True（correct 只檢查距離；label 以誤差判斷） |
| 最終誤差 | 距離 1.39e-11，10 個 label 密文最大 1.70e-11（label 值為 0／1） |
| 時間 | 438.8 s，300 次 bootstrapping（410.1 s，93%） |
| 記憶體峰值 | 2.18 GB |

11 個密文在第 10、19、28 層一起 bootstrapping（各約 24 s），逐層 errD／errY 最大 1.7e-11／1.8e-11。

### one-hot，128-bit，prec 17，`--clean`，查詢 0 完整 35 層 — **通過（correct = True）**

`python3 simd_topk.py run --secure --prec 17 --clean --onehot --queries 0 --kout 8`，log：`out_secure_onehot_clean_q0.log`，csv：`out/results_v2.csv`。

| 項目 | 值 |
|---|---|
| 參數 | ring 2¹⁷，depth 36，scale 59，HEStd_128_classic，`EvalBootstrap(ct, 2, 17)`，10 個 one-hot label 密文 |
| 結果 | correct = True（correct 只檢查距離；label 以誤差判斷） |
| 最終誤差 | 距離 3.25e-9（最小間距 2.68e-8 的 0.12 倍），label 最大 1.64e-9（label 值為 0／1） |
| 時間 | 8161.6 s（牆鐘 2 小時 16 分），300 次 bootstrapping（7757.9 s，95%） |
| 每層 | 一般層 189–220 s；11 個密文一起 bootstrapping 的第 10、19、28 層為 474–485 s |
| 記憶體峰值 | 32.16 GB（與不帶 one-hot 相同），major page faults 1527 |

逐層 errD：第 1–9 層約 6e-13；第 10 層 1.4e-9；第 19 層 2.4e-9；第 28 層 3.0e-9；最終 3.3e-9。與不帶 one-hot 的 128-bit 結果（3.17e-9）幾乎相同。

與不帶 one-hot（128-bit，`--clean`）比較：時間 7398 s → 8162 s（+10%），bootstrapping 273 → 300 次，記憶體不變。

### one-hot，128-bit，prec 17，`--clean`，查詢 1–4 — correct 4/4，但查詢 2 有一次比較錯誤

`python3 simd_topk.py run --secure --prec 17 --clean --onehot --queries 1 2 3 4 --kout 8`，log：`out_secure_onehot_clean_q1-4.log`，csv：`out/results_v2.csv`。牆鐘 9:00:23，記憶體峰值 32.16 GB，major page faults 1623。

| 查詢 | correct | 距離誤差 | label 誤差 | 秒數 | bootstrapping |
|---|---|---|---|---|---|
| 1 | True | 2.98e-9 | 1.61e-9 | 8166.7 | 300 |
| 2 | True | **2.84e-8** | **1.00** | 8048.1 | 300 |
| 3 | True | 3.13e-9 | 1.67e-9 | 8086.6 | 300 |
| 4 | True | 2.88e-9 | 1.69e-9 | 8059.6 | 300 |

加上查詢 0，128-bit one-hot 共 5 筆，correct 5/5。

**查詢 2：**
- 第 1–13 層的誤差與其他查詢相同（最大 1.5e-9）。
- 第 14 層（merge，h = 1）errD 跳到 2.7e-8，errY 跳到 1.0，之後維持不變。
- 距離誤差約等於一個最小間距（2.68e-8），label 誤差剛好是 1。這表示有一組 key 只差約 1 的格子整組換錯方向：距離和 label 一起換，不是部分交換。

**為什麼 correct 仍為 True：**
- 換錯的兩格沒有影響最後前 8 名的集合。
- correct 只檢查集合，不檢查順序，也不檢查 label 是否對齊明文參考。

**明文追查（`check` 參考）：**
- 5 筆查詢在第 1–4、6、7、10、14、18、22、26、30 層，都有 key 只差 1 的比較。
- key 差 1 代表：
  - 兩筆距離相同，只靠索引分出先後；或
  - 兩筆距離差 1，且索引剛好在兩端。
- 換錯的那一組（2026-12-19 補查，更正先前「無法確定」的說法）：第 14 層牽涉真實資料、key 又只差 1 的只有一組，是第 1220／1221 格，索引 1230 和 1229，距離同為 1658，label 是 4 和 9，與 errY = 1.0 吻合。其他 key 差 1 的都是 dummy 對 dummy，label 全為 0，換錯不會讓 errY 變成 1。這是由明文推得，不是解密當時的中間密文。
- 所以這次是**同距離的兩筆**先後排錯。
- 5 筆查詢合計，真實資料之間 key 差 1 的比較只有 2 次（都在查詢 2：第 2、14 層），錯了 1 次；dummy 之間 key 差 1 的比較約 9000 次，沒有觀察到換錯。這個落差不像均勻隨機的罕見事件。

**原因（2026-12-19 查明）：** 沒用到的格子全部填 0.5，讓 sign 內的 bootstrapping 產生一個所有格子共同的負向偏移，大於這組的間距。詳見下方「換錯的原因：填充值造成的共同偏移」。

**對論文的意義：**
- 128-bit 下，以集合是否正確來看，5/5 正確。
- 若錯誤發生在 elim 層，且正好落在前 K_out 名的邊界，就可能漏掉一個鄰居（R1-2）。
- 若換錯的是同距離的兩筆，距離集合不變，但 label 可能不同。

### 明文雜訊模擬：比較器在最小間距下的失敗率（`sim_noise.py`，2026-12-18）

用明文模擬 f₃ 疊 28 次，在 bootstrapping 的位置加高斯雜訊，不使用 OpenFHE。log：`out_sim_single.log`、`out_sim_replay.log`。

**雜訊模型（假設，不是實測分布）：**
- 每次 bootstrapping，每格加上獨立的 N(0, σ)。
- sign 內的 bootstrapping 有兩種放法：
  - real：每 4 次 f₃ 一次，起點隨機。
  - worst：每次 f₃ 前都做。
- 比較器的輸入另外加 N(0, σ)，代表 D 已經累積的誤差。
- σ 的估計：boot_prec 實測 2¹⁷、prec 17 的最大誤差是 1.4e-9（2×2048 格），推得 σ ≈ 4e-10。1.4e-9 是把最大誤差直接當 σ 的悲觀值。

**單次比較，每格 10⁶ 次，表內是方向錯誤的次數：**

| σ | σ／最小間距 | real，gap 1 | worst，gap 1 | worst，gap 2 |
|---|---|---|---|---|
| 4e-10 | 0.015 | 0 | 0 | 0 |
| 1.4e-9 | 0.052 | 0 | 0 | 0 |
| 3e-9 | 0.11 | 0 | 0 | 0 |
| 6e-9 | 0.22 | 196 | 1504 | 0 |
| 1e-8 | 0.37 | 11112 | 37286 | 169 |
| 2e-8 | 0.75 | 117758 | 186523 | 36965 |

（gap 單位是 key 差 1 = 2.68e-8。）

**完整 35 層重播（查詢 0–4，每筆 20 個亂數種子，共 100 次，約 112 萬次比較）：**
- σ = 4e-10 與 1.4e-9 下，real 和 worst 都是 0 次換錯，最後前 8 名集合 100/100 正確。
- σ = 6e-9（real）下：
  - 換錯 78 次，發生在第 10、14、18、22、26、30 層，也就是 D 被 bootstrapping 之後出現 key 差 1 比較的那幾層。查詢 2 實際出錯的第 14 層也在其中。
  - 最後集合錯 79/100。這個數字也受 D 本身雜訊影響：σ = 6e-9 已是 0.22 個間距，四捨五入回整數 key 時就可能錯，所以不能單純解讀成比較器漏掉鄰居。

**結論：**
- 照實測大小的高斯雜訊，模擬中比較器不會出錯（0／10⁶）。
- 要出現錯誤，σ 至少要約 6e-9，是實測最大誤差的 4 倍、估計 σ 的 15 倍。
- 所以查詢 2 第 14 層的錯誤，不是一般大小的 bootstrapping 雜訊造成的。
- 當時推測是 bootstrapping 偶發的大誤差（長尾）。**這個推測已被 2026-12-19 的量測推翻**：原因是填充值造成的共同偏移，這個模擬沒有納入。

### bootstrapping 誤差長尾量測，128-bit（`boot_tail.py`，2026-12-18）

`python3 boot_tail.py --secure --prec 17 --reps 200`，log：`out_boottail_secure.log`，逐格誤差：`out/boot_tail_131072_p17.npy`。

**做法：**
- 輸入是查詢 2 第 14 層實際送進 sign 的值。
- 每次都重新加密（level depth−2），再做 `EvalBootstrap(ct, 2, 17)`。
- ring 2¹⁷，牆鐘 1:36:04，記憶體峰值 29.5 GB。

| 項目 | 值 |
|---|---|
| 樣本 | 200 次 × 2048 格 = 409,600 |
| 誤差（絕對值） | 平均 1.03e-9，標準差 2.87e-10 |
| 分位數 | p99.9 1.97e-9，p99.99 2.17e-9 |
| 最大 | 2.38e-9（最小間距的 0.089 倍） |
| 超過 3e-9／6e-9／1e-8／1.34e-8 | 0／0／0／0 |
| 輸入接近 0 的格子（\|x\| < 1e-6，18,600 個樣本） | 最大 2.25e-9 |

**解讀：**
- 這 409,600 個樣本裡沒有長尾，最大誤差離會讓比較出錯的約 6e-9 還有 2.5 倍。
- **但這組樣本量不足以排除少見的大誤差：**
  - 5 筆 128-bit 查詢共約 300 × 2048 × 5 ≈ 307 萬格次 bootstrapping，其中出錯 1 次。
  - 本次只量了其中約 13%（409,600）。
  - 若大誤差的發生率約是 1／307 萬，這次量到 0 次的機率約 exp(−0.13) ≈ 0.88。
  - 用 rule of three，本次只能說每格次的發生率上限約 7.3e-6（95%）。
- 所以單看這次量測，「長尾」沒有被證實，也沒有被排除。→ 2026-12-19 已查明原因是共同偏移，不需要用長尾解釋。
- 更正（2026-12-19）：先前寫「重跑查詢 2 不會重現，追查沒有意義」，這個判斷沒有根據。加密雖有隨機性，但若原因跟資料或狀態有關，重跑就可能重現。
- 更正（2026-12-19）：上面的 0.88 和 7.3e-6 都假設每格互相獨立、發生率相同，這個假設沒有驗證過，只能當粗略參考。
- 這次量測的限制：
  - 只量了 sign 的**初始輸入**。實際的 bootstrapping 發生在 f₃ 疊了幾次之後，那時同一個密文裡同時有接近 0 和接近 ±1 的值，這種輸入還沒量過。
  - 誤差絕對值的平均／標準差是 3.6，以 0 為中心的高斯分布應為 1.32，所以 `sim_noise.py` 的高斯假設與實測不符。模擬的 σ = 1.4e-9 仍大於實測的均方根 1.07e-9。

### 密文下算距離 + filter，ring 2¹³ — 通過（**非 128-bit 安全**，`enc_dist.py`，2026-12-19）

**做法：** 64 個特徵欄位和 64 個查詢特徵各一個密文，加密前先乘上縮放係數。同態計算平方和，用公開遮罩清掉 dummy 格，再加上公開的索引和 dummy 上界。距離密文不解密，直接進 filter。

**距離**（`enc_dist.py plain`、`enc_dist.py dist --queries 0 1 2`，log：`out_encdist_dist13.log`）：
- 明文檢查：500/500 筆查詢的整數 key 與原本完全一致。
- 密文距離誤差最大 1.4e-13（最小間距的 5.3e-6 倍），用掉 2 層，剩 34 層。

**完整流程**（`enc_dist.py run --queries 0 1 2 --kout 8 --clean --onehot --prec 18`，log：`out_encdist_run13.log`，csv：`out/results_encdist.csv`）：

| 查詢 | correct | label 對應正確 | 換錯的層 | 距離誤差 | label 誤差 | 距離計算 | filter | bootstrapping |
|---|---|---|---|---|---|---|---|---|
| 0 | True | True | 無 | 1.36e-11 | 1.80e-11 | 0.6 s | 442.6 s | 300 |
| 1 | True | True | 無 | 1.54e-11 | 1.97e-11 | 0.5 s | 433.2 s | 300 |
| 2 | True | True | 無 | 1.41e-11 | 1.76e-11 | 0.5 s | 418.0 s | 300 |

- 牆鐘 21:45，記憶體峰值 2.19 GB。加密時間（每筆 1.2–2.4 s）不含在距離計算內。
- 與明文算好距離再加密的版本（查詢 0：438.8 s、1.39e-11、300 次）相比，幾乎沒有額外成本。
- 「label 對應正確」是新增的檢查：輸出第 i 格的 label 必須等於該格 key 所指那筆資料的類別。
- 查詢 2 在 128-bit 換錯的第 14 層，這裡沒有出錯（errD 7.5e-12）。
- 程式一次只加密一個特徵，128 個輸入密文不會同時放在記憶體裡；若要同時存放，記憶體需求會更高。

### 密文下算距離 + filter，128-bit，查詢 2 — correct = True，但第 14 層同一組又換錯（2026-12-19）

`enc_dist.py run --secure --prec 17 --queries 2 --kout 8 --clean --onehot --trace 14 1220`，log：`out_encdist_secure_q2.log`，csv：`out/results_encdist.csv`。

| 項目 | 值 |
|---|---|
| 前 8 名集合／label 對應 | 正確／正確 |
| 密文距離 | 誤差 6.2e-13，同態計算 11.3 s，加密 24.1 s，剩 34 層 |
| 最終誤差 | 距離 2.92e-8，label 1.00（都來自換錯的那一組） |
| 換錯 | 第 14 層，第 1220／1221 格，索引 1229／1230，與前一次 128-bit 執行相同 |
| bootstrapping／記憶體峰值 | 300 次／32.17 GB |

**filter 時間 18567.9 s 不能當效能數據：** 執行到第 26 層時手動暫停了近 3 小時（該層記為 10169 s），第 14 層含追蹤用的解密，第 24、25 層也異常變慢（312、319 s，原因未查）。

**第 1220 格在 sign 裡的過程（解密只用於記錄）：** 輸入 +2.68e-8 → 第 1 次 f₃ 後 +5.85e-8 → 第 1 次 bootstrapping 後 **−7.00e-8（變號，誤差 1.3e-7）** → 放大到 −1。

### 換錯的原因：填充值造成的共同偏移（`boot_fill.py`，2026-12-19）

`boot_fill.py --secure --prec 17`，log：`out_bootfill_secure.log`（ring 2¹³ 對照：`out_bootfill13.log`）。輸入是查詢 2 的明文 sign 輸入疊 k 次 f₃ 後重新加密，每種做 2 次 bootstrapping。sign 內的 bootstrapping 實際發生在 k = 1、5、9…。「偏移」是全部 2048 格誤差的平均。

**128-bit（ring 2¹⁷）：**

| 層（沒用到的格子） | k | 全填 0.5：偏移 | 全填 0.5：變號格數 | 隨機 ±0.5：偏移 | 隨機 ±0.5：變號格數 |
|---|---|---|---|---|---|
| 14（87.5%） | 0 | −1.1e-9 | 0／256 | 6e-12 | 0／256 |
| 14（87.5%） | 1 | **−1.33e-7** | **1／256（兩次都是）** | 5e-12 | 0／256 |
| 14（87.5%） | 5 | −5.6e-7 | 0／256 | 6e-13 | 0／256 |
| 35（99.6%） | 0 | −3.8e-9 | 0／8 | 2e-12 | 0／8 |
| 35（99.6%） | 1 | −4.4e-7 | 0／8 | 6e-12 | 0／8 |
| 35（99.6%） | 5 | −1.6e-6 | 0／8 | 5e-12 | 0／8 |

（偏移取兩次中絕對值較大者；隨機 ±0.5 只列大小。）扣掉偏移後的散布兩者相同，約 2.4e-10。隨機 ±0.5 的單格最大誤差都在 9.3e-10 以下。

**解讀：**
- 全填 0.5 時，密文各格的平均值很大（k = 1 時 0.75–0.86），bootstrapping 就產生共同的負向偏移。平均值越大，偏移越大。改成隨機 ±0.5 後平均值接近 0，偏移消失。
- 偏移是負的，所以只會弄錯**差值為正且很小**的比較。查詢 2 第 14 層那一組差值是 +1 個間距；同一層其他 key 差 1 的 dummy 配對都沒有變號。
- 第 14 層 k = 1 的偏移約 5 個最小間距，但 sign 輸入已被 f₃ 放大約 2.2 倍，所以會變號的門檻約是 2.3 個間距；第 35 層約 7.5 個（由偏移換算，未逐一實測）。距離差 1 通常相當於約 2048 個間距，所以受影響的主要是同距離的資料。
- 先前長尾量測沒看到，是因為輸入停在 k = 0。
- ring 2¹³（prec 18）有同樣的偏移，但只有 1e-11 到 1e-10，遠小於間距，所以不會換錯。

**後續：** 已加上 `--fill random`（預設仍是全填 0.5），完整流程結果見下一節。

### `--fill random`，密文下算距離 + one-hot filter，查詢 2 完整 35 層 — 通過，第 14 層不再換錯（2026-12-20）

沒用到的格子改填固定、公開的隨機 ±0.5（`simd_topk.py`、`enc_dist.py` 的 `--fill random`）。改動前的版本：`reference/simd_topk_v2_clean.py`。csv：`out/results_encdist_fill.csv`。

128-bit 指令：`enc_dist.py run --secure --prec 17 --queries 2 --kout 8 --clean --onehot --fill random --trace 14 1220`，log：`out_encdist_fill_secure_q2.log`。ring 2¹³ 的 log：`out_encdist_fill13.log`。

| 項目 | ring 2¹³，prec 18（**非 128-bit 安全**） | ring 2¹⁷，prec 17（128-bit） |
|---|---|---|
| correct／labels_ok | True／True | True／True |
| 換錯的層 | 無 | 無 |
| 距離計算誤差 | 1.35e-13 | 5.3e-13 |
| 最終誤差 距離／label | 1.79e-11／1.86e-11 | 3.84e-9／1.73e-9 |
| bootstrapping 次數 | 300 | 300 |
| 加密／距離計算 | 1.2 s／0.5 s | 25.4 s／11.8 s |
| filter 時間 | 389.0 s | 不可用（見下） |
| 記憶體峰值 | 2.18 GB | 32.16 GB |

第 14 層 slot 1220（索引 1229／1230，128-bit），sign 內第一次 bootstrapping：

| 填法 | 之前 | 之後 | 正負號 |
|---|---|---|---|
| 全填 0.5（2026-12-19） | +5.85e-8 | −7.00e-8 | 翻掉，換錯 |
| 隨機 ±0.5（2026-12-20） | +5.82e-8 | +5.82e-8（誤差 7.5e-11） | 不變，正確 |

- **128-bit 的 filter 時間（43542.9 s）不是效能數據**：第 18 層中間手動暫停過（該層記錄 35765.3 s）。其餘 34 層實測合計 7777.6 s。
- 限制：`--fill random` 在 128-bit 和 ring 2¹³ 都只跑過查詢 2 這一筆。其他查詢未用此設定實測。
- `--clean`、prec 17、隨機 ±0.5 都跟 CLAUDE.md 的規定不同，尚未定案。

### `--fill random`，128-bit，查詢 0、1、3、4 — correct 4/4，沒有任何一層換錯（2026-12-20～21）

指令：`enc_dist.py run --secure --prec 17 --queries 0 1 3 4 --kout 8 --clean --onehot --fill random`，log：`out_encdist_fill_secure_q0134.log`，csv：`out/results_encdist_fill.csv`。加上前一節的查詢 2，**5 筆查詢在同一組設定下都正確，label 都對，沒有任何一層換錯**。

| 查詢 | correct／labels_ok | 換錯的層 | 距離計算誤差 | 最終誤差 距離／label | filter 時間 | 備註 |
|---|---|---|---|---|---|---|
| 0 | True／True | 無 | 4.3e-13 | 2.65e-9／1.71e-9 | 9863.8 s | 第 9 層起變慢約三成，原因不明 |
| 1 | True／True | 無 | 4.4e-13 | 2.84e-9／1.58e-9 | 不可用 | 第 4 層中間暫停過（該層記錄 11086.8 s） |
| 2 | True／True | 無 | 5.3e-13 | 3.84e-9／1.73e-9 | 不可用 | 見前一節，第 18 層中間暫停過 |
| 3 | True／True | 無 | 4.7e-13 | 3.01e-9／2.03e-9 | 不可用 | 第 31 層中間暫停過（該層記錄 28804.4 s）；其餘 34 層合計 7747.9 s |
| 4 | True／True | 無 | 4.6e-13 | 3.17e-9／1.76e-9 | **7861.6 s** | 一次跑完，速度正常 |

- 每筆都是 300 次 bootstrapping，記憶體峰值 32.16 GB。加密 24.1–27.2 s，密文下算距離 10.0–14.3 s。
- **這 5 筆中可當效能數據的只有查詢 4**（查詢 5–9 的時間見下一節）：filter 7861.6 s（2 小時 11 分），一般的層 183–217 s，第 10、19、28 層 458–466 s。全填 0.5 的舊版每筆 8049–8167 s，速度相近。
- 查詢 0 的變慢從第 9 層開始；當時沒有量測其他程式的負載，只在之後暫停時抽樣 5 秒，Discord 約佔 0.7 個執行緒，不足以確定原因。
- 最終距離誤差 2.65–3.84e-9，約為最小間距 2.68e-8 的 1/7–1/10。
- 限制：這一節只有 5 筆查詢、K_out = 8（查詢 5–9 見下一節）。`--clean`、prec 17、隨機 ±0.5 都跟 CLAUDE.md 的規定不同，尚未定案。

### 最終設定，128-bit，查詢 5–9 — 5/5 通過，查詢 0–9 合計 10/10（2026-12-23）

指令：`enc_dist.py run --secure --prec 17 --queries 5 6 7 8 9 --kout 8 --clean --onehot --fill random`，log：`out_encdist_fill_secure_q5-9.log`，csv：`out/results_encdist_fill.csv`。同一個程序連續跑完，中間沒有暫停。

| 查詢 | correct／labels_ok | 換錯的層 | 距離計算誤差 | 最終誤差 距離／label | filter 時間 |
|---|---|---|---|---|---|
| 5 | True／True | 無 | 5.5e-13 | 3.96e-9／1.57e-9 | 8033.7 s |
| 6 | True／True | 無 | 4.8e-13 | 3.23e-9／1.87e-9 | 7991.6 s |
| 7 | True／True | 無 | 4.0e-13 | 2.78e-9／1.64e-9 | 7961.9 s |
| 8 | True／True | 無 | 4.5e-13 | 3.43e-9／1.62e-9 | 7951.2 s |
| 9 | True／True | 無 | 4.7e-13 | 3.55e-9／1.53e-9 | 8162.8 s |

- **查詢 0–9 合計：10/10 正確，label 都對，沒有任何一層換錯。** 最終距離誤差 2.65–3.96e-9，最大值約為最小間距 2.68e-8 的 1/7；label 誤差 1.53–2.03e-9。
- **可當效能數據的有 6 筆（查詢 4–9）：** 7861.6–8162.8 s，平均 7993.8 s（約 2 小時 13 分）。查詢 5–9 平均 8020.2 s。
- 每筆 300 次 bootstrapping，記憶體峰值 32.15 GB。加密 23.8–24.2 s，密文下算距離 9.4–12.0 s。
- 第 10、19、28 層 464–484 s；其他層 167–238 s，只有查詢 9 第 24 層是 309.4 s，原因沒有查。查詢 9 因此略慢，數據沒有剔除。
- 限制：10 筆仍不足以估正確率。`--clean`、prec 17、隨機 ±0.5 尚未定案。

### 最終設定，ring 2¹³，查詢 0–9 — 10/10 通過（**非 128-bit 安全**，2026-12-21）

`enc_dist.py run --queries 0 1 2 3 4 5 6 7 8 9 --kout 8 --clean --onehot --fill random`（prec 18），log：`out_encdist_fill13_q0-9.log`，csv：`out/results_encdist_fill.csv`。跟步驟 3 同樣的 10 筆，改用最終設定（密文距離、one-hot、`--clean`、隨機 ±0.5）。

| 項目 | 值 |
|---|---|
| correct／labels_ok | 10/10／10/10 |
| 換錯的層 | 全部沒有 |
| 距離計算誤差 | 1.13–1.67e-13 |
| 最終誤差 距離／label | 1.41–1.84e-11／1.56–2.08e-11 |
| filter 時間 | 平均 372.3 s（365.5–396.2），每筆 300 次 bootstrapping |
| 記憶體峰值／牆鐘 | 2.19 GB／1:02:33 |

### 多雲原型（`multicloud.py`，2026-12-21）

CLAUDE.md 提到的 `multicloud.py` 原本不存在（只有 C++ 主程式和明文的 `exp/sim_multicloud.py`），新寫在本資料夾，不動 repo 原有程式。

**流程：** 資料庫 1297 筆用公開亂數（seed 0）分給 M 個雲端。每個雲端有自己的金鑰，在密文下算距離、跑 SIMD top-8，用公開遮罩只留前 8 格，再用 PRE（INDCPA）把距離和 10 個 one-hot label 轉給 Coordinator。Coordinator 合併候選、完整 bitonic 排序、加總前 k 名的 one-hot、one-hot ArgMax（平手取小類別，f₃ 疊 6 次），再用 PRE 轉給 Querist。key 用全域編號（距離 × 2048 + 全域索引），最小間距與 f₃ 疊 28 次都不變。

**PRE 模式：** OpenFHE 的 CKKS 只接受 INDCPA，HRA 模式只有 BGV 支援（`ckksrns-parametergeneration.cpp`）。使用者決定維持 INDCPA，列為限制。

**明文檢查**（`multicloud.py plain`，500 筆查詢，k = 5，log：`out_multicloud_plain.log`）：

| 雲端數 | 每雲 N／層數 | Coordinator n／層數 | 比較器 | 全域前 5 名 | 投票 = 明文 kNN | 準確率 |
|---|---|---|---|---|---|---|
| 2 | 1024／31 | 16／10 | 精確 | 500/500 | 500/500 | 98.60% |
| 2 | 1024／31 | 16／10 | f₃²⁸／f₃⁶ | 500/500 | 500/500 | 98.60% |
| 5 | 512／27 | 64／21 | 精確 | 500/500 | 500/500 | 98.60% |
| 5 | 512／27 | 64／21 | f₃²⁸／f₃⁶ | 500/500 | 500/500 | 98.60% |

明文 kNN（k = 5）準確率 98.60%。

**加密，2 個雲端，ring 2¹³，查詢 0（非 128-bit 安全）**（`multicloud.py run --clouds 2 --k 5 --queries 0 --clean --fill random --check`，log：`out_multicloud13_q0.log`，csv：`out/results_multicloud.csv`）：

| 項目 | 值 |
|---|---|
| 每個雲端前 8 名（PRE 後用 Coordinator 金鑰解密檢查） | 2/2 正確，沒有換錯 |
| 全域前 5 名／投票／Querist 的 one-hot | 正確／[5, 0, …, 0] 與明文相同／預測 0，等於明文 kNN 與真實類別，誤差 6.9e-15 |
| 雲端 0／1 | 649／648 筆，filter 385.7／367.7 s（31 層，各 269 次 bootstrapping），PRE 0.02 s |
| Coordinator | 排序 108.5 s（10 層），投票 + ArgMax 13.2 s，98 次 bootstrapping，PRE 小於 0.01 s |
| 記憶體峰值／牆鐘 | 5.95 GB（4 組金鑰）／14:42 |

**查詢 1–9（同設定，log：`out_multicloud13_q1-9.log`）：** 9/9 全部正確。合計查詢 0–9：

| 項目 | 值 |
|---|---|
| 每個雲端前 8 名 | 20/20 正確，first_wrong_layer 全為 0 |
| 全域前 5 名／投票 = 明文 kNN／預測 = 真實類別 | 10/10／10/10／10/10 |
| one-hot 誤差 | 1.3e-15 – 1.2e-14 |
| 雲端 filter（每雲） | 321.5 – 385.7 s，平均 331.4 s（查詢 0 較慢，約 370–386 s）；各 269 次 bootstrapping |
| Coordinator 合計 | 117.7 – 123.0 s，平均 119.9 s；98 次 bootstrapping |
| 記憶體峰值／牆鐘（查詢 1–9） | 5.99 GB／1:56:28 |

- 查詢 0–9 的 5 票都是同一類，**沒有測到接近平手的投票**；差 1 票的情況另外測，見下一節。
- Coordinator 也用 1024 格，排序每層約 10.8 s。只放 16 筆時其實可以用更少格子，這版沒有最佳化。
- 雲端是依序跑的。實際部署時各雲可以平行執行，所以時間要分開列。
- **128-bit 多雲在本機跑不了**（推估）：每一方的 bootstrapping 金鑰約 30 GB，2 雲 + Coordinator 約需 90 GB 以上，本機 WSL 只有 31 GB。要跑得改成各方分開執行、密文存到硬碟。

### 多雲原型，只差 1 票的查詢 — 11/11 通過（**非 128-bit 安全**，2026-12-22）

**這組是刻意挑選的，不和查詢 0–9 混算，準確率也不能代表整體。** 用明文算 500 筆查詢的票數（`pick_close_votes.py`，k = 5），第一名和第二名的差距：0 票 0 筆、1 票 11 筆、2 票 1 筆、3 票 14 筆、5 票 474 筆。差 1 票的 11 筆全部都跑，設定與上節相同（2 雲，K_out = 8，`--clean --fill random`）。Log：`out_multicloud13_close.log`。

| 查詢 | 票數（類別:票） | 加密預測 | 明文 kNN | 真實類別 |
|---|---|---|---|---|
| 41 | 5:3，3:2 | 5 | 5 | 3 |
| 80 | 8:3，1:2 | 8 | 8 | 8 |
| 124 | 1:3，8:2 | 1 | 1 | 8 |
| 162 | 9:3，7:2 | 9 | 9 | 7 |
| 186 | 4:2，7:1，8:1，9:1 | 4 | 4 | 9 |
| 240 | 8:3，9:2 | 8 | 8 | 9 |
| 243 | 3:3，9:2 | 3 | 3 | 3 |
| 249 | 8:3，1:2 | 8 | 8 | 8 |
| 338 | 9:3，8:2 | 9 | 9 | 9 |
| 389 | 3:3，7:2 | 3 | 3 | 3 |
| 478 | 4:3，1:2 | 4 | 4 | 4 |

| 項目 | 值 |
|---|---|
| 每個雲端前 8 名 | 22/22 正確，first_wrong_layer 全為 0 |
| 全域前 5 名／投票 = 明文 kNN | 11/11／11/11 |
| one-hot 誤差 | 1.4e-15 – 9.6e-15 |
| 雲端 filter（每雲） | 351.8 – 383.1 s，平均 360.5 s；各 269 次 bootstrapping |
| Coordinator 合計 | 129.3 – 156.4 s，平均 133.7 s；98 次 bootstrapping |
| 記憶體峰值／牆鐘 | 5.99 GB／2:37:28 |

- 41、124、162、186、240 這 5 筆與真實類別不同，是明文 kNN 本身就答錯，加密版得到相同答案。
- 時間比查詢 0–9 慢約 9–12%，bootstrapping 次數相同，原因未查。
- **第一名完全平手仍未在密文下測過**：k = 5 的 500 筆查詢沒有這種情況。

### 多雲，各方分開執行（`multicloud_split.py`），ring 2¹³ — 通過（**非 128-bit 安全**，2026-12-22）

跟 `multicloud.py` 同樣的電路，但每一方是獨立的程序，密文全部經由檔案傳送，同時只有一方的 bootstrapping 金鑰在記憶體裡。簡化：evaluation／rotation／bootstrapping 金鑰由各方程序自己從私鑰產生，沒有經由檔案傳送。私鑰其他用途只有對答案，解密值不餵回計算。

| 查詢 0，2 個雲端，k = 5 | 修正前 | 修正後 |
|---|---|---|
| 最終預測＝明文 kNN | 正確 | 正確 |
| 各雲 filter（31 層，269 次 bootstrapping） | 345.7／347.2 s | 350.6／354.4 s |
| Coordinator 排序（10 層，88 次） | 479.0 s | **113.6 s** |
| 投票 + ArgMax（10 次） | 55.6 s | **14.0 s** |
| 記憶體峰值（單一程序） | 2.17 GB | 2.16 GB |

- log：`out_split13_q0.log`、`out_split13_q0_native.log`，csv：`out/results_multicloud_split.csv`。
- **修正的問題：** 從檔案讀回的密文，後續每個運算都慢約 4 倍（同一次 bootstrapping：記憶體內 1.3–1.4 s，從檔案讀回 5.4–5.5 s），誤差不變。讀回後先加一個新加密的 0 就恢復（1.2–1.7 s）。只影響時間。
- 修正後的那次，cloud0 在第 7 層後被強制停止，再從第 5 層的存檔接續，結果正確。

### 平手投票與不同的 k，ring 2¹³ — 91/91 通過（**非 128-bit 安全**，2026-12-22）

`multicloud_split.py run --clouds 2 --k 2 3 4 5 6 7 8 --clean --fill random`，K_out = 8。log：`out_split13_ties1.log`～`ties3.log`；選查詢的清單：`out_pick_ties.log`。

- **查詢是刻意挑的，不能當成準確率：** 500 筆裡，k = 2–8 至少有一個 k 會出現第一名平手的全部 13 筆（41、91、93、124、162、186、240、243、249、303、338、389、478）。k = 5 時沒有任何平手。
- 13 筆 × 7 個 k = 91 次投票，全部等於明文 kNN；其中 **24 次是第一名平手**，全部取較小的類別，和規則一致。包含一次三類平手（查詢 186，k = 8，票數 0100200122）。
- 每筆查詢的 filter 和排序只做一次，7 個 k 共用，所以獨立的 filter 是 26 次、排序是 13 次，都正確。
- 最大誤差：距離 8.5e-12，label 9.9e-12，Coordinator 距離 6.0e-12，one-hot 結果 8.5e-13。
- 三個程序同時跑，而且是修正速度問題之前的版本，**時間不引用**。

### 多雲完整流程，**128-bit**，2 個雲端，查詢 0 — 通過（2026-12-23）

`multicloud_split.py run --secure --prec 17 --clouds 2 --k 5 --kout 8 --queries 0 --clean --fill random`，log：`out_split_secure_q0.log`，csv：`out/results_multicloud_split.csv`。HEStd_128_classic，OpenFHE 選 ring 2¹⁷。從密文下算距離到 Querist 解密都是 128-bit 參數，中途沒有中斷。

| 階段 | 時間 | bootstrapping | 結果 |
|---|---|---|---|
| Querist 加密並寫出 128 個密文 | 32.3 s | 0 | — |
| cloud0 filter（649 筆，31 層） | 7140.4 s | 269 | 前 8 名正確，沒有任何一層換錯 |
| cloud1 filter（648 筆，31 層） | 6926.1 s | 269 | 前 8 名正確，沒有任何一層換錯 |
| 遮罩 + PRE，每個雲端 | 0.49 s | 0 | — |
| Coordinator 排序（10 層） | 2241.4 s | 88 | 16 筆候選順序全對 |
| 投票 + ArgMax | 261.7 s | 10 | 票數 5000000000，預測 0 |
| 全部牆鐘（各方依序執行） | 約 4 小時 39 分 | 636 | 預測＝明文 kNN＝真實類別 |

- 最大誤差：雲端距離 3.06e-9、label 1.14e-9，Coordinator 距離 2.59e-9（最小間距 2.68e-8），one-hot 結果 3.5e-14。
- 記憶體峰值：單一程序 32.19 GB（有用到 swap）。
- **傳輸量實測：** 查詢 9933.1 MB，每個雲端送出 184.6 MB，結果 12.6 MB，合計 10.3 GB，和通訊量一節先前的計算值一致。
- 一般的層 180–216 s，要刷新距離的層 446–471 s，和單雲 128-bit 相同。
- 限制：只有 1 筆查詢，而且票數是 5:0，不能當成正確率。各方在同一台機器上依序執行，傳輸是檔案讀寫，沒有網路延遲。PRE 是 INDCPA 模式。各方的 evaluation 金鑰由自己的程序從私鑰產生。

### 更大的資料集：Letter 加密測試，ring 2¹³ — 通過（**非 128-bit 安全**，2026-12-22）

由另一個 session 執行，程式是 `multicloud_data.py`；這裡的數字已對過原始 log 和 csv。詳細說明在 `docs/new_datasets.md`。Letter 有 16,000 筆訓練資料、16 個特徵、26 類，分成 5 個雲端，每雲 3200 筆（N = 4096），K_out = 8，k = 5。

| 測試 | 結果 | filter 時間 | bootstrapping | 誤差／最小間距 |
|---|---|---|---|---|
| 單雲 filter，查詢 0–2 | 3/3 正確，沒有換錯 | 1714–1726 s（三筆同時跑，每筆 5 執行緒） | 406 | 距離 2.5e-11／1.53e-8 |
| 5 雲 + Coordinator，查詢 0 | 正確，預測 20＝明文 kNN | 每雲 828–845 s，Coordinator 502.9 s | 每雲 406，Coordinator 241 | one-hot 3.0e-15 |

- 完整流程牆鐘 1:18:10，記憶體 9.28 GB。只有 1 筆，不能當成正確率。
- 明文模擬（同樣疊 28 次 f₃）：Letter 4000/4000、ISOLET 1559/1559 筆的預測和精確 kNN 相同。

**單雲 filter，128-bit，查詢 0 — 通過（2026-12-23，同一個 session 執行，已對過 log `out_letter_secure_c0_q0.log`）：** 雲端 0，N = 4096，39 層，K_out = 8，prec 17，ring 2¹⁷。前 8 名和 label 正確，沒有任何一層換錯；距離誤差 2.69e-9（最小間距 1.53e-8，約 1/6）；filter 11296.1 s，406 次 bootstrapping，記憶體 32.23 GB。只有 1 筆，而且不是多雲完整流程。

### 更大的資料集：Letter 5 雲完整流程，128-bit，查詢 0 — 第一次 Coordinator 失敗，修正後重跑通過（2026-12-24）

由另一個 session 執行，程式是 `multicloud_split_data.py`；數字已對過 log `out_letter_secure_m5_q0.log`（第一次）、`out_letter_secure_m5_q0_coord2.log`（重跑）和 `out/results_multicloud_split_data.csv` 的 records = 16000 那列。5 雲，每雲 3200 筆（N = 4096），K_out = 8，k = 5，ring 2¹⁷，prec 17。

| 步驟 | 時間 | bootstrapping | 結果 |
|---|---|---|---|
| 5 個雲端的 filter（各 39 層） | 11453.0／11544.2／11784.4／11659.9／11768.2 s | 各 406 | 前 8 名全部正確，沒有任何一層換錯 |
| Coordinator 排序，第一次（21 層） | 整段 6457.5 s | 215 | **失敗：排序後距離密文無法解密** |
| Coordinator 排序，重跑（21 層） | 6556.6 s | 215 | 40 筆候選順序全對，每層都能解密 |
| 投票 + ArgMax | 855.9 s | 26 | 票數 4 比 1，預測 20＝明文 kNN＝真實類別 |

- 距離誤差：雲端最大 2.63e-9，Coordinator 1.64e-9（最小間距 1.53e-8）；one-hot 誤差 3.52e-14。記憶體峰值 32.21 GB。
- 傳輸：查詢 6208.2 MB，每雲送出 509.7 MB，結果 10.5 MB，合計 8767 MB。
- **失敗原因：** 40 筆候選放進 64 格，24 個空格都填 0.95，空格互相比較時 sign 的輸入是 0，違反規則 1。128-bit 的誤差較大，被 28 次 f₃ 放大後密文壞掉。ring 2¹¹ 對照（由另一個 session 執行，非 128-bit 安全，這部分沒有核對原始 log）：prec 9、11 時舊填法在第 1、2 層就無法解密，新填法正確；prec 13、18 兩種都正確。
- **修正：** 空格改填 0.91–0.95 之間互不相同的值。只有雲端數 × K_out 不是 2 的次方時才有空格，digits 的 2 雲結果（16/16 格）不受影響。
- 限制：只有 1 筆查詢，不能當成正確率。這筆不是一次跑完，所以沒有完整的牆鐘時間。

**空格填法對照，digits 3 雲，ring 2¹¹，prec 11，查詢 0（非 128-bit 安全，2026-12-25）：** 24 筆候選放進 32 格，兩次用同一批雲端輸出，只差空格的填法。log：`out_split11_pad_new.log`，腳本：`reference/pad_test.sh`。

| 填法 | 程式 | 結果 |
|---|---|---|
| 0.91–0.95 互不相同（新） | `multicloud_split.py` | 24 筆候選順序全對，距離誤差 7.15e-10，票數 5 比 0，預測＝明文 kNN |
| 全填 0.95（舊） | `reference/multicloud_split_bak_1224.py` | 15 層排完後距離密文無法解密 |

- `multicloud.py` 和 `multicloud_split.py` 都已改成新填法。兩支程式共用同一個 `pads` 函式。`multicloud.py` 通過明文檢查（3 雲 500/500），加密路徑也已用同樣設定實測（3 雲、24/32 格、ring 2¹¹、prec 11、查詢 0）：前 5 名全對，票數 5 比 0，預測＝明文 kNN，one-hot 誤差 9.96e-16（log：`out_multicloud11_pad3.log`）。
- prec 11 是刻意調低，用來在小 ring 模擬 128-bit 較大的誤差。執行期間機器有其他負載，時間不能當效能數據。

### 更大的資料集：Letter 2 雲完整流程，每雲 N = 8192，ring 2¹⁴，查詢 0 — 通過（**非 128-bit 安全**，2026-12-25）

由另一個 session 執行，程式是 `multicloud_split_data.py`（含投票層數檢查）；數字已對過 log `out_letter14_m2_q0.log` 和 `out/results_multicloud_split_data.csv` 的 ring = 16384 那列。16000 筆分成 2 雲（各 8000 筆），43 層，K_out = 8，k = 5，prec 18。候選 16/16 格，沒有空格。一次跑完，沒有接續點。

| 項目 | 結果 |
|---|---|
| 各雲前 8 名／換錯的層 | 全對／無 |
| Coordinator 16 筆候選順序 | 全對 |
| 預測 | 20＝明文 kNN＝真實類別，票數 4 比 1 |
| 每雲 filter（各 436 次 bootstrapping） | 1712.3／1693.9 s |
| Coordinator 排序（104 次）／投票 + ArgMax（53 次） | 408.3／205.9 s |
| 距離誤差：雲端最大／Coordinator | 1.46e-10／7.18e-11（最小間距 1.53e-8） |
| one-hot 誤差 | 2.99e-11 |
| 牆鐘（各方依序跑）／記憶體峰值 | 1:07:30／6.10 GB |

- 這是 N = 8192 第一次在加密下測試。這個設定依層數推算，用舊的投票寫法會當掉；新寫法正確（沒有用舊寫法對照）。
- 限制：只有 1 筆查詢，不能當成正確率。128-bit 的結果見下一節。

### 更大的資料集：Letter 2 雲完整流程，每雲 N = 8192，**128-bit**，查詢 0 — 通過（2026-12-25～26）

由另一個 session 執行，程式是 `multicloud_split_data.py`；數字已對過 log `out_letter_secure_m2_q0.log`、`out_letter_secure_m2_q0_mem.csv` 和 `out/results_multicloud_split_data.csv` 的 ring = 131072、cloud_N = 8192 那列。設定同上一節，改為 HEStd_128_classic、ring 2¹⁷、prec 17。一次跑完，沒有接續點（resumed = 0）。

| 項目 | 結果 |
|---|---|
| 各雲前 8 名／換錯的層 | 全對／無（43 層） |
| Coordinator 16 筆候選順序 | 全對 |
| 預測 | 20＝明文 kNN＝真實類別，票數 4 比 1 |
| 每雲 filter（各 436 次 bootstrapping） | 16676.1／16479.7 s |
| Coordinator 排序（104 次）／投票 + ArgMax（53 次） | 3758.2／1691.8 s |
| 距離誤差：雲端最後一層最大／Coordinator | 4.35e-9／1.93e-9（最小間距 1.53e-8） |
| one-hot 誤差 | 5.10e-10 |
| 查詢（2 雲合計）／每雲送出／結果 | 2483.3／283.2／33.6 MB |
| 牆鐘（各方依序跑） | 10:47:57 |
| RAM 峰值（單一程序） | 32.21 GB |
| RAM + swap 取樣最大值 | 雲端 1：43.3 GB；Coordinator：48.2 GB |

- 雲端最後一層的距離誤差約為最小間距的 1/3.5，餘裕比 Letter 5 雲（N = 4096，約 1/6）小。
- RAM + swap 每 5 分鐘取樣一次，可能漏掉更高的瞬間；雲端 0 沒有記錄。
- 執行時大量用到 swap，對時間的影響沒有量，所以不能拿這個時間和 N = 4096 比較擴展性。
- 限制：只有 1 筆查詢，不能當成正確率。

**記憶體數字的更正（2026-12-26）：** 本檔其他 128-bit 結果的「記憶體峰值約 32 GB」都是 RAM 用量（RSS），不含 swap，而且已貼近 WSL 的 31 GiB 上限。當時沒有記錄 swap 用量，所以實際總需求只知道不低於這個數字；步驟 4 寫的「少量用到 swap」只有 page fault 次數，沒有量用量。單位：本檔由程式記錄的 GB 是 KiB ÷ 10⁶，32.21 相當於 30.7 GiB，所以步驟 4 寫的「超過實體 31 GB」也不對，是貼近上限；43.3 和 48.2 相當於 41.3 和 46.0 GiB。

### Coordinator 接續合併（`--merge`），128-bit，沿用已存的雲端結果，查詢 0（2026-12-27）

程式是 `multicloud_split_data.py --merge`。各雲送來的候選已經是 bitonic 排列，所以 Coordinator 直接接著合併，不從頭排序；投票改成先做一次 bootstrapping，省下每次比較各一次。**只重跑 Coordinator 和解密**，雲端 filter 和查詢都沿用舊那次，csv 該列的 `cloud_*`、`query_mb` 是舊值。

**Letter 2 雲（N = 8192）— 通過。** 由另一個 session 執行，數字已對過 log `out_v2_letter_secure_m2_coord.log`、`out_v2_letter_secure_m2_coord_mem.csv` 和 `out/results_multicloud_split_v2.csv`。

| 項目 | 舊做法（從頭排序） | 新做法（`--merge`） |
|---|---|---|
| 層數 | 10 | 7 |
| 排序 | 3758.2 s，104 次 bootstrapping | 3119.4 s，81 次 |
| 投票 + ArgMax | 1691.8 s，53 次 | 921.9 s，26 次 |
| 合計 | 5450.0 s，157 次 | 4041.3 s，107 次 |
| 排序後距離誤差（最小間距 1.53e-8） | 1.93e-9 | 1.64e-9 |
| one-hot 誤差 | 5.10e-10 | 3.53e-14 |
| 結果密文 | 33.6 MB | 10.5 MB |
| RAM + swap 取樣最大值 | 48.2 GB（每 5 分鐘） | 48.3 GB（每分鐘） |

- 預測 20＝明文 kNN＝真實類別，票數 4 比 1，最小的 8 筆順序全對。
- 新做法只保證最小的 K_out 筆排好，不排其餘候選；k ≤ K_out 時已足夠。
- 兩次都用到大量 swap，影響沒有量，時間差只能當參考；bootstrapping 次數不受影響。
- 限制：只有 1 筆查詢。

**ISOLET 2 雲和 Letter 5 雲（每雲 N = 4096）— 都通過。** 數字已對過 log `out_v2_isolet_secure_m2_coord.log`、`out_v2_letter_secure_m5_coord.log`、各自的 `_mem.csv` 和 `out/results_multicloud_split_v2.csv`。執行腳本是 `reference/coord_merge_secure.sh`。

| 項目 | ISOLET 舊 | ISOLET 新 | Letter 5 雲舊 | Letter 5 雲新 |
|---|---|---|---|---|
| 候選數／層數 | 16／10 | 16／7 | 40／21 | 40／15 |
| 排序 | 2888.4 s，104 次 | 2363.7 s，81 次 | 6556.6 s，215 次 | 4773.3 s，169 次 |
| 投票 + ArgMax | 1339.0 s，50 次 | 748.2 s，26 次 | 855.9 s，26 次 | 753.6 s，26 次 |
| 合計 | 4227.4 s，154 次 | 3111.9 s，107 次 | 7412.5 s，241 次 | 5526.9 s，195 次 |
| 排序後距離誤差 | 1.02e-9 | 9.43e-10 | 1.64e-9 | 1.17e-9 |
| 最小間距 | 1.98e-8 | 1.98e-8 | 1.53e-8 | 1.53e-8 |
| one-hot 誤差 | 3.42e-14 | 2.40e-14 | 3.52e-14 | 1.99e-13 |
| 結果密文 | 10.5 MB | 10.5 MB | 10.5 MB | 10.5 MB |
| RAM + swap 取樣最大值 | 沒有量 | 41.2 GB | 沒有量 | 41.5 GB |

- ISOLET 預測 0（票數 5 比 0），Letter 預測 20（4 比 1），都等於明文 kNN 和真實類別；最小的 8 筆順序全對。
- Letter 5 雲的舊投票已經是 26 次 bootstrapping，所以少的 46 次都來自排序。投票的 bootstrapping 次數相同，時間卻差 102.3 s（約 12%），所以不同次執行的秒數不能直接當成做法的差別。
- 整個重跑（含載入和解密核對）：ISOLET 52:49.75，Letter 5 雲 1:33:26。
- RAM + swap 每分鐘取樣一次（ISOLET 52 筆，Letter 93 筆），可能漏掉更高的瞬間。
- 限制：各只有 1 筆查詢；都用到 swap，對時間的影響沒有量。

**Digits 2 雲完整流程，新版（`--packed-query --merge`），128-bit，查詢 0 — 通過（2026-12-27 20:56 到 12-28 01:20）。** 由另一個 session 執行，數字已對過 log `out_v2_digits_secure_m2_q0.log`、`out_v2_digits_secure_m2_q0_mem.csv` 和 `out/results_multicloud_split_v2.csv`。和上面三組不同，這筆從查詢加密到解密**全部重跑**，沒有接續點（resumed = 0）。`--packed-query` 把每個雲端的查詢放進 1 個密文，雲端再自行展開。

| 項目 | 原版 | 新版 |
|---|---|---|
| 查詢上傳（2 雲合計） | 9933.1 MB | 42.0 MB |
| 候選（2 雲合計）／結果 | 369.2 MB／12.6 MB | 369.2 MB／12.6 MB |
| 傳輸合計 | 10314.9 MB | 423.8 MB |
| 雲端 0／1 filter | 7140.4／6926.1 s，各 269 次 bootstrapping | 6985.8／6877.9 s，各 271 次 |
| Coordinator 排序 | 2241.4 s，88 次，10 層 | 1632.3 s，65 次，7 層 |
| 投票 + ArgMax | 261.7 s，10 次 | 259.3 s，10 次 |
| Coordinator 合計 | 2503.1 s，98 次 | 1891.6 s，75 次 |
| 全流程 bootstrapping | 636 次 | 617 次 |
| 全部牆鐘（各方依序執行） | 約 4 小時 39 分 | 4:24:36 |
| 距離誤差，雲端／Coordinator | 3.06e-9／2.59e-9 | 3.64e-9／3.03e-9 |
| one-hot 誤差 | 3.51e-14 | 1.07e-14 |
| RAM + swap 取樣最大值 | 沒有量 | 雲端 33.1／33.3 GB，Coordinator 32.7 GB |

- 預測 0＝明文 kNN＝真實類別，票數 5 比 0。兩個雲端各 31 層都沒有換錯，Coordinator 最小的 8 筆順序全對。
- 雲端距離誤差約為最小間距 2.68e-8 的 1/7。
- 展開查詢在每個雲端花 3.5／3.6 s，算距離 3.0／2.9 s。雲端各多 2 次 bootstrapping。
- RAM + swap 每分鐘取樣一次，可能漏掉更高的瞬間。
- 限制：只有 1 筆查詢，票數 5 比 0；兩版各跑一次，時間差包含不同次執行的波動。

**Letter 2 雲（N = 8192）完整流程，新版（`--packed-query --merge`），128-bit，查詢 0 — 通過（2026-12-28 07:43 到 18:07）。** 由另一個 session 執行，數字已對過 log `out_v2_letter_secure_m2_q0.log`、`out_v2_letter_secure_m2_q0_mem.csv` 和 `out/results_multicloud_split_v2.csv`。和 Digits 那筆一樣，從查詢加密到解密**全部重跑**，沒有接續點（resumed = 0）。

| 項目 | 原版 | 新版 |
|---|---|---|
| 查詢上傳（2 雲合計） | 2483.3 MB | 33.6 MB |
| 候選（2 雲合計）／結果 | 566.4 MB／33.6 MB | 566.4 MB／10.5 MB |
| 傳輸合計 | 3083.3 MB | 610.5 MB |
| 雲端 0／1 filter | 16676.1／16479.7 s，各 436 次 bootstrapping | 16586.2／16582.9 s，各 438 次 |
| Coordinator 排序 | 3758.2 s，104 次，10 層 | 3120.9 s，81 次，7 層 |
| 投票 + ArgMax | 1691.8 s，53 次 | 914.3 s，26 次 |
| Coordinator 合計 | 5450.0 s，157 次 | 4035.2 s，107 次 |
| 全流程 bootstrapping | 1029 次 | 983 次 |
| 全部牆鐘（各方依序執行） | 10:47:57 | 10:24:27 |
| 距離誤差，雲端／Coordinator | 4.35e-9／1.93e-9 | 4.49e-9／2.11e-9 |
| one-hot 誤差 | 5.10e-10 | 1.78e-13 |
| RAM + swap 取樣最大值 | 雲端 1 43.3 GB，Coordinator 48.2 GB（每 5 分鐘） | 雲端 43.1／43.7 GB，Coordinator 48.2 GB（每分鐘） |

- 預測 20＝明文 kNN＝真實類別，票數 4 比 1。兩個雲端各 43 層都沒有換錯，Coordinator 最小的 8 筆順序全對。
- 過濾沒有變快：兩個雲端合計差不到 0.1%。少掉的牆鐘時間幾乎全部來自 Coordinator。
- 新版 Coordinator 有兩次時間：前面只重跑 Coordinator 那次 4041.3 s，這次 4035.2 s，差 0.2%。
- 雲端最後一層的距離誤差約為最小間距 1.53e-8 的 1/3.4。
- 展開查詢在每個雲端花 0.9／1.1 s，算距離 0.8／0.7 s。雲端各多 2 次 bootstrapping。
- 限制：只有 1 筆查詢；兩版都大量用到 swap，對時間的影響沒有量。

**ISOLET 2 雲完整流程，新版（`--packed-query --merge`），128-bit，查詢 0 — 通過（2026-12-28 到 12-29）。** 由另一個 session 執行，數字已對過 log `out_v2_isolet_secure_m2_q0.log`、`out_v2_isolet_secure_m2_q0_mem.csv` 和 `out/results_multicloud_split_v2.csv`。從金鑰產生到解密**全部重跑**，沒有接續點（resumed = 0）。

**雲端 0 的過濾時間用 12-30 的重跑。** 12-28 至 29 那次執行到雲端 0 第 3 層時，電腦睡眠了 29341 s（Windows 事件紀錄：12-28 23:41:16 至 12-29 07:50:17），所以那次 log 的雲端 0 時間 41085.8 s 和總時間 15:39:11 不能直接用。12-30 只重跑雲端 0 的過濾（log `out_v2_isolet_secure_m2_q0_cloud0_rerun.log` 和同名 `_mem.csv`），中途沒有睡眠，前 8 名正確，39 層都沒有換錯。重跑的輸出沒有再送給 Coordinator；預測、誤差、雲端 1 和 Coordinator 都是 12-28 至 29 那次的。

| 項目 | 原版 | 新版 |
|---|---|---|
| 查詢上傳（2 雲合計） | 95761.6 MB | 58.7 MB |
| 候選（2 雲合計）／結果 | 1019.4 MB／10.5 MB | 1019.4 MB／10.5 MB |
| 傳輸合計 | 96791.5 MB | 1088.6 MB |
| 雲端 0 filter | 10984.9 s，406 次 bootstrapping | 11469.0 s（12-30 重跑），408 次 |
| 雲端 1 filter | 10941.4 s，406 次 | 11592.5 s，408 次 |
| Coordinator 排序 | 2888.4 s，104 次，10 層 | 2366.0 s，81 次，7 層 |
| 投票 + ArgMax | 1339.0 s，50 次 | 769.7 s，26 次 |
| Coordinator 合計 | 4227.4 s，154 次 | 3135.7 s，107 次 |
| 全流程 bootstrapping | 966 次 | 923 次 |
| 全部牆鐘（各方依序執行） | 7:34:35 | 約 7 小時 25 分（計算值，各階段實測時間相加，不是一次跑完量到的） |
| 距離誤差，雲端／Coordinator | 2.80e-9／1.02e-9 | 2.89e-9／6.89e-10 |
| one-hot 誤差 | 3.42e-14 | 1.07e-13 |
| RAM + swap 取樣最大值 | 沒有量 | 雲端各 35.5 GB，Coordinator 41.4 GB |

- 預測 0＝明文 kNN＝真實類別，票數 5 比 0。兩個雲端各 39 層都沒有換錯，Coordinator 最小的 8 筆順序全對。
- 過濾沒有變快：兩個雲端比原版慢約 4% 和 6%，bootstrapping 各只多 2 次。原版同樣大小的過濾（Letter 5 雲，N = 4096、26 類、406 次）量到 11453.0–11784.4 s，所以這次在不同次執行的差異範圍內，看不出是改版造成的。
- 展開查詢在每個雲端花 37.1／35.0 s，算距離 31.1／29.2 s。
- 雲端距離誤差約為最小間距 1.98e-8 的 1/6.8。
- 限制：只有 1 筆查詢；兩個雲端（最多約 4 GB）和 Coordinator（約 10 GB）都用到 swap，時間只能當參考。

**Letter 5 雲完整流程，新版（`--packed-query --merge`），128-bit，每雲 N = 4096，查詢 0 — 通過（2026-12-29 15:05 到 12-30 08:33）。** 由另一個 session 執行，數字已對過 log `out_v2_letter_secure_m5_q0.log`、`out_v2_letter_secure_m5_q0_mem.csv` 和 `out/results_multicloud_split_v2.csv`。從金鑰產生到解密**全部重跑**，沒有接續點（resumed = 0）；每分鐘的記憶體紀錄沒有中斷，電腦中途沒有睡眠。

| 項目 | 原版 | 新版 |
|---|---|---|
| 查詢上傳（5 雲合計） | 6208.2 MB | 83.9 MB |
| 候選（5 雲合計）／結果 | 2548.5 MB／10.5 MB | 2548.5 MB／10.5 MB |
| 傳輸合計 | 8767.2 MB | 2642.9 MB |
| 雲端 0–4 filter | 11453.0／11544.2／11784.4／11659.9／11768.2 s，各 406 次 bootstrapping | 11612.0／11515.1／11449.8／11170.2／11207.2 s，各 408 次 |
| Coordinator 排序 | 6556.6 s，215 次，21 層 | 4802.9 s，169 次，15 層 |
| 投票 + ArgMax | 855.9 s，26 次 | 771.0 s，26 次 |
| Coordinator 合計 | 7412.5 s，241 次 | 5573.9 s，195 次 |
| 全流程 bootstrapping | 2271 次 | 2235 次 |
| 全部牆鐘（各方依序執行） | 沒有（Coordinator 是修正後重跑的） | 17:27:55 |
| 距離誤差，雲端／Coordinator | 2.63e-9／1.64e-9 | 3.08e-9／9.78e-10 |
| one-hot 誤差 | 3.52e-14 | 2.05e-14 |
| RAM + swap 取樣最大值 | 沒有量 | 雲端 34.9–35.8 GB，Coordinator 41.7 GB |

- 預測 20＝明文 kNN＝真實類別，票數 4 比 1。五個雲端各 39 層都沒有換錯，Coordinator 最小的 8 筆順序全對。
- 過濾沒有明顯變快：五個雲端合計 58209.7 → 56954.3 s（−2%），bootstrapping 反而各多 2 次。
- 新版 Coordinator 有兩次時間：前面只重跑 Coordinator 那次 5526.9 s，這次 5573.9 s，差約 1%。
- 展開查詢在每個雲端花 0.8–1.1 s，算距離 0.7–0.8 s。
- 雲端最後一層的距離誤差約為最小間距 1.53e-8 的 1/5。
- 限制：只有 1 筆查詢；各階段都用到 swap，時間只能當參考。

### 更大的資料集：ISOLET 單雲 filter，ring 2¹³ — 3/3 通過（**非 128-bit 安全**，2026-12-23）

由另一個 session 執行，程式是 `multicloud_data.py`；數字已對過 log `out_isolet13_c0_q0.log`、`q1`、`q2` 和 `out/results_cloud_data.csv`。ISOLET 有 617 個特徵、26 類，分成 2 個雲端，這裡只跑雲端 0：3119 筆，N = 4096，39 層，K_out = 8。三筆同時跑，每筆 5 執行緒。

| 查詢 | 前 8 名／label | 換錯的層 | 密文下算距離 | filter 時間 | bootstrapping | 距離誤差 | 記憶體 |
|---|---|---|---|---|---|---|---|
| 0 | 正確／正確 | 無 | 9.4 s | 1419.3 s | 406 | 2.65e-11 | 2.21 GB |
| 1 | 正確／正確 | 無 | 9.3 s | 1445.1 s | 406 | 2.60e-11 | 2.21 GB |
| 2 | 正確／正確 | 無 | 9.4 s | 1458.0 s | 406 | 2.68e-11 | 2.20 GB |

- 最小間距 1.98e-8，距離誤差約為它的 1/750。
- 特徵從 Letter 的 16 個增加到 617 個，算距離從 1.0–1.3 s 變成 9.3–9.4 s，仍不到 filter 時間的 1%。
- 限制：只有單雲、3 筆，沒有跑 Coordinator 和投票。128-bit 的查詢 0 見下方。

**單雲 filter，128-bit，查詢 0 — 通過（2026-12-24，同一個 session 執行，已對過 log `out_isolet_secure_c0_q0.log` 和 csv）：** 雲端 0，3119 筆，N = 4096，39 層，K_out = 8，prec 17，ring 2¹⁷。前 8 名和 label 正確，沒有任何一層換錯；距離誤差 3.06e-9（最小間距 1.98e-8，約 1/6），label 誤差 3.08e-9；加密 241.9 s，密文下算距離 104.5 s，406 次 bootstrapping，記憶體 32.19 GB。log 的 filter 時間是 18087.2 s，但**中途手動暫停過，不能當效能數據**。只有 1 筆，沒有跑排序和投票。

### 更大的資料集：ISOLET 2 雲完整流程，查詢 0 — ring 2¹³（非 128-bit 安全）和 128-bit 都通過（2026-12-25）

由另一個 session 執行，程式是 `multicloud_split_data.py`；數字已對過 log `out_isolet13_m2_q0.log`、`out_isolet_secure_m2_q0.log` 和 `out/results_multicloud_split_data.csv` 的 records = 6238 兩列。617 個特徵、26 類，每雲 3119 筆（N = 4096，39 層），K_out = 8，k = 5。候選剛好 16/16 格，沒有空格。兩次都沒有接續點（resumed = 0）。

| 項目 | ring 2¹³，prec 18（**非 128-bit 安全**） | ring 2¹⁷，prec 17（128-bit） |
|---|---|---|
| 各雲前 8 名／換錯的層 | 全對／無 | 全對／無 |
| Coordinator 16 筆候選順序 | 全對 | 全對 |
| 預測＝明文 kNN＝真實類別 | 0，票數 5 比 0 | 0，票數 5 比 0 |
| 距離誤差：雲端最大／Coordinator | 2.54e-11／1.68e-11 | 2.80e-9／1.02e-9 |
| one-hot 誤差 | 6.95e-15 | 3.42e-14 |
| 每雲 filter（各 406 次 bootstrapping） | 725.3／732.6 s | 10984.9／10941.4 s |
| Coordinator 排序（104 次） | 185.3 s | 2888.4 s |
| 投票 + ArgMax（50 次） | 90.1 s | 1339.0 s |
| 查詢／每雲送出／結果 | 5994.4／32.0／0.7 MB | 95761.6／509.7／10.5 MB |
| 記憶體峰值 | 2.66 GB | 32.20 GB |
| 牆鐘（各方在同一台機器依序跑） | 30:18 | 7:34:35 |

- 128-bit 距離誤差約為最小間距 1.98e-8 的 1/7。
- 128-bit 查詢密文每雲 47880.8 MB（617 個特徵各一個密文），是傳輸量的主要來源。
- 限制：只有 1 筆查詢，而且 5 個鄰居同類，不能當成正確率。

### 投票階段的層數檢查，digits 8 雲，ring 2¹¹，查詢 0 — 修正後通過（**非 128-bit 安全**，2026-12-25）

**問題：** label 排序完要連乘兩次遮罩才檢查層數。剩餘層數太少時，乘完就沒有層可用，投票前的 bootstrapping 會當掉。**修正：** 乘第一次遮罩前先檢查，剩餘層數小於 3 就先 bootstrapping。

設定：8 雲 × K_out 8 = 64/64 格（沒有空格），k = 5，prec 18，`--clean --fill random`，8 執行緒。腳本：`reference/vote_test.sh`，log：`out_vote8_mine.log`。

| 程式 | 投票寫法 | 結果 | bootstrapping |
|---|---|---|---|
| `multicloud_split.py` | 新 | 64 筆候選順序全對，票數 5 比 0，預測＝明文 kNN＝真實類別，one-hot 誤差 4.57e-16 | 每雲 197、排序 183、投票 19 |
| `reference/multicloud_split_bak_1225.py` | 舊，同一批雲端輸出 | 排序全對，投票時 `DropLastElement` 錯誤，程式中止 | 排序 183 |
| `multicloud.py` | 新 | 前 5 名全對，票數 5 比 0，預測＝明文 kNN＝真實類別，one-hot 誤差 3.89e-16 | 每雲 197、Coordinator 合計 202 |

- 另一個 session 在 `multicloud_split_data.py` 上做同樣的對照，結果相同（log `out_vote8_oldnew.log`，已核對）。
- 先前的結果不受影響：那些執行都跑完投票，沒有發生這個錯誤。
- 限制：只有 1 筆查詢。

### 最終設定，K_out = 16、32，ring 2¹³，查詢 0–2 — 6/6 通過（**非 128-bit 安全**，2026-12-21）

指令：`enc_dist.py run --queries 0 1 2 --kout 16|32 --clean --onehot --fill random`（log：`out_encdist_fill13_k16.log`、`out_encdist_fill13_k32.log`，csv：`out/results_encdist_fill.csv`）。密文下算距離 + one-hot label，N = 2048。

| K_out | 層數 | correct／labels_ok | first_wrong_layer | 距離誤差 | label 誤差 | filter 秒數 | bootstrapping | 記憶體 |
|---|---|---|---|---|---|---|---|---|
| 8（查詢 0–9，上節） | 35 | 10/10 | 0 | 1.41–1.84e-11 | 1.56–2.08e-11 | 365.5–396.2 | 300 | 2.19 GB |
| 16 | 41 | 3/3 | 0 | 1.61–1.82e-11 | 1.94–2.05e-11 | 436.9–442.9 | 357 | 2.19 GB |
| 32 | 46 | 3/3 | 0 | 2.02–2.10e-11 | 2.08–2.15e-11 | 493.2–497.5 | 406 | 2.19 GB |

- 每層約 10.6–10.8 s，與 K_out 無關；時間大致與層數成正比。
- 誤差隨層數略增（35 → 46 層，約 1.6e-11 → 2.0e-11），仍遠小於最小間距 2.68e-8。

### 最終設定，K_out = 16，128-bit，查詢 0 — 通過，沒有任何一層換錯（2026-12-22）

指令：`enc_dist.py run --secure --prec 17 --queries 0 --kout 16 --clean --onehot --fill random`，log：`out_encdist_fill_secure_k16_q0.log`，csv：`out/results_encdist_fill.csv`。一次跑完，中間沒有暫停。

| 項目 | K_out = 16（查詢 0） | K_out = 8（對照） |
|---|---|---|
| 層數 | 41 | 35 |
| correct／labels_ok／換錯的層 | True／True／無 | 查詢 0–4 全部 True／True／無 |
| 距離計算誤差 | 4.4e-13 | 4.3–5.3e-13 |
| 最終誤差 距離／label | 3.67e-9／1.87e-9 | 2.65–3.84e-9／1.58–2.03e-9 |
| filter 時間 | 9499.5 s（2 小時 38 分） | 7861.6 s（查詢 4，當時唯一可用的時間） |
| bootstrapping | 357 | 300 |
| 記憶體峰值 | 32.17 GB | 32.16 GB |

- 時間是 K_out = 8 的 1.21 倍；層數是 1.17 倍，bootstrapping 是 1.19 倍。兩邊各只有 1 筆時間，而且是不同查詢。
- 一般的層 186–217 s；第 10、19、28、37 層 466–468 s（18 次 bootstrapping，其他層 6–8 次）。K_out = 8 只有前三次。
- 距離誤差在這四層各跳升一次，最終約為最小間距 2.68e-8 的 1/7。
- 限制：128-bit 的 K_out = 16 只有 1 筆查詢。K_out = 32 見下一節。

### 最終設定，K_out = 32，128-bit，查詢 0 — 通過，沒有任何一層換錯（2026-12-22）

指令：`enc_dist.py run --secure --prec 17 --queries 0 --kout 32 --clean --onehot --fill random`，log：`out_encdist_fill_secure_k32_q0.log`，csv：`out/results_encdist_fill.csv`。一次跑完，牆鐘 3:04:37。

**128-bit 下 K_out 的影響（同一組最終設定，N = 2048，one-hot）：**

| K_out | 層數 | 查詢 | 正確／換錯的層 | 距離誤差 | label 誤差 | filter 時間 | 相對 K_out = 8 | bootstrapping | 記憶體 |
|---|---|---|---|---|---|---|---|---|---|
| 8 | 35 | 0–9 | 10/10／無 | 2.65–3.96e-9 | 1.53–2.03e-9 | 平均 7993.8 s（查詢 4–9） | 1 | 300 | 32.16 GB |
| 16 | 41 | 0 | 1/1／無 | 3.67e-9 | 1.87e-9 | 9499.5 s | 1.19 | 357 | 32.17 GB |
| 32 | 46 | 0 | 1/1／無 | 4.33e-9 | 2.26e-9 | 11007.6 s | 1.38 | 406 | 32.17 GB |

- K_out = 8 的時間是查詢 4–9 共 6 筆的平均（2026-12-23 更新；原本只有查詢 4 的 7861.6 s，相對時間 1.21／1.40）。K_out = 16、32 各只有查詢 0 的 1 筆時間。
- K_out = 32 的時間略微偏高：第 8–19 層合計 3225 s，K_out = 16 同樣位置、同樣 bootstrapping 次數的層是 3019 s，多約 206 s（總時間的 2%）。其中第 18、19 層（約 14:39–14:53）和另一個 session 的明文模擬（14:42–14:48）重疊，多出的約 117 s 可能是它造成的；其餘原因未查。第 22 層起恢復正常。
- 第 10、19、28、37、46 層各多刷新一次距離，誤差跟著跳升。最終距離誤差約為最小間距 2.68e-8 的 1/6。
- 限制：K_out = 16、32 各只有 1 筆 128-bit 查詢，不能當成正確率。

### 和 ObliviousFilter 比較：正確性（**明文**，精確比較器，`compare_filter.py`，2026-12-22）

所有方法用同一份資料、同樣 500 筆查詢、同樣的平手規則（距離 × 2048 + 索引），k = 5。比較器完全精確，所以差異只來自演算法。成功 = 真正的前 5 名都在輸出的 K_out 格裡。log：`out_compare_filter.log`，csv：`out/compare_filter.csv`。

| 方法 | K_out = 8 | 16 | 32 | 64 | 128 | 256 |
|---|---|---|---|---|---|---|
| **SIMD Bitonic** | 100% | 100% | 100% | 100% | 100% | 100% |
| 論文原版，T = 1 | 0.20% | 0.28% | 0.84% | 1.44% | 2.24% | 5.08% |
| 論文原版，T = 10、32 | 0% | 0% | 0% | 0% | 0% | 0% |
| 修正版 A：T 個獨立 pivot，T = 10 | 4.20% | 11.36% | 23.64% | 44.36% | 71.28% | 92.72% |
| 修正版 A，T = 32 | 11.92% | 31.72% | 58.04% | 85.16% | 98.20% | 100% |
| 修正版 B：單輪抽樣 pivot（s = 64） | 17.96% | 43.32% | 67.60% | 89.64% | 98.12% | 99.60% |
| 修正版 C：固定輪數，T = 5 | 27.20% | 47.60% | 65.40% | 80.20% | 91.00% | 97.60% |
| 修正版 C，T = 10 | 92.40% | 97.20% | 99.40% | 99.80% | 100% | 100% |
| 修正版 C，T = 15 | 100% | 100% | 100% | 100% | 100% | 100% |

- SIMD Bitonic 和修正版 C 每格是 500 筆；有隨機 pivot 的方法每格是 500 筆 × 5 組亂數 = 2500 次。
- 論文原版照第 5 章 Algorithm ObliviousFilter 和 PartitionByMask 逐行實作：`dir = 0` 時會丟掉比 pivot 小的那一側，所以輪數越多越差。
- 修正版 A 是 `docs/meeting_1210/oblivious_filter.tex`（剪枝目標 K = k），B 是 `exp/ckks_fullenc`，C 是 `oblivious_quickselect.py`（「取第一個」規則）。
- A、B 的實測略高於理論值（例：B、K_out = 8 理論 15.02%），因為理論算的是「保留的筆數不超過 K_out」，超過時依位置截斷仍可能剛好留下前 5 名。
- 修正版 C 在 T = 15 也是 100%，但這是實測，不是保證：它的保證只在 T ≥ N 時成立，而且目前沒有加密實作。SIMD Bitonic 只要 K_out ≥ k 且比較器精度足夠就一定正確。

### 和 ObliviousFilter 比較：加密下的成本，ring 2¹³（**非 128-bit 安全**，2026-12-22）

對照組是修正版 B（單輪抽樣 pivot，`exp/ckks_fullenc/ckks_fullenc.py`，程式未改），用 `count_qs.py` 包住計數。同一台機器，沒有同時跑其他實驗。log：`out_qs13_k128.log`、`out_qs13_k128_noscatter.log`、`out_qs13_k8.log`。論文原版沒有跑加密，因為它在明文下就會丟掉鄰居。

| 每筆查詢 | SIMD Bitonic，K_out = 8 | 修正版 B，K_out = 128 | 修正版 B，K_out = 8 |
|---|---|---|---|
| 明文成功率（上一節） | 100% | 98.12% | 17.96% |
| 加密實測 | 10/10 正確 | 3/3 正確 | 0/1（保留 20 筆，超過 8 格） |
| bootstrapping | **300** | 733 | 93 |
| rotation | 770 | 約 783 | 約 783 |
| ct×ct 乘法 | 5484 | 5964 | 804 |
| filter 時間 | **372.3 s**（10 筆平均） | 約 731 s（727–732） | 119 s |
| 送給 Coordinator 的候選數 | 8 | 128 | 8 |
| 輸出 | 已搬好的距離和 label | 只有選擇矩陣 W | 只有選擇矩陣 W |

- 成功率相近時（100% 對 98.12%），SIMD Bitonic 的時間約是一半，bootstrapping 約 41%，候選數是 1/16。
- 修正版 B 的時間分布（K_out = 128）：pivot 45–47 s、比較 28 s、scatter 654–658 s，約九成在 scatter。scatter 有 43 批，每批 16 次 bootstrapping，隨 K_out 增加。
- **這個比較對修正版 B 有利：** 它的程式停在選擇矩陣 W，還沒算用 W 搬距離和 10 個 label 的成本。
- 兩邊的精度設定不同：修正版 B 用 4096 格，比較時 f₃ 疊 20 次，選取和 scatter 疊 16 次；SIMD 用 2048 格、f₃ 疊 28 次。
- 修正版 B 的加密查詢數少（3 筆和 1 筆），成功率請引用明文的結果。修正版 C 沒有加密實作，沒有成本數據。

### 複雜度：實際運算次數（`count_ops.py`，2026-12-22）

用計數代理包住 CryptoContext，跑**原本的程式碼**（不修改），記錄每一次 EvalRotate／EvalMult／EvalBootstrap／ReEncrypt。設定同最終版（密文距離、one-hot、`--clean`、`--fill random`），ring 2¹³，查詢 0（log：`out_count_single.log`、`out_count_multi.log`，csv：`out/ops_single.csv`、`out/ops_multi.csv`）。

要不要 bootstrapping 只看密文剩幾層（公開），不看資料，所以**每筆查詢、每個 ring 次數都一樣**。驗證：bootstrapping 次數和先前實測的 log 完全相同（300／357／406，多雲 269／98），128-bit 的 log 也是 300。一次 bootstrapping 算一次，內部的 rotation 不另計。

**單一雲端，N = 2048，one-hot（10 個 label 密文）：**

| 階段 | K_out | 層數 | bootstrapping | rotation | ct×ct 乘法 | ct×明文 | ct×常數 | 加減 | f₃ |
|---|---|---|---|---|---|---|---|---|---|
| 密文距離 | — | — | 0 | 0 | 64 | 1 | 0 | 128 | 0 |
| filter | 8 | 35 | 300 | 770 | 5420 | 70 | 4028 | 4246 | 1007 |
| filter | 16 | 41 | 357 | 902 | 6351 | 82 | 4720 | 4975 | 1180 |
| filter | 32 | 46 | 406 | 1012 | 7126 | 92 | 5296 | 5582 | 1324 |

依層的種類（K_out = 8）：sort 6 層 45 次 bootstrapping、elim 8 層 72 次、merge 21 層 183 次；每層 6–18 次 bootstrapping（18 次是距離和 10 個 label 都要刷新的那一層）。

**由計數驗證的關係式（三組 K_out 都完全成立，L = 層數，C = 10 類）：**

- rotation = 2(1 + C)·L = 22L：每層距離和每個 label 各轉一次、轉回一次。
- f₃ = 28L + 刷新次數（K_out 8／16／32 各刷新 27／32／36 次）。每層只有一次 sign，比較在同一個密文的所有格子同時做。
- ct×ct 乘法 = 5·f₃ + (1 + C)·L；ct×常數 = 4·f₃；ct×明文 = 2L。
- bootstrapping 每層平均 8.57／8.71／8.83 次，沒有封閉式，由層數決定。
- **每層的運算次數和 N 無關**（N ≤ 格子數時）；N 只透過層數 r(r+1)/2 + (m−r) + (m−r−1)·r 影響總量，r = log₂K_out，m = log₂N。

**多雲，2 個雲端，k = 5，每雲 1024 格：**

| 一方／階段 | 層數 | bootstrapping | rotation | ct×ct 乘法 | f₃ | PRE |
|---|---|---|---|---|---|---|
| 每個雲端：密文距離 | — | 0 | 0 | 64 | 0 | — |
| 每個雲端：filter（K_out = 8） | 31 | 269 | 682 | 4801 | 892 | — |
| 每個雲端：遮罩 + PRE | — | 0 | 0 | 0 | 0 | 11 |
| Coordinator：合併 | — | 0 | 11 | 0 | 0 | — |
| Coordinator：完整排序 16 筆 | 10 | 88 | 220 | 1550 | 288 | — |
| Coordinator：投票 + ArgMax | — | 10 | 59 | 278 | 54 | 1 |

ArgMax 是 9 次比較 × f₃ 疊 6 次 = 54。計數這次的秒數比正式量測慢約 15–20%（filter 400 s 對 331 s），時間一律以前面各節的量測為準。

**傳輸量：** 見下一節。

### 通訊量：密文大小（`ct_size.py`，2026-12-22）

用 OpenFHE 的 BINARY 序列化量位元組數。log：`out_ctsize_pipe.log`、`out_ctsize_13.log`、`out_ctsize_secure.log`；csv：`out/ct_size.csv`。

**步驟一：** 在 ring 2¹³ 跑一次多雲查詢 0，程式不改，記錄每個跨方密文的層級和大小。這次查詢本身也正確，預測 0。

| 傳輸 | 每筆查詢的個數 | 層級（已用掉） | 每個大小，ring 2¹³ 實測 |
|---|---|---|---|
| Querist → 每個雲端（查詢特徵） | 64 | 0（新加密） | 4.86 MB |
| 每個雲端 → Coordinator（PRE 後，距離 + 10 個 label） | 11 | 29 | 1.05 MB |
| Coordinator → Querist（PRE 後，one-hot） | 1 | 31 | 0.79 MB |

**步驟二：** 用新加密的密文量每一層級 0–36 的大小，ring 2¹³ 和 128-bit 各量一次。128-bit 時 OpenFHE 選 ring 2¹⁷，不產生 bootstrapping 金鑰，記憶體峰值 2.23 GB。

ring 2¹³ 下，這樣量到的大小和步驟一的實際密文只差不到 0.1%。例：層級 29 是 1,052,537 B，步驟一是 1,053,254 B。每多用一層，大小線性減少，128-bit 下每層少約 2.10 MB。

| 項目 | ring 2¹³ | 128-bit（ring 2¹⁷） |
|---|---|---|
| 密文，層級 0 | 4.86 MB | 77.60 MB |
| 密文，層級 29 | 1.05 MB | 16.78 MB |
| 密文，層級 31 | 0.79 MB | 12.59 MB |
| 公鑰 | 6.56 MB | 104.87 MB |
| re-encryption key（每一對） | 19.68 MB | 314.59 MB |

**每筆查詢的傳輸量（2 個雲端）。** 128-bit 欄是「128-bit 實測的單個大小」乘上「ring 2¹³ 實測的個數和層級」，不是 128-bit 完整流程的實測。層級由深度和程式決定，跟 ring 無關，兩者設定相同，所以假設層級一致。 **後來的 128-bit 多雲完整流程（查詢 0）實測值和計算值一致，合計 10.3 GB。**

| 傳輸 | ring 2¹³（實測） | 128-bit（計算） |
|---|---|---|
| Querist → 每個雲端 | 64 × 4.86 MB = 311 MB | 64 × 77.60 MB = 4.97 GB |
| 每個雲端 → Coordinator | 11 × 1.05 MB = 11.6 MB | 11 × 16.78 MB = 185 MB |
| Coordinator → Querist | 0.79 MB | 12.6 MB |
| 每筆查詢合計（2 雲） | 646 MB | 10.3 GB |

一次性的金鑰（不隨查詢重複）：re-encryption key 3 把，128-bit 共 944 MB；若私鑰由 Key Manager 保管（見洩漏分析的假設），乘法、rotation 和 bootstrapping 金鑰也要由它傳給雲端和 Coordinator。這部分沒有量序列化大小；依記憶體推估，128-bit 下每一方約 30 GB。

- **查詢的上傳佔 96%：** 64 個新加密、層級 0 的密文，128-bit 下每個雲端 4.97 GB。和資料庫大小無關，只跟特徵數 64 和雲端數成正比。
- **可能的改法（都沒有實作或測試）：**
  1. 把 64 個查詢值放進 1 個密文，雲端用 rotation 展開。上傳變成 1 個密文，但雲端多 64 次 rotation 和遮罩。
  2. 查詢用較高的層級加密，例如只留算距離需要的層數。這會讓 filter 一開始就要 bootstrapping，要重新確認誤差。
  3. 雲端和 Coordinator 送出前先把密文降到最低需要的層級。


### 洩漏分析（設計層面，未實測）

假設同原本 C++ 設計（`src/KeyManager.cpp`）：私鑰由 Key Manager 產生和保管，雲端和 Coordinator 只拿到 evaluation key、rotation key、bootstrapping key 和 PRE 的 re-encryption key。本原型為了檢查才讓同一個程式持有私鑰，解密只用來對答案。

| 一方 | 看到的明文 | 看到的密文 | 公開資訊 |
|---|---|---|---|
| 雲端 m | 自己的資料（本來就是它的） | 查詢特徵、距離、label、所有中間結果 | N、K_out、層數、遮罩、bootstrapping 位置、執行時間 |
| Coordinator | 無 | M·K_out 個候選的距離和 label、投票、ArgMax 結果 | M、K_out、k、層數 |
| Querist | 最終 one-hot 類別向量 | — | — |

- **存取模式不洩漏：** 每一層要比較哪兩格、遮罩、方向都只由 N 和 K_out 決定；bootstrapping 位置只由層數決定。程式裡沒有依資料的分支；計數只跑了查詢 0，但先前所有查詢的 bootstrapping 次數都相同（例：K_out = 8 的 10 筆都是 300），與此一致。
- **時間：** 運算序列固定，沒有依資料的分支。各查詢的 filter 時間仍有差異（例：多雲查詢 0 約 370–400 s，其他約 325 s）；查詢 0 每次都是程式跑的第一筆，可能是暖機，但沒有另外驗證，所以不能說時間完全不洩漏。
- **Querist 只拿到類別**，看不到鄰居、距離或票數。
- **限制：**
  1. PRE 是 INDCPA 模式（OpenFHE 的 CKKS 沒有 HRA），不涵蓋對 re-encryption 的主動攻擊。
  2. CKKS 是近似加密，Querist 解密的結果帶有計算雜訊（one-hot 誤差約 1e-15–1e-14）。這版沒有加 noise flooding，雜訊理論上可能帶有其他方資料的資訊（CKKS 的 IND-CPA^D 問題）。
  3. 若雲端和 Coordinator 共謀並且拿到私鑰，以上都不成立；這依賴 Key Manager 可信。

## 推估（未實測）

- one-hot 完整 35 層（ring 2¹³）：`--clean` 約 35 × 12 s ≈ 7 分鐘；v1 約 4 × 9.4 s + 31 × 23.5 s ≈ 13 分鐘。→ `--clean` 已實測 438.8 s（7.3 分鐘）。
- one-hot，128-bit（ring 2¹⁷），`--clean`：若比例與 ring 2¹³ 相同（約 +15%），約 35 × 213 s × 1.15 ≈ 2 小時 20 分。多 10 個密文，記憶體會略高於 32 GB，可能更依賴 swap。→ 已實測：8162 s（2 小時 16 分），記憶體 32.16 GB 未增加。

- 步驟 6 無負載時的時間：每層約 10.5 s × 層數 → K_out 16 約 430 s（已實測 2 筆）、K_out 32 約 480 s → 最終設定已實測 493–498 s（3 筆）。

- `--clean` + prec 17，128-bit 完整 35 層：D 約在第 10、19、28 層各 bootstrapping 一次，每次約 +1.1e-9 → 最終約 3–4e-9。→ 已由上方實測確認：最終 3.17e-9，三次跳升位置相符。
- 只跑了 1 筆查詢。其他查詢的誤差應相近（誤差來自 bootstrapping 次數，與資料無關），但 128-bit 下 10 筆的正確率未實測。→ 已實測 one-hot 查詢 0–4：查詢 0、1、3、4 的誤差相近（2.9–3.3e-9）。查詢 2 在第 14 層有一次比較錯誤，所以「與資料無關」的推估不成立。 最終設定（random fill）的查詢 0–9 也已實測，10/10 正確（2026-12-23）。

- 128-bit，一筆完整查詢（K_out = 8，35 層）：35 × 210 s ≈ 123 分鐘（probe 程式的外推）。ring 2¹³ 時完整流程每層比 probe 快約 15%，所以實際可能略短。
- 128-bit 誤差累積：ring 2¹³ 時單層誤差 8e-12，35 層後最終 4–6e-11（約 6 倍）。若同倍數套到 2¹⁷，最終約 1.5e-8，接近最小間距 2.68e-8，**正確性未知，需實跑確認**。→ 已由步驟 5 實測推翻：實際最終誤差 7.1e-8，比這個推估大約 5 倍。
- CLAUDE.md 原外推（2 核心）：約 32 GB、每層 13–17 分鐘。記憶體與實測相符；本機 16 執行緒每層 3.5 分鐘。

- 最終設定，K_out = 32，128-bit，1 筆查詢：依 bootstrapping 次數比例，9499.5 s × 406／357 ≈ 10,800 s（約 3 小時）。正確性需實跑確認。 → 已實測：11007.6 s，結果正確。
