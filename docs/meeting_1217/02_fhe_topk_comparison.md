# 補充比較：非互動的 FHE kNN 與 top-k（草稿）

2026-12-23。補 [01_comparison_table.md](01_comparison_table.md) 沒有涵蓋的一類論文。那份比的是多雲 PPkNN 的架構（9 篇），這份比的是**同樣不互動、直接在 FHE 密文上選 top-k** 的方法。英文表：[02_fhe_topk_comparison.tex](02_fhe_topk_comparison.tex)

## 結論

1. **我們的 filter 演算法本身不能當成新貢獻。** Engorgio（USENIX Security 2025）已經在 CKKS 上做打包的截斷 bitonic top-k，用的也是 OpenFHE、128-bit、ring 2¹⁷。它的流程是先排好小區塊，再重複「兩塊比較、保留可能進前 k 名的部分」〔文，§5.3〕，和我們的 Phase 1、2 結構基本相同。
2. **「單台、不互動的 FHE kNN」也不是新的。** Zuber–Sirdey（2021）和 Cong 等（2024）都已做到，自報的時間比我們短很多。Cong 等也是用截斷排序網路（TFHE）。
3. **「CKKS 上的非互動 kNN」也已經有了：** NOMOS（ePrint 2026/2262），一定要引用。
4. **還能主張的是組合：** 多個機構各自持有資料與金鑰、每個機構一台、伺服器間不來回互動、連投票都在密文下做，查詢者只拿到類別。下表讀過原文的論文都沒有同時做到。
5. **實作上的發現也可以寫：** 128-bit bootstrapping 會因填充值產生共同偏移而換錯，以及對應的修正（`RESULTS.md`）。讀過的這幾篇沒看到討論這個問題，但沒有逐篇全文確認。
6. **「To our knowledge, first」先不要放。** 有兩篇多方 kNN 還沒讀到全文（見「還沒讀到的」）。

**依據標記：** 〔文〕讀過該論文原文；〔摘〕只看到摘要或搜尋結果的片段，引用前要讀原文；〔測〕我們的實測；〔推〕我們的推論。

## 表 A：功能

| | 資料擁有者 | 誰看得到資料庫 | 查詢 | 伺服器與互動 | top-k 方法 | 投票 | 查詢者拿到 |
|---|---|---|---|---|---|---|---|
| **我們** | **多個，各自金鑰**（PRE）〔測〕 | 各雲只看到自己的 | 加密 | 每機構 1 台 + Coordinator，單向上傳 | 截斷 bitonic，打包 | **密文下**〔測〕 | **只有類別** |
| Zuber–Sirdey, PoPETs 2021 | 1〔文〕 | 查詢加密時，資料庫是明文；反過來也可以。**不能兩者都加密**〔文，§1.2〕 | 加密或明文 | 1 台，不互動〔文〕 | 兩兩比較矩陣，O(N²)〔文〕 | 解密後做〔文，§5.2〕 | k 個近鄰的選取結果，自己投票〔文，§5.2〕 |
| Cong 等, SAC 2024 | 1，就是伺服器〔文，§4.1〕 | 伺服器，明文〔文〕 | 加密 | 1 台，不互動〔文〕 | 截斷 odd-even + Yao，O(N log²k)〔文〕 | 解密後做〔文，§4〕 | k 個 label |
| Liu 等 CKKSKNNC, SCN 2021 | 1，和查詢者是同一人〔文〕 | 加密〔文〕 | 加密 | 1 台〔文〕 | **沒有**，使用者解密所有相似度後自己選〔文，§5.1〕 | 解密後做 | 對所有資料的相似度 |
| Engorgio, USENIX Sec 2025 | 1，就是客戶端〔文，§3.5〕 | 加密〔文〕 | 加密 | 1 台，一來一回〔文〕 | **截斷 bitonic，打包，CKKS〔文，§5.3〕，和我們同類** | 沒有（資料庫查詢，不是分類） | top-k 資料 |
| NOMOS, ePrint 2026/2262 | 1，持有資料庫、查詢和私鑰〔摘〕 | 加密〔摘〕 | 加密 | 1 台，不互動〔摘〕 | 兩兩排名 + ReLU 取 top-k，CKKS〔摘〕 | 沒看到 | 沒看到 |

## 表 B：各篇自己報告的成本（**不能直接比快慢**）

硬體、執行緒數、資料是否加密、精度都不同。

| | 規模 | 時間 | 硬體 | 安全性 | 記憶體 |
|---|---|---|---|---|---|
| **我們**，單雲 filter | N = 2048 格（1297 筆），d = 64，K = 8 | 7993.8 s（6 筆平均）〔測〕 | 9800X3D，16 執行緒 | 128-bit | RSS 32.2 GB，不含 swap |
| **我們**，2 雲完整流程 | 1297 筆，K = 8，k = 5 | 約 4 小時 25 分（1 筆，依序跑）〔測〕 | 同上 | 128-bit | RAM + swap 33.3 GB |
| Zuber–Sirdey | N = 457，d = 64，k = 3，scikit-learn 手寫數字 | 70.8 分〔文，Table 4〕 | i7-6600U，單執行緒 | λ = 110〔文，Table 2〕 | 沒看到 |
| Cong 等 | **N = 1000，d = 64，k = 5** | **227.5 s（4 執行緒）**，642.3 s（1 執行緒）〔文，Table 3〕 | i9-9900 | 128-bit〔文〕 | 最大的實驗 700 MB〔文〕 |
| Engorgio | 1,000 列，ORDER BY（完整排序，不是 top-k） | 574.3 s〔文，Table 3〕 | Xeon Gold 6226R，單執行緒 | 128-bit，ring 2¹⁷〔文〕 | 機器 512 GB，用量沒寫 |
| Mazzone 等, USENIX Sec 2025 | 128 個值，完整排序 | 78.64 s〔文，摘要〕 | Xeon 8358，64 執行緒 | 128-bit，ring 到 2¹⁷，不用 bootstrapping〔文，§6.1〕 | 多執行緒約 17 GB〔文，Table 2〕 |
| Rovida 等, ePrint 2025/1150 | 128 個值，完整排序 | 約 22 s，精度 0.001〔摘〕 | 沒看到 | 沒看到 | 3 GB〔摘〕 |

- Engorgio 的 top-k 只有圖和相對倍數（比先前方法快 4–58 倍），沒有可引用的秒數〔文，§6.2〕。
- NOMOS 摘要說比 Mazzone 等快將近 8 倍、比 Engorgio 最多快 828 倍〔摘〕，絕對時間和參數還沒讀到。

## 為什麼我們慢這麼多

Cong 等是最接近的對照：都是 kNN、d = 64、k = 5，它的「MNIST」註腳連到 UCI 手寫數字集〔文，註 7〕，和我們的 digits 同一來源〔推〕。Zuber–Sirdey 用的也是 scikit-learn 那份 1,797 張 8×8 的資料〔文，§5.2.1〕，和我們相同。Cong 等約 4 分鐘，我們的單雲 filter 約 2 小時 13 分。差別不只是實作：

| | Cong 等 | 我們 |
|---|---|---|
| 比較的精度 | 距離先降到 6 bit 再排序〔文，§5.2〕 | 要分辨 2.68e-8 的間距，約 25 bit〔推，log₂(1/2.68e-8)〕 |
| 平手與正確性 | 降精度後可能選到不同近鄰；N = 1000、k = 5 時準確率由明文 0.98 變成 0.96〔文，Table 3〕 | 每筆 key 不同；10/10 筆的前 8 名和明文相同〔測〕 |
| 資料庫 | 明文參與計算〔文〕 | 特徵先加密，每筆查詢 64 次密文乘法〔測〕，但這一步只要約 11 s，不是瓶頸 |
| label | 1 個密文帶 label | 10 個 one-hot 密文，之後能在密文下投票 |
| 投票 | 使用者解密 k 個 label 後自己數 | 密文下完成 |

**可以說的：** 我們用時間換「和明文 kNN 相同的選取結果」和「查詢者只看到類別」。
**不能說的：** 我們的 filter 是目前最快或最有效率的。

## 和 Engorgio 的 top-k 差在哪

| | Engorgio | 我們 |
|---|---|---|
| 網路 | 截斷 bitonic：前 log₂k 個 stage 完整做，之後重複同一個 stage〔文，§5.3〕 | Phase 1 分塊排序，Phase 2 比較、留一半、merge |
| 大數值精度 | 把數值拆成小段，逐段比較再合併〔文，摘要與 §3.1〕 | 一次比較到 2.68e-8，f₃ 疊 28 次 |
| 其他欄位怎麼跟著搬 | 另外用置換矩陣同步順序〔文，§3.1〕 | 每層用同一個交換位元搬 label |
| 資料擁有者 | 1 個 | 多個，各自金鑰 |
| 投票 | 無 | 密文下 |

它的「拆段比較」可能是我們降低比較深度的方向，還沒評估。

## R1 可能會問的問題（要先準備）

**「每個機構都用查詢者的公鑰跑 Cong 等的方法，再把 k 個候選交給查詢者，不就好了？」**〔推，不是審稿意見原文〕

這樣也不需要 PRE、也不互動，而且快很多，是目前最強的替代方案。可以回答的差別：

- 查詢者會看到每個機構的 k 個候選（共 M·k 筆的 label，要合併還得給距離），不是只有最終類別。
- 若改由伺服器在密文下合併，候選就都要在查詢者的金鑰下；這時雲或 Coordinator 與查詢者共謀即可解密。我們**同樣**有查詢者與 Coordinator 共謀的弱點，不能拿來攻擊對方。
- 每個機構保有自己的金鑰，本地中間結果不會落在查詢者的金鑰下。

要不要把這個方案當成 baseline 實際測，需要老師決定。

## 對現有文字的影響（還沒改）

| 位置 | 建議 |
|---|---|
| `01` 的「不能寫的」 | 加上：CKKS 打包截斷 bitonic top-k、單台非互動 FHE kNN、CKKS 上的非互動 kNN 都已有人做 |
| `01` 說 EV-kNN 和我們的差別是「在 CKKS 上**非互動**地跑、並做打包的部分排序」 | 這句對 EV-kNN 成立，但 Engorgio 已經這樣做，不能寫成新貢獻 |
| `01` 的英文「To our knowledge, … first」 | 讀完下面兩篇多方 kNN 之前先拿掉 |
| `.tex` 的「only one of the ten compared schemes」 | 仍成立，因為限定在那 10 列；但相關工作要另外引用本文件的論文 |
| 相關工作 | 至少引用 Zuber–Sirdey、Cong 等、NOMOS、Engorgio、Mazzone 等 |

## 還沒讀到的

| 論文 | 目前知道的 | 為什麼重要 |
|---|---|---|
| NOMOS, ePrint 2026/2262 | 摘要片段 | 最接近的 CKKS kNN |
| Li, Qian, "Efficient and Scalable Multi-party PP k-NN Classification," SecureComm 2023（LNICST 568, 266–286） | 摘要：多金鑰對稱 HE，支援任意數量的資料擁有者〔摘〕 | **可能威脅「多機構、各自金鑰」的主張**；伺服器數和互動沒看到 |
| Demir, Altilar, "Distributed PRE Protocol for Secure MPC with FHE," BlackSeaCom 2024 | 摘要：分散式 PRE 和分散式解密，用 kNN 分類器示範〔摘〕 | **PRE + FHE + kNN，和我們的組合很像** |
| Rovida 等, ePrint 2025/1150 | 摘要的數字 | CKKS 上的 bitonic 排序 |

ePrint、Springer 和 ITU 網站拒絕自動讀取或要登入，需要人工下載。這次搜尋不是系統性回顧，不能保證沒有漏掉其他論文。

## 來源

- Zuber, Sirdey: [PoPETs 2021(2) 111–129](https://www.petsymposium.org/popets/2021/popets-2021-0020.pdf)
- Cong, Geelen, Kang, Park: [SAC 2024 preproceedings](https://www.sacworkshop.org/SAC24/preproceedings/CongGeelenKangPark.pdf)
- Bian 等 (Engorgio): [USENIX Security 2025](https://www.usenix.org/system/files/usenixsecurity25-bian.pdf)
- Mazzone 等: [arXiv 2412.15126](https://arxiv.org/pdf/2412.15126)（讀的是本機的 v2）
- Liu 等: [SCN 2021, 8759922](https://doi.org/10.1155/2021/8759922)（讀的是本機的 PDF）
- NOMOS: [ePrint 2026/2262](https://eprint.iacr.org/2026/2262)（只看到摘要片段）
- Rovida 等: [ePrint 2025/1150](https://eprint.iacr.org/2025/1150)（只看到摘要片段）
- Li, Qian: [ECNU 頁面](https://pure.ecnu.edu.cn/en/publications/efficient-andscalable-multi-party-privacy-preserving-k-nn-classif/)（只有摘要）
- Demir, Altilar: [ITU 頁面](https://research.itu.edu.tr/en/publications/distributed-proxy-re-encryption-protocol-for-secure-multiparty-co/)（只看到摘要片段）
- 我們的數字：`simd_topk/RESULTS.md`
