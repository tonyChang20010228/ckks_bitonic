# CP-kNN 實驗狀況總覽

更新：2026-12-30 11:53。這份只做統整，細節和原始數字以各節連結的文件、log、csv 為準。log 裡的 `<user>` 是遮掉的電腦使用者名稱，其他內容沒有改。

標記：**128-bit** = `HEStd_128_classic`（ring 2¹⁷）；**非安全** = `HEStd_NotSet`，不可當成安全參數的結果；**明文** = 沒有加密的模擬。

## 1. 目前結論

1. **本地 filter 目前的候選方案是 SIMD Bitonic top-K**（[`simd_topk/`](../simd_topk/)）。最終設定在 128-bit 下共跑完 22 次（含改版後 4 次），filter 沒有任何一層換錯，最後結果都正確；其中改版前的 Letter 5 雲第一次在 Coordinator 失敗，修正空格的填法後只重跑 Coordinator 才正確。**老師還沒正式同意。**
2. **多雲完整流程**（距離 → filter → PRE → Coordinator → 投票 → ArgMax）已在 **128-bit** 下跑通 4 種設定（digits 2 雲、Letter 5 雲和 2 雲、ISOLET 2 雲，各 1 筆查詢）；非安全參數下測過較多查詢，也全部正確。
3. **更大的資料集**：Letter 和 ISOLET 在 128-bit 下，單雲 filter 和完整流程（Letter 5 雲和 2 雲、ISOLET 2 雲）都各有 1 筆正確，都是查詢 0。每雲筆數最多測到 8000（Letter 2 雲，N = 8192），128-bit 和**非安全**的 ring 2¹⁴ 各 1 筆，都正確。
4. **論文原本的 Quick-Select filter 要改**：原程式是占位實作，附錄的演算法也會丟掉真正的鄰居，明文成功率只有 0–5%。
5. **舊的第 7 章 filter、排序、準確率和時間數字不能沿用**，理由見 [`revision_audit.md`](revision_audit.md)。
6. **2026-12-26 改版：** 查詢壓成每朵雲 1 個密文，Coordinator 接著各雲的結果做、不再從頭排序。C++ 和 Python 都完成，加密測試都正確。128-bit 用 Python 版重跑了 4 種設定的整個流程（digits、Letter、ISOLET 各 2 雲，以及 Letter 5 雲），各 1 筆，都正確。Coordinator 的時間：digits −24%，其他三組 −25% 到 −26%。每朵雲的查詢從 1.2–47.9 GB 變成 17–29 MB。過濾沒有變快，所以各雲同時跑的話，過濾加 Coordinator 推算：digits −8%，Letter 2 雲 −7%，ISOLET 2 雲 −3%，Letter 5 雲 −10%。

## 2. SIMD Bitonic top-K（主線）

完整紀錄：[`simd_topk/RESULTS.md`](../simd_topk/RESULTS.md)、[`new_datasets.md`](new_datasets.md)。

最終設定：密文下算距離、one-hot label、`--clean`、`--fill random`；bootstrapping 精度參數在 128-bit 用 17，ring 2¹³ 用 18。

### 128-bit

**這張表的完整流程都是 2026-12-26 改版前的程式**，改版後的在「[改版](#改版查詢打包coordinator-不再從頭排序2026-12-26)」那一節。RSS 峰值是單一程序用到的實體記憶體，受 WSL 的記憶體上限（約 32 GB）限制；超出的部分放在 swap，這張表只有 Letter 2 雲有記錄，所以其他設定實際需要的可能更多。

| 實驗 | 結果 | 時間／筆 | RSS 峰值 |
|---|---|---|---|
| digits 單雲，K_out = 8，查詢 0–9 | 10/10 | filter 平均 7993.8 s（查詢 4–9，7861.6–8162.8 s） | 32.16 GB |
| digits 單雲，K_out = 16，查詢 0 | 1/1 | filter 9499.5 s | 32.17 GB |
| digits 單雲，K_out = 32，查詢 0 | 1/1 | filter 11007.6 s | 32.17 GB |
| Letter 單雲（5 雲中的 1 雲，3200 筆），K_out = 8，查詢 0 | 1/1 | filter 11296.1 s | 32.23 GB |
| ISOLET 單雲（2 雲中的 1 雲，3119 筆，617 維），K_out = 8，查詢 0 | 1/1 | 不引用：記錄 18087.2 s，但中途手動暫停過 | 32.19 GB |
| **digits 2 雲完整流程**，K_out = 8，k = 5，查詢 0 | 1/1 等於明文 kNN | 每雲 7140.4／6926.1 s，Coordinator 2241.4 + 261.7 s；依序跑共約 4 小時 39 分 | 32.19 GB |
| **Letter 5 雲完整流程**，K_out = 8，k = 5，查詢 0 | 1/1 等於明文 kNN（Coordinator 重跑後） | 每雲 11453.0／11544.2／11784.4／11659.9／11768.2 s，Coordinator 6556.6 + 855.9 s；分兩次執行，沒有完整的總時間 | 32.21 GB |
| **Letter 2 雲完整流程**（每雲 8000 筆，N = 8192），K_out = 8，k = 5，查詢 0 | 1/1 等於明文 kNN | 每雲 16676.1／16479.7 s，Coordinator 3758.2 + 1691.8 s；依序跑共 10 小時 47 分 57 秒。受 swap 影響，不能和其他列比快慢 | 32.21 GB；RAM + swap 最高 48.2 GB |
| **ISOLET 2 雲完整流程**（6238 筆，617 維），K_out = 8，k = 5，查詢 0 | 1/1 等於明文 kNN | 每雲 10984.9／10941.4 s，Coordinator 2888.4 + 1339.0 s；依序跑共約 7 小時 35 分 | 32.20 GB |

**Letter 5 雲完整流程的經過**（`multicloud_split_data.py`，查詢 0，2026-12-24）

- 第一次：5 朵雲都正確，但 Coordinator 排序後的距離密文無法解密，沒有得到類別。原因是 40 筆候選放進 64 格，24 個空格都填 0.95，空格互相比較時差為 0。
- 修正：空格改填 0.91–0.95 之間互不相同的值，沿用同一組雲端輸出，只重跑 Coordinator。
- 結果：票數 4:1，預測 20＝明文 kNN＝真實類別，40 筆候選的順序全對。
- log：`simd_topk/out_letter_secure_m5_q0.log`（第一次）、`out_letter_secure_m5_q0_coord2.log`（重跑）。詳細數字見 [`new_datasets.md`](new_datasets.md)。

**Letter 2 雲完整流程，每雲 N = 8192**（`multicloud_split_data.py`，改版前，查詢 0，2026-12-25 至 26）

- 一次跑完，中途沒有暫停。兩朵雲的 43 層都沒有換錯，16 筆候選的順序全對。
- 結果：票數 4:1，預測 20＝明文 kNN＝真實類別。
- 距離誤差每一層最大 4.7e-9，最小間距是 1.53e-8；餘裕比 N = 4096（最大 2.8e-9）小。
- 記憶體不夠，用到 swap。RAM + swap 每 5 分鐘取樣一次，最高是第 1 朵雲 43.3 GB、Coordinator 48.2 GB；第 0 朵雲沒有記錄。
- log：`simd_topk/out_letter_secure_m2_q0.log`，記憶體紀錄 `out_letter_secure_m2_q0_mem.csv`。詳細數字見 [`new_datasets.md`](new_datasets.md)。

**ISOLET 2 雲完整流程**（`multicloud_split_data.py`，查詢 0，2026-12-25）

- 一次跑完，中途沒有暫停。兩朵雲都沒有換錯任何一層，16 筆候選的順序全對。
- 結果：票數 5:0，預測 0＝明文 kNN＝真實類別。
- log：`simd_topk/out_isolet_secure_m2_q0.log`；ring 2¹³ 的是 `out_isolet13_m2_q0.log`。詳細數字見 [`new_datasets.md`](new_datasets.md)。

### 非安全（沒有另外註明的都是 ring 2¹³）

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
| ISOLET 2 雲完整流程，查詢 0 | 1/1 等於明文 kNN | 每雲 725.3／732.6 s，Coordinator 275.4 s | 2.66 GB（各方分開執行） |
| Letter 2 雲完整流程，每雲 8000 筆（N = 8192，**ring 2¹⁴**），查詢 0 | 1/1 等於明文 kNN | 每雲 1712.3／1693.9 s，Coordinator 408.3 + 205.9 s；依序跑共 1 小時 7 分 30 秒 | 6.10 GB（各方分開執行） |

**Letter 2 雲，每雲 N = 8192**（`multicloud_split_data.py`，查詢 0，ring 2¹⁴，**非安全**，2026-12-25）

- 結果：票數 4:1，預測 20＝明文 kNN＝真實類別。兩朵雲的 43 層都沒有換錯，16 筆候選的順序全對。
- N 從 4096 變成 8192，每雲 bootstrapping 從 406 次變成 436 次，多約 7%。時間不能這樣比，因為 8192 格至少要 ring 2¹⁴，ring 也跟著加倍。
- 這個設定需要投票前的層數檢查，否則推算會中斷。bootstrapping 次數（每雲 436、排序 104、投票 53）和事先推算的相同。
- log：`simd_topk/out_letter14_m2_q0.log`。詳細數字見 [`new_datasets.md`](new_datasets.md)。

### 改版：查詢打包、Coordinator 不再從頭排序（2026-12-26）

- **查詢：** 所有特徵放進 1 個密文，每朵雲送 1 個，由雲端拆成每個特徵 1 個密文。
- **Coordinator：** 各雲送來的 K_out 筆已經先升後降，接著做和過濾一樣的步驟就能選出前 K_out 名，不用從頭排序。
- **投票：** 比較前先 bootstrapping 一次，後面每次比較各省一次。
- Python 只改了 `multicloud_split_data.py`，要加 `--packed-query --merge` 才會啟用，不加就和改版前一樣；C++ 主程式直接換成新做法。

| Coordinator 的層數，K_out = 8 | 2 雲 | 3–4 雲 | 5–8 雲 | 9–16 雲 |
|---|---|---|---|---|
| 改版前 | 10 | 15 | 21 | 28 |
| 改版後 | 7 | 11 | 15 | 19 |

**128-bit，digits 2 雲完整流程**（2026-12-27 至 28，查詢 0、K_out = 8、k = 5，改版前後各 1 筆）：

| | 改版前 | 改版後 |
|---|---|---|
| 類別 | 等於明文 kNN | 等於明文 kNN |
| 每雲的查詢 | 64 個密文，4966.6 MB | 1 個密文，21.0 MB |
| 讀查詢 + 展開 + 算距離 | 27.0／22.8 s | 6.7／6.8 s |
| 每雲過濾 | 7140.4／6926.1 s，各 269 次 bootstrapping | 6985.8／6877.9 s，各 271 次 |
| Coordinator 選前 K_out 名 | 10 層，2241.4 s，88 次 | 7 層，1632.3 s，65 次 |
| Coordinator 投票 + ArgMax | 261.7 s，10 次 | 259.3 s，10 次 |
| 傳輸量合計 | 10314.9 MB | 423.8 MB |
| 整支程式，各方依序跑 | 約 4 小時 39 分 | 4 小時 25 分 |
| RAM + swap 最高（每分鐘取樣） | 沒有記錄 | 兩朵雲 33.1／33.3 GB，Coordinator 32.7 GB |

- 兩朵雲的 31 層和 Coordinator 的 7 層都沒有換錯，票數 5:0。距離誤差每一層最大 3.7e-9（最小間距 2.68e-8），one-hot 誤差 1.07e-14。
- log：`simd_topk/out_v2_digits_secure_m2_q0.log`，記憶體紀錄 `out_v2_digits_secure_m2_q0_mem.csv`。

**128-bit，Letter 2 雲完整流程，每雲 N = 8192**（2026-12-28，查詢 0、K_out = 8、k = 5，改版前後各 1 筆）：

| | 改版前 | 改版後 |
|---|---|---|
| 類別 | 等於明文 kNN | 等於明文 kNN |
| 每雲的查詢 | 16 個密文，1241.6 MB | 1 個密文，16.8 MB |
| 讀查詢 + 展開 + 算距離 | 7.3／7.2 s | 2.0／2.2 s |
| 每雲過濾 | 16676.1／16479.7 s，各 436 次 bootstrapping | 16586.2／16582.9 s，各 438 次 |
| Coordinator 選前 K_out 名 | 10 層，3758.2 s，104 次 | 7 層，3120.9 s，81 次 |
| Coordinator 投票 + ArgMax | 1691.8 s，53 次 | 914.3 s，26 次 |
| 傳輸量合計 | 3083.3 MB | 610.5 MB |
| 整支程式，各方依序跑 | 10 小時 48 分 | 10 小時 24 分 |
| RAM + swap 最高 | 第 1 朵雲 43.3 GB，Coordinator 48.2 GB（每 5 分鐘取樣） | 兩朵雲 43.1／43.7 GB，Coordinator 48.2 GB（每分鐘取樣） |

- 兩朵雲的 43 層和 Coordinator 的 7 層都沒有換錯，票數 4:1。距離誤差每一層最大 4.5e-9（最小間距 1.53e-8），one-hot 誤差 1.78e-13。
- 過濾沒有變快：兩朵雲加起來差不到 0.1%。整支程式少了 23.5 分鐘，幾乎全部來自 Coordinator。
- log：`simd_topk/out_v2_letter_secure_m2_q0.log`，記憶體紀錄 `out_v2_letter_secure_m2_q0_mem.csv`。

**128-bit，ISOLET 2 雲完整流程**（617 維，2026-12-28 至 29，查詢 0、K_out = 8、k = 5，改版前後各 1 筆）：

| | 改版前 | 改版後 |
|---|---|---|
| 類別 | 等於明文 kNN | 等於明文 kNN |
| 每雲的查詢 | 617 個密文，47880.8 MB | 1 個密文，29.4 MB |
| 讀查詢 + 展開 + 算距離 | 213.1／209.8 s | 68.5／64.5 s |
| 第 0 朵雲過濾 | 10984.9 s，406 次 bootstrapping | 11469.0 s（12-30 單獨重跑），408 次 |
| 第 1 朵雲過濾 | 10941.4 s，406 次 | 11592.5 s，408 次 |
| Coordinator 選前 K_out 名 | 10 層，2888.4 s，104 次 | 7 層，2366.0 s，81 次 |
| Coordinator 投票 + ArgMax | 1339.0 s，50 次 | 769.7 s，26 次 |
| 傳輸量合計 | 96791.5 MB | 1088.6 MB |
| 整支程式，各方依序跑 | 7 小時 35 分 | 約 7 小時 25 分（**計算值**，各段實測時間相加） |
| RAM + swap 最高（每分鐘取樣） | 沒有記錄 | 兩朵雲都是 35.5 GB，Coordinator 41.4 GB |

- 兩朵雲的 39 層和 Coordinator 的 7 層都沒有換錯，票數 5:0。距離誤差每一層最大 3.0e-9（最小間距 1.98e-8），one-hot 誤差 1.07e-13。
- **第 0 朵雲的過濾時間用 12-30 的重跑。** 完整流程跑到它的第 3 層時，電腦睡眠了 8 小時 9 分（12-28 23:41:16 到 12-29 07:50:17，Windows 事件紀錄）。醒來後程式接著跑，結果不受影響，但那次量到的 41085.8 s 和總時間 15 小時 39 分都含睡眠，不能用。第 1 朵雲和 Coordinator 在睡眠之後才跑，不受影響。
- 重跑用同一組金鑰和查詢密文，中途沒有睡眠，前 8 名全對，39 層都沒有換錯，距離誤差每一層最大 3.2e-9。重跑的輸出沒有再送給 Coordinator；類別、誤差、傳輸量和其他時間都是完整流程那次的。
- 過濾比改版前慢 4–6%，每雲只多 2 次 bootstrapping。同樣大小的過濾（Letter 5 雲，N = 4096、26 類）改版前量到 11453.0–11784.4 s，改版後 11170.2–11612.0 s，所以這次的時間在不同次執行的差異範圍內，看不出是改版造成的。
- log：`simd_topk/out_v2_isolet_secure_m2_q0.log`，記憶體紀錄 `out_v2_isolet_secure_m2_q0_mem.csv`。重跑第 0 朵雲的是 `out_v2_isolet_secure_m2_q0_cloud0_rerun.log` 和同名的 `_mem.csv`。

**128-bit，Letter 5 雲完整流程**（每雲 3200 筆，2026-12-29 至 30，查詢 0、K_out = 8、k = 5，改版前後各 1 筆）：

| | 改版前 | 改版後 |
|---|---|---|
| 類別 | 等於明文 kNN（Coordinator 重跑後） | 等於明文 kNN |
| 每雲的查詢 | 16 個密文，1241.6 MB | 1 個密文，16.8 MB |
| 讀查詢 + 展開 + 算距離 | 6.1–7.7 s | 1.7–2.2 s |
| 每雲過濾 | 11453.0／11544.2／11784.4／11659.9／11768.2 s，各 406 次 bootstrapping | 11612.0／11515.1／11449.8／11170.2／11207.2 s，各 408 次 |
| Coordinator 選前 K_out 名 | 21 層，6556.6 s，215 次 | 15 層，4802.9 s，169 次 |
| Coordinator 投票 + ArgMax | 855.9 s，26 次 | 771.0 s，26 次 |
| 傳輸量合計 | 8767.2 MB | 2642.9 MB |
| 整支程式，各方依序跑 | 分兩次執行，沒有完整的總時間 | 17 小時 28 分 |
| RAM + swap 最高（每分鐘取樣） | 沒有記錄 | 五朵雲 34.9–35.8 GB，Coordinator 41.7 GB |

- 五朵雲的 39 層和 Coordinator 的 15 層都沒有換錯，票數 4:1。距離誤差每一層最大 3.6e-9（最小間距 1.53e-8），one-hot 誤差 2.05e-14。
- 過濾沒有變快：五朵雲平均少 2%，但個別從慢 1.4% 到快 4.8% 都有，在不同次執行的差異範圍內。
- 從產生金鑰到解密一次跑完，中途電腦沒有睡眠。
- log：`simd_topk/out_v2_letter_secure_m5_q0.log`，記憶體紀錄 `out_v2_letter_secure_m5_q0_mem.csv`。

**128-bit，Coordinator 改版前 → 後**（都是查詢 0、K_out = 8、k = 5，取自上面四張表）：

| | 選前 K_out 名 | 投票 + ArgMax | 合計 | bootstrapping | RAM + swap 最高 |
|---|---|---|---|---|---|
| digits 2 雲（N = 1024） | 2241.4 → 1632.3 s | 261.7 → 259.3 s | 2503.1 → **1891.6 s**（−24%） | 98 → 75 | 32.7 GB |
| ISOLET 2 雲 | 2888.4 → 2366.0 s | 1339.0 → 769.7 s | 4227.4 → **3135.7 s**（−26%） | 154 → 107 | 41.4 GB |
| Letter 5 雲 | 6556.6 → 4802.9 s | 855.9 → 771.0 s | 7412.5 → **5573.9 s**（−25%） | 241 → 195 | 41.7 GB |
| Letter 2 雲（N = 8192） | 3758.2 → 3120.9 s | 1691.8 → 914.3 s | 5450.0 → **4035.2 s**（−26%） | 157 → 107 | 48.2 GB |

- 四筆的類別都等於明文 kNN 和真實類別，前 8 名的順序全對，沒有一層換錯。
- **過濾沒有變快。** 每朵雲各有一台同樣的機器同時跑的話，過濾加 Coordinator 推算：digits 9644 → 8877 s（−8%），Letter 2 雲 22126 → 20621 s（−7%），ISOLET 2 雲 15212 → 14728 s（−3%），Letter 5 雲 19197 → 17186 s（−10%）。這是**計算值**，不含加密、讀檔、金鑰和傳輸。ISOLET 只少 3%，是因為這次過濾比改版前慢；過濾時間如果和改版前一樣，會是 −7%。
- 新版 Coordinator 跑過 2 次的有三組，第一次（2026-12-27）沿用改版前的雲端輸出，第二次是完整流程：Letter 2 雲 4041.3 和 4035.2 s（差 0.2%），ISOLET 2 雲 3111.9 和 3135.7 s（差 0.8%），Letter 5 雲 5526.9 和 5573.9 s（差 0.9%）。
- 秒數只能當參考：其他時間都只量 1 次，改版後都用到 swap。Letter 5 雲的投票前後都是 26 次 bootstrapping，時間還是差了約 10%。bootstrapping 次數不受影響。
- 記憶體每分鐘取樣一次，可能漏掉更高的瞬間。Letter 2 雲改版前是 48.2 GB，沒有減少；其他三組改版前沒有記錄。
- 只重跑 Coordinator 的 log：`simd_topk/out_v2_isolet_secure_m2_coord.log`、`out_v2_letter_secure_m5_coord.log`、`out_v2_letter_secure_m2_coord.log`，記憶體紀錄是同名的 `_mem.csv`。

非安全參數的加密測試（都是查詢 0、K_out = 8、k = 5；次數是 bootstrapping）：

| 設定 | 結果 | 每雲次數，改版前 → 後 | Coordinator 次數，改版前 → 後 |
|---|---|---|---|
| C++，digits 2 雲，ring 2¹³ | 等於明文 kNN | 269 → 271 | 98 → 75 |
| Python，digits 2 雲，ring 2¹³ | 等於明文 kNN | 269 → 271 | 98 → 75 |
| Python，digits 5 雲，ring 2¹³ | 等於明文 kNN | 228 → 230 | 212 → 147 |
| Python，digits 8 雲，ring 2¹¹ | 等於明文 kNN | 197 → 199 | 202 → 147 |
| Python，ISOLET 2 雲，ring 2¹³，只重跑 Coordinator | 等於明文 kNN | – | 154 → 107 |
| Python，Letter 2 雲，ring 2¹⁴，只重跑 Coordinator | 等於明文 kNN | – | 157 → 107 |

Python 版 Coordinator 的時間（2 雲，選前 K_out 名 + 投票，各 1 筆）：digits 127.6 → 83.5 s，ISOLET 275.4 → 193.0 s，Letter 614.2 → 391.6 s，少 30–36%。每朵雲的過濾沒有變快，只多 2 次 bootstrapping。

「只重跑 Coordinator」是沿用改版前存下的雲端輸出。digits 5 雲改版前的次數是推算，其他都是實測。log：`results/simd_cpp_digits2_q0_20261226.txt`、`simd_topk/out_v2_reg11.log`（8 雲，新舊各跑一次）、`out_v2_ring13.log`。

**128-bit，查詢大小、展開和算距離**（不含過濾，log：`simd_topk/out_v2_q128.log`）：

| | digits（64 維） | Letter（16 維） | ISOLET（617 維） |
|---|---|---|---|
| 每雲的查詢，改版前 | 64 個密文，4966.6 MB | 16 個，1241.6 MB | 617 個，47880.8 MB |
| **每雲的查詢，改版後** | **1 個，21.0 MB** | **1 個，16.8 MB** | **1 個，29.4 MB** |
| 展開 + 算距離 | 6.2 s | 1.7 s | 60.7 s |
| 距離誤差 | 4.0e-13 | 1.3e-12 | 8.2e-13 |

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
| Letter 128-bit 5 雲，Coordinator 排序後無法解密 | 空格都填 0.95，空格互相比較時差為 0，雜訊被放大到超出範圍 | 空格改填 0.91–0.95 之間互不相同的值 |
| 投票階段中斷（C++ 小範例；Python 版 digits 8 雲） | 排序後 label 只剩 2 層，兩次遮罩後剩 0 層，無法 bootstrapping | 遮罩前先檢查層數，不夠就先 bootstrapping。C++ 版和 Python 的 `multicloud_split_data.py`、`multicloud_split.py`、`multicloud.py` 都已實測；`multicloud_data.py` 加了同一行，還沒用會中斷的設定實測。Letter 2 雲（N = 8192）推算也會遇到，用新寫法實跑 1 筆，正確；1 雲推算也會遇到，沒有實跑 |
| 128-bit 多雲在 32 GB 機器上放不下多組金鑰 | 每一方的金鑰約 30 GB | `multicloud_split.py`，各方分開執行，密文經由檔案傳送 |

投票修正的實測：digits 8 雲（N = 256），查詢 0，k = 5，K_out = 8，ring 2¹¹（**非安全**）。沿用同一批雲端輸出，舊寫法在投票時中斷，新寫法等於明文 kNN，票數 5:0；bootstrapping 次數（每雲 197、排序 183、投票 19）和層數推算相同。log：`simd_topk/out_vote8_oldnew.log`（`multicloud_split_data.py`）、`out_vote8_mine.log`（另外兩支，新寫法也正確）。前面表格裡，除了 Letter 2 雲用新寫法，其他完整流程都用舊寫法跑完投票，結果不受影響。

**通訊量（每筆查詢）。** 改版後的實測：digits 2 雲 423.8 MB、Letter 2 雲 610.5 MB、ISOLET 2 雲 1088.6 MB、Letter 5 雲 2642.9 MB。現在最大的部分是各雲上傳的候選。

改版前的實測：digits 2 雲在 ring 2¹³ 是 646 MB，128-bit 是 10.3 GB，其中 96% 是查詢上傳（9933.1 MB）。Letter 5 雲 128-bit 是 8.8 GB，其中 71% 是查詢上傳（6208.2 MB）；Letter 2 雲 128-bit 是 3.1 GB，其中 81% 是查詢上傳（2483.3 MB）。ISOLET 2 雲 128-bit 是 96.8 GB，其中 99% 是查詢上傳（95761.6 MB），因為每朵雲、每個特徵各要一個密文，而 ISOLET 有 617 維。

## 3. 其他實驗線

| 實驗線 | 狀態 | 重點 | 紀錄 |
|---|---|---|---|
| C++ 主程式修正（PRE、RotSum、Bitonic、ArgMax） | 完成 | 原本的 PRE 解密全部失敗，改用 HYBRID 金鑰切換後正常 | [`repro_ch7.md`](repro_ch7.md) |
| C++ 主程式換成 SIMD Bitonic top-K | 非安全 ring 2¹³，改版前後各 1 筆 | digits 2 雲完整流程等於明文 kNN，72 層和 69 層都沒有換錯；128-bit 只試跑過前 3 層（改版前） | [`repro_ch7.md`](repro_ch7.md) |
| C++ 打包 Bitonic 端到端（近似比較器） | 非安全，ring 32768 | UCI 3823 筆、2 雲、12/12 等於明文 kNN，約 36 分鐘／筆；M = 2／5／10 和 N = 200–3823 也掃過 | [`repro_ch7.md`](repro_ch7.md)、[`results/`](../results/) |
| C++ 打包 filter，MNIST 規模（單雲 6000 筆） | 非安全，1 筆 | 投票正確，1505 s，20.3 GB；不含距離計算和 Coordinator | [`packed_mnist_20261208.txt`](../results/packed_mnist_20261208.txt) |
| 大資料集模擬（近似比較器，10 雲） | **明文** | MNIST 一致率 99.4–99.6%；**Covertype 只有 74–76%，校準值域後 88–90%** | [`repro_ch7.md`](repro_ch7.md) |
| 修正版 Quick-Select（單輪抽樣 pivot） | 128-bit **未完成** | 查詢 0、1 的 pivot 和過濾都保留了真正的前 5 名，但各有 1 筆遮罩翻轉；搬移步驟沒有跑，所以 log 的 `success 0/2` 不代表完整流程的成敗。含 swap 共 12.5 小時 | [`exp/ckks_fullenc/`](../exp/ckks_fullenc/) |
| 固定輪數 Oblivious Quick-Select | 只有**明文** | digits 上 T = 10：K_out = 8 時 92.4%，K_out ≥ 128 時 100%；T = 15 時全部 100%。還沒有 CKKS 實作 | [`oblivious_quickselect_20261214.md`](oblivious_quickselect_20261214.md) |

C++ 打包版和 `simd_topk/` 用的比較器不同：前者是較淺的近似比較器，後者是 f₃ 疊 28 次。兩邊的正確率和時間不能混在一起比較。C++ 主程式的新版（`include/simd_topk.h`）和 `simd_topk/` 用同一個比較器。

## 4. 限制

- 128-bit 只有 22 次，另外有 3 次只重跑 Coordinator、1 次只重跑一朵雲的過濾（ISOLET 2 雲）：digits 單雲 12 次（10 個不同查詢）、Letter 單雲 1 次、ISOLET 單雲 1 次、digits 2 雲完整流程 2 次（改版前後各 1 次，同一筆查詢，票數 5:0）、Letter 2 雲完整流程 2 次（改版前後各 1 次，同一筆查詢，票數 4:1）、Letter 5 雲完整流程 2 次（改版前後各 1 次，同一筆查詢，票數 4:1）、ISOLET 2 雲完整流程 2 次（改版前後各 1 次，同一筆查詢，票數 5:0），不足以宣稱一般的正確率。
- 128-bit 的時間，digits 單雲 K_out = 8 有 6 筆可用（查詢 4–9），ISOLET 單雲沒有可用的（中途暫停過；要看 filter 時間請用 2 雲完整流程那次），其他設定都只有 1 筆。查詢 1–3 中途暫停過、查詢 0 原因不明地變慢，不列入；查詢 9 後段也略慢，但有列入。改版後的 ISOLET 2 雲，第 0 朵雲的過濾時間來自單獨重跑，總時間是各段實測相加的計算值。
- 改版後的 128-bit 完整流程有 4 種設定（digits、Letter、ISOLET 各 2 雲，以及 Letter 5 雲），各 1 筆，都是查詢 0。
- 記憶體需求高：128-bit 下一方的 RAM + swap 最高 33.3 GB（digits 2 雲）、42 GB（N = 4096）、48 GB（N = 8192），超過這台電腦的 32 GB，所以時間都受 swap 影響。
- 只差一票和平手的投票只在非安全參數下測過（改版前的程式；改版後只有明文檢查）。
- SIMD Bitonic top-K 的 N = 8192，128-bit（改版前後各 1 次）和 ring 2¹⁴（**非安全**）都只測過查詢 0。128-bit 那兩次大量用到 swap，時間不能拿來推算規模變大後的速度。
- 各方在同一台機器上依序執行，傳輸是檔案或記憶體，沒有網路延遲。
- key 用全域索引，總筆數越多，最小間距越小（digits 2.68e-8，ISOLET 1.98e-8，Letter 1.53e-8）。換資料集時要重新確認 f₃ 次數和誤差。
- PRE 是 INDCPA 模式，因為 OpenFHE 的 CKKS 不支援 HRA；決定維持並寫成限制。也沒有加 noise flooding。

## 5. 待辦

1. **請老師決定：** 是否採用 SIMD Bitonic top-K，以及 `--clean`、精度參數 17、隨機填充這三項調整；K_out 用多少。過濾方法和論文其他段落的英文草稿、差異表、要決定的事：`docs/meeting_0104/01_filter_method.md`（只在本機），還沒併入論文。
2. **請老師決定：** 舊稿無法重現的圖表數據怎麼處理。
3. 補更多 128-bit 查詢：digits 單雲 K_out = 8 已有 10 筆，四種完整流程（digits 2 雲、Letter 5 雲和 2 雲、ISOLET 2 雲）、K_out = 16／32、Letter 和 ISOLET 單雲都還只有 1 筆。
4. 把資料集、K_out 和 k 的結果整理成論文表格（R1 #12–#18）。
5. 向宣宇要 R1 #26、#27 原文，核對[比較表](meeting_1217/01_comparison_table.md)的欄位。

**程式碼：** 公開 repo `CPKNN_fix` 的 `main` 已合併 `clean-update`，並更新到 ISOLET 128-bit 單雲的結果（2026-12-24，commit `81c92e0`）。已在 WSL 用 OpenFHE 1.4.2 從乾淨的 `main`（`e3f008c`，之後只改過 README 和 csv）編譯成功，`cpknn_demo` 通過；ObliviousFilter 的比較沒有放上去。

## 6. 重跑

在 WSL Ubuntu 24.04、裝好 `openfhe`、`numpy`、`scikit-learn` 的環境裡，於 `simd_topk/` 執行：

```bash
# 非安全，單雲，10 筆
python3 enc_dist.py run --queries 0 1 2 3 4 5 6 7 8 9 --kout 8 --clean --onehot --fill random
# 128-bit，單雲，1 筆（約 2 小時，記憶體至少 32 GB）
python3 enc_dist.py run --secure --prec 17 --queries 0 --kout 8 --clean --onehot --fill random
# 非安全，2 雲完整流程
python3 multicloud.py run --clouds 2 --k 5 --queries 0 --clean --fill random --check
# 128-bit，2 雲完整流程，1 筆（約 4 小時 40 分，記憶體至少 32 GB；--dir 會存放私鑰和約 10 GB 密文）
python3 multicloud_split.py run --secure --prec 17 --clouds 2 --k 5 --kout 8 --queries 0 --clean --fill random --dir ~/cpknn/split_t17
# 128-bit，ISOLET 2 雲完整流程，1 筆（約 7 小時 35 分，記憶體至少 32 GB；--dir 會存放私鑰，每朵雲的查詢密文 47.9 GB，用完即刪）
python3 multicloud_split_data.py run --data isolet --secure --prec 17 --clouds 2 --k 5 --kout 8 --queries 0 --clean --fill random --query-per-cloud --dir ~/cpknn/splitd_isolet17
# 128-bit，Letter 2 雲完整流程（每雲 N = 8192），1 筆（約 10 小時 48 分，RAM + swap 約 48 GB；--dir 會存放私鑰）
python3 multicloud_split_data.py run --data letter --secure --prec 17 --clouds 2 --k 5 --kout 8 --queries 0 --clean --fill random --keep --dir ~/cpknn/splitd_letter17_m2
# 非安全，Letter 5 雲完整流程，1 筆（約 1 小時 20 分）
python3 multicloud_data.py run --data letter --clouds 5 --k 5 --kout 8 --queries 0 --clean --fill random --check
# 非安全，ring 2¹⁴，Letter 2 雲完整流程（每雲 N = 8192），1 筆（約 1 小時 8 分；--dir 會存放私鑰）
python3 multicloud_split_data.py run --data letter --logring 14 --prec 18 --clouds 2 --k 5 --kout 8 --queries 0 --clean --fill random --dir ~/cpknn/splitd_letter14
```

`multicloud_split_data.py` 加上 `--packed-query --merge` 就是改版後的做法，結果寫到 `out/results_multicloud_split_v2.csv`。例如：

```bash
# 改版後，128-bit，digits 2 雲完整流程，1 筆（約 4 小時 25 分，RAM + swap 約 33 GB；--dir 會存放私鑰）
python3 multicloud_split_data.py run --data digits --secure --prec 17 --clouds 2 --k 5 --kout 8 --queries 0 --clean --fill random --packed-query --merge --dir ~/cpknn/v2_digits17
# 改版後，128-bit，Letter 2 雲完整流程（每雲 N = 8192），1 筆（約 10 小時 25 分，RAM + swap 約 48 GB；--dir 會存放私鑰）
python3 multicloud_split_data.py run --data letter --secure --prec 17 --clouds 2 --k 5 --kout 8 --queries 0 --clean --fill random --packed-query --merge --keep --dir ~/cpknn/v2_letter17_m2_full
# 改版後，128-bit，ISOLET 2 雲完整流程，1 筆（約 7 小時 25 分，RAM + swap 約 41 GB；--dir 會存放私鑰）
python3 multicloud_split_data.py run --data isolet --secure --prec 17 --clouds 2 --k 5 --kout 8 --queries 0 --clean --fill random --packed-query --merge --keep --dir ~/cpknn/v2_isolet17_full
# 改版後，128-bit，Letter 5 雲完整流程，1 筆（約 17 小時 30 分，RAM + swap 約 42 GB；--dir 會存放私鑰）
python3 multicloud_split_data.py run --data letter --secure --prec 17 --clouds 5 --k 5 --kout 8 --queries 0 --clean --fill random --packed-query --merge --keep --dir ~/cpknn/v2_letter17_m5_full
# 改版後，非安全，digits 2 雲完整流程，1 筆（約 12 分鐘；--dir 會存放私鑰）
python3 multicloud_split_data.py run --data digits --logring 13 --prec 18 --clouds 2 --k 5 --kout 8 --queries 0 --clean --fill random --packed-query --merge --dir ~/cpknn/v2_digits13
```

只重跑 128-bit 的 Coordinator：先用 `--keep` 跑過完整流程、留下各雲的候選密文，再用同樣的參數加 `--merge`、換一個 `--dir`（裡面連到原本的金鑰和候選檔）。`reference/coord_merge_secure.sh` 就是這樣做的：

```bash
# 128-bit，ISOLET 2 雲和 Letter 5 雲，只重跑 Coordinator（約 53 分鐘和 1 小時 33 分，RAM + swap 最高約 42 GB；資料夾裡已有結果時會跳過）
bash reference/coord_merge_secure.sh prepare && bash reference/coord_merge_secure.sh run
```

只重跑一朵雲的過濾：用原本的參數再加 `--stage cloud --party 0`，`--dir` 裡要有原本的金鑰和這朵雲的查詢密文。結果在 log 和該資料夾的 `q0_cloud0.json`，不會寫進 csv。

C++ 部分的建置與指令見 [`repro_ch7.md`](repro_ch7.md) 的「重跑方式」。
