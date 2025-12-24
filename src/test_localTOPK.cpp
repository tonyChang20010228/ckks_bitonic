#include <iostream>
#include <vector>
#include <algorithm> // 用於 std::sort
#include <chrono>    // 用於計算時間
#include <random>    // 用於生成隨機資料
#include <cassert>   // 用於驗證

// 為了方便，使用 std namespace，實際專案中請斟酌使用
using namespace std;

// --- 1. Quick Select 實作區塊 ---

// Partition 函式：將陣列分為兩部分，比 Pivot 大的放左邊 (因為我們要找 Top K 大)
int partition(vector<int>& arr, int low, int high) {
    int pivot = arr[high]; // 選擇最後一個元素當基準點
    int i = low - 1;

    for (int j = low; j < high; j++) {
        // 注意：這裡是 >=，因為我們是要找 "最大的" (Descending Order)
        if (arr[j] >= pivot) {
            i++;
            swap(arr[i], arr[j]);
        }
    }
    swap(arr[i + 1], arr[high]);
    return i + 1;
}

// Quick Select 主函式
// 目標：讓 arr[0...k-1] 包含前 k 大的元素 (順序不拘)
void quickSelect(vector<int>& arr, int low, int high, int k_index) {
    if (low < high) {
        int pi = partition(arr, low, high);

        // 如果基準點剛好是我們要的 K 位置，結束
        if (pi == k_index) {
            return;
        }
        // 如果基準點位置小於 K，代表前 K 大還沒找齊，往右邊找
        else if (pi < k_index) {
            quickSelect(arr, pi + 1, high, k_index);
        }
        // 如果基準點位置大於 K，代表範圍太大了，往左邊縮
        else {
            quickSelect(arr, low, pi - 1, k_index);
        }
    }
}

// --- 2. 測試與驗證區塊 ---

void verifyLocalTopK() {
    // 設定參數
    const int DATA_SIZE = 1000000; // 100萬筆資料
    const int K = 1000;            // 取前 1000 大
    
    cout << "--- 開始測試 (資料量: " << DATA_SIZE << ", 取 Top " << K << ") ---" << endl;

    // 產生隨機資料
    vector<int> data(DATA_SIZE);
    random_device rd;
    mt19937 gen(rd());
    uniform_int_distribution<> distrib(0, 10000000);

    for (int i = 0; i < DATA_SIZE; ++i) {
        data[i] = distrib(gen);
    }

    // 複製兩份資料分別給兩種方法使用
    vector<int> data_sort = data;
    vector<int> data_qs = data;

    // --- 方法 A: 標準全域排序 (Sort) ---
    auto start_sort = chrono::high_resolution_clock::now();
    
    // 使用 std::greater 進行降序排序 (大 -> 小)
    sort(data_sort.begin(), data_sort.end(), greater<int>());
    // 取出前 K 個作為標準答案 (Ground Truth)
    vector<int> truth_top_k(data_sort.begin(), data_sort.begin() + K);
    
    auto end_sort = chrono::high_resolution_clock::now();
    chrono::duration<double> duration_sort = end_sort - start_sort;
    cout << "標準排序 (std::sort) 耗時: " << duration_sort.count() << " 秒" << endl;


    // --- 方法 B: Quick Select ---
    auto start_qs = chrono::high_resolution_clock::now();
    
    // 呼叫 Quick Select
    // 注意：我们要找的是 index 為 K-1 的位置，這樣 0~K-1 共有 K 個元素
    quickSelect(data_qs, 0, data_qs.size() - 1, K - 1);
    
    // 取得結果 (前 K 個元素)
    vector<int> result_qs(data_qs.begin(), data_qs.begin() + K);

    auto end_qs = chrono::high_resolution_clock::now();
    chrono::duration<double> duration_qs = end_qs - start_qs;
    cout << "Quick Select 耗時:        " << duration_qs.count() << " 秒" << endl;


    // --- 3. 驗證正確性 ---
    // 因為 Quick Select 出來的 Top K 是無序的，我們需要先排序它才能跟標準答案比對
    sort(result_qs.begin(), result_qs.end(), greater<int>());

    bool is_correct = (result_qs == truth_top_k);

    if (is_correct) {
        cout << "\n✅ 驗證成功！Quick Select 找出的集合正確。" << endl;
        cout << "效能提升倍率: " << duration_sort.count() / duration_qs.count() << "x" << endl;
    } else {
        cout << "\n❌ 驗證失敗。數值不匹配。" << endl;
        cout << "預期 (前5個): ";
        for(int i=0; i<5; i++) cout << truth_top_k[i] << " ";
        cout << "\n實際 (前5個): ";
        for(int i=0; i<5; i++) cout << result_qs[i] << " ";
        cout << endl;
    }
}

int main() {
    verifyLocalTopK();
    return 0;
}