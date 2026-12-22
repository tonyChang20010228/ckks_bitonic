# 全密文 Quick-Select filter 實驗（CKKS / OpenFHE Python）

修正後的單輪 Quick-Select 本地過濾，從加密輸入到最後解密之間**完全不解密**：

1. 距離：64 個特徵欄位各自加密，d_j = Σ_f (X_jf − q_f)²，再加上公開的平手偏移 j/(N+1)
2. pivot：公開抽樣 64 筆 → 64×64 兩兩比較（f₃²⁸，兩次迭代 bootstrapping）→ 名次 → 1[名次 = j−1] → p，再加半個間距 p' = p + 0.5/(N+1)
3. 過濾：keep = 1[d ≤ p']（f₃²⁸，兩次迭代 bootstrapping）→ SIMD prefix sum
4. 格號比對：對全部 r = 1…K_out、j = 1…N 計算 1[|idx_j − r| < 0.5]（f₃¹⁶）

成功的定義：5 個真正鄰居都完整、不混雜地落在某一格（權重 > 0.99，混入 < 0.01）。

## 檔案

| 檔案 | 用途 |
|---|---|
| `ckks_fullenc.py` | 主實驗 |
| `sim_qs.py` | 資料、平手處理、f₃、明文模擬（`python3 sim_qs.py` 可單獨跑明文版） |
| `probe_secure.py` | 先測機器撐不撐得住 128-bit 參數：記憶體、bootstrapping 時間與精度 |
| `run_wsl.sh` | 在 WSL 裡一鍵執行 |

## 在 WSL 執行

```bash
cd /mnt/c/Users/cwacwacat/Desktop/ckks/ckks_bitonic/exp/ckks_fullenc
bash run_wsl.sh probe        # 先跑這個，約數分鐘
bash run_wsl.sh secure 3     # 128-bit 安全參數，3 筆查詢
bash run_wsl.sh quick 6      # 不安全的 ring 2^13（重現雲端結果）
```

結果寫在 `out/`。

## 安全參數

- 深度 34（f₃ 一次用 5 層，bootstrapping 本身約用 19 層），scale 59 bits。
- 在這個深度下，OpenFHE 的 `HEStd_128_classic` 要求 **ring 2¹⁷**（2¹⁶ 最多只允許深度約 23–27，bootstrapping 後剩下的層數不夠）。
- `--logslots 15`（32768 格）：每個密文可以放 25 份 idx，K_out = 128 的格號比對只需要 6 個密文。

### 記憶體

ring 2¹⁷ 的 bootstrapping 金鑰很大，預估需要 10–30 GB。**WSL 預設最多只能用主機一半的記憶體**，如果 probe 被砍（Killed），在 Windows 的 `%UserProfile%\.wslconfig` 加入下面內容，然後執行 `wsl --shutdown` 再重開：

```
[wsl2]
memory=28GB
swap=16GB
```

仍然不夠的話，可以先試 `--logslots 13`（8192 格，金鑰比較小，但格號比對要 22 個密文、比較慢）。

## 已知結果（雲端，ring 2¹³ 不安全，2 核心）

- K_out = 128，6/6 筆查詢正確；全部 128 × 1297 個權重和 0/1 最多只差 3×10⁻¹⁴。
- 每筆查詢約 55 分鐘（其中格號比對約 50 分鐘）。
- 程式也在 ring 2¹⁴、8192 格（每個密文放 6 份）上驗證過：誤差同樣是 10⁻¹⁴ 等級。

## 實作注意事項（都已寫進程式）

- **比較輸入不能剛好是 0**：空格、對角線要填 0.5；pivot 加半個間距。否則雜訊會被放大，拖垮整個密文。
- **距離比較要用兩次迭代 bootstrapping**：單次的誤差約 3×10⁻⁶，比最小間距 1.2×10⁻⁸ 大。
- **最後一次 f₃ 之後不要 bootstrapping**：要預留足夠的 level 給後續運算。
