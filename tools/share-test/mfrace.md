# D3DMetal 共用影片貼圖測試

在獨立 Wine prefix 執行。需要裝有 Squark Wine 0085、0086 和 D3DMetal 的 runtime、
Homebrew 的 mingw-w64，以及一段會移動、沒有飽和洋紅色、沒有長時間全黑的 4K SDR 影片。
例如模擬器本機安裝目錄的 `VIDEOS/PressStartVideo-4K.mp4`。測試只讀影片，不啟動模擬器或 Steam。

```sh
tools/share-test/build-mfrace.sh
tools/share-test/run-mfrace.sh "/path/to/PressStartVideo-4K.mp4"
```

Media Foundation 將影片寫進 D3D11 KMT 共用材質，另一條執行緒用 D3D12 連續取樣到
1920×1200 的 RGB10A2 交換鏈，送出前複製到讀回緩衝區。只在讀回端等待自己的 GPU 工作。
逐幀等待影片與畫面兩邊都完成，會掩蓋問題。

測試在第 60、200 幀各加入 3×3 的洋紅區塊，兩次都要剛好讀到 9 個亮洋紅像素。
判準為 10 位元色彩的 min(R,B)−G ≥ 624、R ≥ 780、B ≥ 660、G < 264。
同時要求影片有亮度變化，不能以黑畫面或停格過關。測試輸出的 `bad` 是異常幀數，
`maxPink` 是其中單幀最大的洋紅像素數，不是 FPS。緩衝區回讀包含人工對照點，正常的對照幀不計入錯誤。

執行腳本會先停用修正，再啟用。關閉時必須看到異常，開啟時必須走到新的佇列交接、
正常更新畫面且沒有額外亮洋紅色。若第一輪沒有碰到競態，腳本回傳 3，這輪無法用來判定修正成效。
