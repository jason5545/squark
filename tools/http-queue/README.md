# Wine HTTP Server API v2 回歸測試

以合成資料測試 [cpprestsdk 2.10 的 HTTP 監聽流程](https://github.com/microsoft/cpprestsdk/blob/v2.10.18/Release/src/http/listener/http_server_httpsys.cpp)。
用本機臨時連接埠，不需要帳號、瀏覽器或外部服務。

在原版 Wine 11.21 上，設定 `HttpServerTimeoutsProperty` 回傳 120。SDK 隨後在錯誤處理中呼叫
`HttpShutdownRequestQueue`，碰到 Wine 的未實作例外。測試遇到第一個錯誤就結束，避免引發當機。
修補位於 [squark-app 的 Wine 0079](https://github.com/jason5545/squark-app/blob/steamac/runtime/patches/wine-11.21-highball/0079-httpapi-shutdown-and-local-listeners.patch)。

## 執行

以 x64 MinGW-w64 編譯測試程式。在已編入 0079 的完整 ARM64EC runtime 上，可使用專案的測試腳本。
請以測試環境的絕對路徑設定 `RUNTIME` 和 `WORK`，使用新建、可丟棄的 prefix。

```sh
mkdir -p "$WORK"
x86_64-w64-mingw32-gcc -std=c11 -O2 -Wall -Wextra -Werror \
  -o "$WORK/httpqueue.exe" tools/http-queue/httpqueue.c -lhttpapi -lws2_32
TMO=30 HADRON_MAC_BACKGROUND=1 tools/hadron/run.sh \
  "$RUNTIME" "$WORK/pfx" "$WORK/result" "$WORK/httpqueue.exe"
grep '^exit=0 ' "$WORK/result/run.txt"
grep '^PASS ' "$WORK/result/stdout.txt"
```

每輪先在另一條執行緒同步接收，再登記網址、設定逾時和繫結佇列。用小緩衝區取得要求編號後，
非同步讀完查詢字串並送回回應。第二次連線測取消個別要求。最後檢查關閉網址群組、停止佇列、
另一個佇列不受影響、停止後拒絕新接收，以及重複停止。八輪交替用 `localhost` 與 `127.0.0.1`，
應有 8 次回應、8 次取消個別要求、24 次執行緒集區完成通知及 16 次取消等待中的接收。
`HttpServerTimeoutsProperty` 目前接受合法長度，沒有實作逐群組計時。

## 單一 prefix 的建置

若共用 runtime 尚未更新，將 llvm-mingw 的 `bin` 放在 PATH 前端，指定已套 0079 的 Wine 建置目錄
與空白輸出目錄。另需 Python 3、Make 和 x64 MinGW-w64。

```sh
tools/http-queue/build.sh "$WINE_BUILD" "$WORK/out"
```

這個步驟只產生檔案。輸出的 `httpapi.dll` 使用原連結規則，省去 Wine 內建標記，用於指定
`native,builtin` 的單一 prefix。`sqhttp.sys` 保留 Wine 內建標記並另取檔名，
讓 Wine 的 HTTP 服務能在同一個 prefix 指定它。這是 Wine 的使用者空間元件，無須安裝 macOS 核心延伸。
兩個檔案使用相同版本的 IOCTL，必須成對使用。正式編完整 runtime 時照原本流程即可。
