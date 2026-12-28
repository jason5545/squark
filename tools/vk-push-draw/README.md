# Wine Vulkan 同步呼叫的 CPU 測試

在 Apple Silicon Mac 執行 `./tools/vk-push-draw/run.sh`。使用 Squark 的 Wine 11.21 建置樹、已套用 0080 的 runner、vkd3d-proton 0007 原始碼和 LLVM MinGW。可用 `WINE_TREE`、`RUNNER`、`VKD3D_SRC`、`VK_HEADERS` 和 `EC_CC` 指定位置。

測試用的 `mock.so` 只替換拋棄式 runner 的 Wine Vulkan Unix 函式庫。它沿用正常的 Wine 轉接程式碼，在測試專用的初始化流程中建立 CPU 記錄器。不要安裝到日用環境。測試程式不建立 Vulkan 或 Metal 裝置。

- `test-gates.py` 從 vkd3d 取出實際的索引繪製、開始繪製階段、更新描述元及合併判斷，模擬其他狀態。一般版和 profiling 版各檢查 2,048 種情況，包含切換管線造成繪製階段結束、查詢、間接替代、沒有偏移要送等。
- `bench.c` 在 ARM64EC 呼叫正式的 Wine PE DLL，經 Unix 端記錄兩個命令緩衝區的呼叫順序、參數與內容。驗證時比對雜湊、筆數及實際合併次數。計時時關閉內容檢查，兩組都保留計數。每輪 25 萬筆，交錯 20 對，用 QueryPerformanceCounter 計時。
- `compare.py` 報告每筆經過的奈秒數。`pair` 直接比較兩次 Wine 呼叫與一次合併呼叫。`route` 再加入 vkd3d 取出的資源表更新、索引繪製及 FPCR 處理，其他繪製狀態由測試程式提供。`clean` 是沒有偏移要送的對照。前兩項都要求開啟時中位數較低且過半數的配對較快。
