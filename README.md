# Squark：MSFS 2024 在 Apple Silicon Mac 上

**正體中文** | [English](README.en.md)

讓 Microsoft Flight Simulator 2024（Steam 版）在 Apple Silicon Mac 上跑起來的修正與工具。app 是我們從 [Hadron](https://github.com/nheisterkamp/Hadron) fork 出來的 Squark（[`jason5545/squark-app`](https://github.com/jason5545/squark-app)；Hadron 是 [NotProton](https://github.com/NotProtonNot/NotProton) 的 fork，macOS 原生 Steam 的 Steam Play，自己從原始碼編 arm64 Wine runtime），arm64 引擎換成 [Highball](https://github.com/gauthierpiarrette/highball-engine) 為 MSFS 調過的那套，再加上我們自己的 D3D12 圖形層（vkd3d-proton＋DXVK 編成 ARM64EC，跑在 KosmicKrisp 上）。

全部從開放原始碼編，模擬器檔案不動。

名字是 squawk（應答機代碼）加 quark（夸克，組成 hadron 的粒子）；squark 也是超對稱理論裡夸克的夥伴粒子。這個 repo 11/3 從 `msfs2024-notproton` 改名；11/3 中午之前走的是 NotProton（CrossOver 27 Preview 的 Wine）路線，那段的 patch 和工具留在這裡當紀錄。11/4 起，fork 出來的 app 也改叫 Squark：跟上游 Hadron 差太多了，名字分開才不會混淆。

## 現況（2026/11/4）

- NotProton 路線（到 11/3 中午）：從開機走到 Xbox 自動登入、世界地圖，按「開始飛行」進到機場，駕駛艙畫面正常，停在跑道上約 16 FPS。還沒起飛。
- 換到 Hadron 之後：runtime 編好、整套回歸測試過了（Hadron 自己的 `check-runtime.sh` 8 項、Highball 的 x64 忠實度測試數字跟它的 README 一致、我們的除錯暫存器／例外／SMC／TSO／憑證／DPAPI 測試、D3D12 與 D3D11↔D3D12 共用貼圖在 KosmicKrisp 上逐像素一致），Steam 也接上了。
- 11/3 下午第一次用 Hadron 開模擬器：Xbox 自動登入，載入畫面沒有條紋，開模擬器到標題畫面約 9 分鐘。Free Flight 選 A330-200、桃園 RCTP 05R，按「開始飛行」不到兩分鐘進到駕駛艙，畫面正常、儀表在走，停在跑道上約 30 FPS（主選單約 60 FPS）。從主選單 Quit to Desktop 正常結束。整輪都是背景模式，見下面「背景模式」。
- 11/4 第一架官網版外掛：TFDi MD-11（Install Manager 是 WPF 程式）。它在 Wine 裡一勾模擬器就卡死，原因是 winemac 的主執行緒在更新 OpenGL 時排隊等它自己，上游 Wine 也還沒修，我們加了 Wine patch 0060 修掉。之後用 Wine 內建的 Wine Mono 就能裝完，不用另外裝 .NET Framework。MD-11F 在台北松山 RCSS 進得了駕駛艙，PFD、ND、EICAS、MCDU 都正常，停在跑道上約 15 FPS（同一台機器 A330 約 30 FPS）。
- 11/4 下午：fork 出來的 app 改名 Squark（app 名稱、資料夾、Steam 裡的工具名稱），GitHub 是 [`jason5545/squark-app`](https://github.com/jason5545/squark-app)。FEX patch 0035–0038（FBW A380 基準快 5.5%）裝進模擬器用的 runtime 和 prefix，MD-11 在模擬器裡的 FPS 還沒量。
- 11/4 傍晚：把 MD-11 的 WASM 拿到模擬器外面、用錄好的快照回放量 FEX。原本量到的「FEX 是原生的 3.1 倍」大半來自測試程式本身：wasm2c 編 Windows 版時每次函式呼叫都用 TLS 數呼叫深度（Mac 版沒有），MD-11 每幀約 84 萬次呼叫，這個計數器在 FEX 上變成一條串在記憶體上的相依鏈。不數深度的版本 FEX 只是原生的 1.41 倍（週期），比 A380 基準的 1.8 倍還低。MSFS 自己怎麼編 WASM 不知道（模擬器檔案不拆）。新的 FEX patch 0039 在 MD-11 回放上再省 6% 週期，16:4x 裝進模擬器用的 runtime 和 prefix，模擬器裡還沒量。
- 11/5 午休：MSFS 的 HTML／JS 儀表跑在 Coherent GT 的 JavaScriptCore 上，之前啟動選項帶 `JSC_useJIT=false`，JS 只走直譯器。開 JIT 時 FEX 偶爾會跑到 JSC 改寫前的舊翻譯而崩潰，修法是區塊失效時把入口改成交回 dispatcher（FEX patch 0040）。裝上修法、拿掉 `JSC_useJIT=false` 後，FBW A380X 停在 RCSS 28 駕駛艙從 21 FPS 變成 36–38 FPS，停了約 3 分鐘沒崩潰。一幀從 48 ms 降到 27 ms。下午驗收時發現午休那版在「另一條執行緒一直往程式碼旁邊寫資料」時會一直重新翻譯（Highball 的 `smcretire` 那段從 1 秒變 89 秒），改成「剛編好的區塊這一次直接進去」後回到原本的速度，14:1x 換進模擬器；回歸測試 25 項、`leatest`、`fault-test`、A380X 和 MD-11 的雜湊、24 個 JS 儀表的輸出都跟 0039 相同。
- 11/5 晚上：量測局那一幕（A380X、RCSS、medium、夜間）GPU 每幀 30.9 ms、約 85–90% 忙，卡在 GPU。查到 KosmicKrisp 兩個多花的地方，都用自己寫的 D3D12 小程式離線量過（`tools/gpu-bench/`）：constant buffer 的越界檢查把每個 vec4 讀取拆成 4 個帶條件的讀取（`patches/kk/0012`，固定位移 22.0 → 17.0 ms），RGBA8 這類 render target 因為「可轉格式」的旗標被關掉無損壓縮（`patches/kk/0013` 加 vkd3d-proton 的開關，G-buffer pass 2.83 → 1.69 ms）。20:1x 換進模擬器用的 runtime，啟動選項加了開關，模擬器裡還沒量。
- 11/6 早上：飛行中不是 GPU 牆，GPU 只忙約四成（25.57 的 trace）。兩項離線查過、改過：vkd3d-proton 的 staggered submissions 在只有一個 queue family 的 KosmicKrisp 上約七成五時間開著，關掉後雙 queue 的小提交快 8–16%，啟動選項加了 `VKD3D_CONFIG=no_staggered_submit`；command buffer 裡兩個小 encoder 之間約 100 µs 的停頓是 timestamp 的 counter heap resolve，`patches/kk/0014` 把它延到 command buffer 結尾（小程式每對 54.6 → 29.0 µs），09:0x 換進模擬器用的 runtime。模擬器裡這兩項推定只省幾 %，還沒量；最大的一塊是 command buffer 之間每幀約 11 ms 的空檔，正在查。
- 11/7 下午：跑道頭 HUD 寫「Limited by MainThread」（34 FPS，主執行緒 30.4 ms、GPU 17.6 ms）。Time Profiler 看到 KosmicKrisp 每幀把 command list 用的上傳 BO 毀掉再建（command pool 只留 32 個空閒的，模擬器每幀約 129 個 list），三條執行緒每幀合計約 6 ms；`patches/kk/0015` 改成留住上一輪用到的數量，小程式 128 個 list 時錄製 5.78 → 3.55 ms、程序 CPU 18.1 → 13.9 ms／幀。指揮官 14:3x 換進模擬器用的 runtime。主執行緒另有約一成 CPU 在 `NtReleaseSemaphore`／`NtResetEvent` 跟 wineserver 來回：Jason 14:3x 同意搬 msync、預設開，Wine 0064–0068，harness 的 fiber 模組主執行緒每幀 release 5.05 → 0.29 ms、worker 10.9 → 0.43 ms、幀 29.3 → 24.9 ms，worker 從 release 到開始做的時間變長（145 → 344 µs），後來查出是排隊不是叫醒慢：主執行緒一下子把整批 job 丟出去，worker 來不及接（紀錄 25.73）。指揮官 15:4x 換進模擬器用的 runtime（紀錄 25.72）。Wine 0069 讓 release 一個名額只叫醒一條 worker，不再全部叫醒（harness 的 sync 模組程序 CPU 每幀 −6％、幀 −3％），17:3x 換進模擬器用的 runtime（紀錄 25.73）。
- 11/8 凌晨：x64 程式每呼叫一次原生 ARM64EC 函式，FEX 出去時寫一次 FPCR、回來再寫一次，Apple 核心上每次寫都要等前面的指令做完。模擬器主執行緒約 14% 的時間就停在這兩條指令後面（紀錄 25.70 的剖析重算）；駕駛艙裡整個程序每秒約 910 萬次這種呼叫（FEX 0042 統計）。FEX 0043 對不受 FPCR 影響的函式不切換，名單在編 runtime 時由 `fpcrscan.py` 從同一次編的 Wine DLL 檢查產生（沒有浮點運算、不寫 FPCR、沒有追不到的間接呼叫），Wine 0070 在系統呼叫、除錯輸出這些檢查不到的地方把位元清掉。`GetLastError` 每次 26.3 → 4.7 ns、臨界區段進出 59.8 → 13.6 ns；名單涵蓋模擬器駕駛艙裡 54% 的這類呼叫、主執行緒的 72%。11/8 00:2x 換進模擬器用的 runtime。兩局背景對照（同樣 RCTP 05R）：主執行緒花在這兩次寫入的時間 15.3% → 5.9%，FPS 都在 48 上下沒變，那個場景卡在別處（紀錄 25.77）。
- 11/8 早上：背景開的模擬器（Wine 0056 把視窗放到桌面底下）約 20 秒後被 macOS 當成沒人看得到的 app，所有執行緒壓到 utility QoS（`ps -M` 的 20T）。Wine 0071 讓背景模式的 activity 多帶 latency-critical，執行緒留在 46／37／31，照樣允許閒置睡眠，06:4x 換進模擬器用的 runtime（紀錄 25.78）。接著把 FEX 0043 的名單擴到 vkd3d-proton：駕駛艙裡約 34% 的 x64 → 原生呼叫進 d3d12core，前三名是 `CopyDescriptorsSimple`、`CreateConstantBufferView`、`SetGraphicsRootDescriptorTable`。`patches/vkd3d-proton/0004` 讓 Vulkan 呼叫和除錯輸出先把 FEX 的位元清掉，`fpcrscan.py` 認得 descriptor copy template 的固定目標，d3d12core 多 365 個函式，估計名單從 54% 涵蓋到約 88% 的這類呼叫。d3dbench（x64 在 FEX 上）：每個 draw 536 → 465 ns，`GetGPUVirtualAddress` 省約 18 ns；`CopyDescriptorsSimple` 在小程式裡沒變（58.7 → 57.2 ns）。模擬器錄檔重播 30 幀逐像素相同。07:0x 換進模擬器用的 runtime。模擬器裡三局背景（RCTP 05R、白天，新、舊、新）：0071 之後執行緒留在 31T 為主；Render Thread 和 job worker 卡在 `ExitFunctionEC` 的時間約減半（4.5 → 2.0–2.2%、5.0–6.9 → 2.9–4.2%），兩局新版一致。FPS 新版讀數比較高，但對照局和第三局機器上都有別的負載，這次不算數（紀錄 25.79、25.80）。
- 11/15：換個角度量。同一份 x64 測試程式分別跑在 FEX、Rosetta 2、原生 arm64 上（42 種程式碼形狀），只比時間和回傳值。純程式碼的 32 種形狀，FEX 對 Rosetta 的中位數是 1.00 倍：呼叫返回、旗標、純量與 packed 浮點都在一成內，FEX 落後的只有大範圍程式碼（4,096 個函式輪流呼叫，1.37–1.39 倍）、SSE2 整數（1.81 倍）和 AVX。差很多的是「從 x64 呼叫 Wine 的原生函式」，從這裡找到兩件事。一、Highball 的 Wine patch 0051 把 kernel32 的 792 個 `-import` 匯出改成 x64 入口，Wine 的原生 DLL（ucrtbase 的 `free` 和每執行緒資料、vkd3d-proton、DXVK）呼叫它們時 `arm64x_check_call` 認不得這個形狀，每次都繞進 FEX 再出來：`TlsGetValue` 75 ns、`HeapAlloc`＋`HeapFree` 100 ns。Wine 0072 讓它直接認得，降到 3 ns 和 17.5 ns；模擬器 D3D12 幀的重播每幀 81.4 → 79.0 ms。二、主執行緒剩下的 FPCR 切換幾乎都是數學函式（`cos`、`atan2`、`fmod`、`powf`、`acos`…，駕駛艙裡每秒約 23 萬次）。它們的運算是純量指令，帶著 FEX 的 FPCR 跑結果一樣，條件是沒有東西去看純量指令寫過的暫存器高位；`fpcrscan.py` 多了這項檢查，FEX 0044 對通過的函式不切換（`cos` 每次 30.4 → 6.9 ns、`powf` 41.7 → 7.6 ns）。數值比對（每個函式餵特殊值、兩種符號的 NaN、所有指數）抓到一個推論漏掉的地方：那個模式下 `fabs`／`fneg` 不動 NaN，編譯器用「全 1 取負」做的遮罩會壞，`log`、`cbrt`、`_copysign`、`hypot` 的結果不同；所以只收比對完全相同的 43 個函式。兩項離線驗過，07:4x 重編後換進模擬器用的 runtime，Squark app 也重編重裝（紀錄 25.81）。
- 11/15 上午：接著查「大範圍程式碼」。原因量出來了：FEX 的翻譯碼太大，處理器來不及把指令送進來。65,536 個小函式輪流呼叫時每次 12.9 ns（16 個函式時 2.2 ns），Instruments 的 CPU Counters 顯示 94% 的管線容量卡在取指令，其中四分之三是指令快取延遲，iTLB 是 0。每次呼叫攤到 409 位元組的翻譯碼，會跑的只有 182：其餘是每個入口一份的失效出口（我們自己的 FEX 0040 加的，每次呼叫 104 位元組）、每個呼叫點的連結 thunk、每個區塊的 header 和 tail。先做兩步：返回路徑在預測命中時直接 `ret`，不再跳過中間的查表（FEX 0045）；失效出口搬到區塊外面的專用區（FEX 0046）。同一個測試 4,096 個函式 3.11 → 2.47 ns、16,384 個 4.72 → 3.88 ns、65,536 個 12.91 → 9.41 ns，結果值相同；程式碼緩衝區裡會執行的頁從 25.6 MB 降到 19.8 MB。09:3x 裝進模擬器用的 runtime。模擬器裡有多少時間卡在取指令還沒量（紀錄 25.82）。
- 11/16：A380X 進駕駛艙的頭一兩分鐘 FPS 在三四十和個位數之間來回。主執行緒在等 Coherent 跑儀表 JavaScript 的那條執行緒，那條執行緒大半時間在 FEX 翻譯 JavaScriptCore 的 JIT 產生的碼（紀錄 25.83）。在模擬器外面重現、量到原因：JIT 碼裡每個 call 的返回點、每個從外面跳回函式中間的位址都是進入點，FEX 從每一個都往後翻到 5,000 條指令為止，同一段碼平均翻了 59 次；單元太大，一次寫入錯誤就丟掉一大片，128 MB 的程式碼快取還被塞滿清空了 10 次。FEX 0047 讓 JIT 池的單元碰到已經翻好的進入點就停、接過去（返回點被接過去的 call 照樣有返回預測）。最重的 SystemsHost 冷啟動前 300 幀 25–30 秒 → 1.6 秒，最長一幀 6 秒多 → 0.35 秒，翻的指令 7,800 萬 → 133 萬條。11/16 14:55 起就在模擬器用的 runtime 裡。11/23 在 harness 量了穩定後的代價：24 個儀表每幀的中位數加總慢 7%（3.64 → 3.88 ms，機器忙），以模擬器一幀 25 ms 算多約 0.25 ms，冷啟動 23 個儀表 300 幀 42.5 → 14.9 秒，所以留著（紀錄 25.87）。`SQUARK_FEX_JITPOOL_JOIN=0` 關掉。
- 11/17：KosmicKrisp 的底座從 fxgl/steamac v1.9.7 升到 v1.9.14（上游多了 17 個 patch，0078–0098），我們的 15 個 patch 重新接上去，另加兩個。對這台 M5 Max 最要緊的是上游 0079：sparse 的深度貼圖帶著 ShaderWrite 時，render pass 寫進去的深度整個不見（Apple10 的硬體問題）。裝著的舊版在上游的重現測試裡 4 項 D32 sparse 深度全錯（16,384 個像素讀回 0），新版全對。其他拿到的：超過約 100 萬個物件的 compute shader 不再崩潰（0080）、巢狀超過 Metal 256 層括號上限的 shader 編得過（0090）、幾種不合法的呼叫不再讓裝置掛掉（0091、0092、0094）。上游新加的診斷有兩處預設就開，照 0005 的規矩關回去（render pass 的形狀紀錄、每條執行緒前 64 次 resolve 的紀錄，後者是新的 0016）。0090 把 NIR 暫存器的宣告挪到函式最前面，意思沒變，但 Metal 編出來的捨入不同，模擬器 30 幀的錄檔重播每幀都差一點（最多 10/255、2.9% 的像素）；新的 0017 把宣告排回原位，4,224 個 shader 的 MSL 文字和 30 幀的像素都跟舊版相同。驗收：上游重現測試 900 項 OK（`build-kk.sh repro`）、d3d12test、vktest、ROV、共用貼圖三種模式；錄檔重播每幀 78–80 ms、每幀 128 個 command list 的錄製 3.0 ms，都跟舊版在誤差內。09:1x 裝進模擬器用的 runtime，還沒在模擬器裡跑過。還原：`~/GitHub/msfs-src/backup/pre-kk1914-1117/restore.sh`（紀錄 25.85）。
- 12/23：把模擬器駕駛艙的舊剖析重新拆一次，不開模擬器。主執行緒每秒叫 5,500 次 `ReleaseSemaphore` 分工作給 17 條 worker，多半一次只放 2 個名額，但 msync 每次都把睡著的全部叫醒：17 條都在睡時一次 31 µs，合計佔主執行緒 13% 的時間，worker 也有 18% 的 CPU 花在白醒。Wine 0075 讓物件記得有幾條在睡，放幾個叫幾條，沒人睡就不進核心。拿模擬器錄到的時序重播：每次 15.6 → 7.8 µs，程序 CPU 少 8%。另外 FEX 的程式碼緩衝區改用 macOS 的 `MAP_JIT`（Highball 的現成開關 `HB_FEX_MAPJIT=1`，加上他們後來補的 FEX 0034），翻譯一段碼不再吃兩次 page fault：A380X 24 個儀表冷啟動前 300 幀 7.8 → 4.7 秒，載入 20.8 → 14.7 秒。同一天也找到 JS 儀表偶爾整個卡死的原因：JavaScript 引擎一次保留 1 GB 的 JIT 記憶體，FEX 把還沒配置的部分也當成可執行，翻譯時多看一眼就出錯，錯誤處理再去等翻譯自己拿著的鎖。FEX 0050（上游 `ba800514b`）讓只保留的記憶體不算數；`tools/decode-end` 的測試從每次必卡變成全過，儀表連續載入 176 次沒再卡（之前約每 80 次一次）。12/23 中午裝進模擬器用的 runtime，在模擬器裡量了一局：主執行緒每幀叫醒 worker 的成本 3.56 → 2.1 ms；進駕駛艙的前 80 秒 7.4 → 26 FPS（跟 11/16 比，包含當天稍晚才裝的 FEX 0047）；穩定段沒變快，38.0 → 35.4 FPS，模擬器這段時間也更新到 1.9.37，每幀要畫的東西多了。剩下每次 3.3＋1.4 秒的停頓，是 FEX 把 JavaScript 引擎剛產生的大函式從每個 inline cache 的返回點各重翻一次（紀錄 25.89–25.92）。下午離線重現並修好（FEX 0051、0052）：`tools/jit-forward` 的 354 KB 函式第一次執行 3.25 秒 → 0.075 秒，穩定後不變慢。寫多執行緒的壓力測試時，另外找到我們這套 FEX 裡原有的競態：四條執行緒跑、一條改寫同一段碼，九成九的執行會讀到舊碼；FEX 0053 之後 1.13 億次 0 次。12/23 下午裝進模擬器用的 runtime，還沒在模擬器裡量（紀錄 25.93）。
- 11/7：模擬器換到 Wine 11.21（`wine-11.21-highball`）。上游 11.21 修掉了沒接手把的 XInput slot 每次都重新列舉裝置的問題，`XInputGetState` 每次從 0.55–0.6 ms 降到 20 µs。Highball 的 patch 從 11.18 搬過來，回歸測試、共享貼圖、錄檔重播都跟 11.18 一樣。Squark app 同時加了繁體中文介面，圖示改成不綁飛行的手把按鍵。

![TFDi MD-11F 在 RCSS 跑道頭的駕駛艙，PFD、ND、EICAS、MCDU 都有畫面](docs/img/md11-rcss-cockpit.jpg)

![FBW A380X 在 RCSS 28 跑道頭的駕駛艙，JS 開 JIT 後 37 FPS](docs/img/a380x-rcss-cockpit-jsjit.jpg)

## 環境

| 項目 | 版本 |
|---|---|
| Mac | M5 Max（40 核 GPU）、128 GB、macOS 27.2 |
| Squark（app） | [`jason5545/squark-app`](https://github.com/jason5545/squark-app) 分支 `steamac`：Hadron 上游 `87c4265` 加我們的改動，11/4 從 Hadron 改名。Squark 1.0.3，Sparkle 自動更新關掉 |
| Wine runtime | `wine-11.21-highball`（11/7 起）：WineHQ 11.21，加 Hadron 的 patch 0001–0003、0005，Highball `patches-arm64` 0018–0052（highball-engine `2eedc50`，從 11.18 搬過來，0031、0036、0045 配合 11.21 改寫），我們的 0004、0053–0063，msync（0064 marzent 的 CrossOver 版、0065 Highball 的修正，0066–0069 我們的），0070（配合 FEX 0043 的 FPCR 清除）、0071（背景模式不被 macOS 壓成低優先）；0072（原生碼呼叫 kernel32 的 x64 入口不再繞進 FEX）、0073（配合 FEX 0044）11/15 裝進去；runtime 帶 Homebrew 的 sdl2-compat 和我們編的 SDL3（Homebrew 同版本加 `patches/sdl`，列舉時只打開手把），winebus 走 SDL（照 Highball）。之前的 `wine-11.18-fex` 留著可以退回 |
| FEX | FEX-2610 加 Highball `fex/patches` 0001–0033，unix 端是 Highball 的 `fexunixlib_darwin.cpp`（每條執行緒都開硬體 TSO）。我們的 0035–0038（以 FBW A380 基準最佳化，說明在 fork 的 `runtime/fex/highball/README.md`）11/4 裝進模擬器用的 runtime 和模擬器 prefix；0037 由 MSFS 配方對 `\wasm\msfs2024\` 開；0039（入口不再存區塊 header，MD-11 回放 −6% 週期）11/4 傍晚也裝進去了；0040（區塊失效時入口改成交回 dispatcher，修掉 JSC 開 JIT 時偶爾跑到改寫前的翻譯而崩潰，`SQUARK_FEX_STALE_EXIT=0` 關掉）11/5 裝進去；0041（JIT 引擎的碼池不受 `HB_FEX_SMC_HOT_MAXINST` 限制）；0042（`SQUARK_FEX_EC_STATS` 統計 x64 呼叫了哪些原生函式）、0043（檢查過的原生函式呼叫時不切換 FPCR，`SQUARK_FEX_FPCR_TABLE=0` 關掉名單）11/8 裝進去；0044（C 執行階段的純量數學函式也不切換，`SQUARK_FEX_FPCR_SCALAR=0` 關掉這一類）11/15 裝進去；0045（返回時預測命中直接 `ret`，查表移到區塊的程式碼後面，`SQUARK_FEX_RET_LOOKUP_INLINE=1` 改回去）、0046（0040 的失效出口搬到區塊外面的專用區，`SQUARK_FEX_STALE_EXIT_INLINE=1` 改回去）11/15 09:3x 裝進去 |
| 圖形 | KosmicKrisp（Mesa `ce576c29ed` 加 fxgl/steamac v1.9.14 的 0001–0098，再加 [`patches/kk/`](patches/kk/)；11/17 從 v1.9.7 升上來）；vkd3d-proton `21a49c97`（v3.0b）、DXVK `3cb664e1`（v2.6.2-23）加 [`patches/vkd3d-proton/`](patches/vkd3d-proton/)、[`patches/dxvk/`](patches/dxvk/)，編成 ARM64EC |
| 其他 | GStreamer 1.28.7（官方 framework，用 Highball 的腳本精簡；沒有它開始畫面會一直黑） |
| MSFS 2024 | Steam AppID 2537590，1.9.21.0 |

Wine runtime 的 patch、編法和 Hadron 本身的改動都在 fork 裡（`runtime/patches/wine-11.21-highball/`，11.18 那份是 `wine-11.18-fex/`；`runtime/fex/highball/`、`runtime/gstreamer/`、`runtime/build-wine.sh`、`dylib/feats/compat_run.sh`）。Highball 的檔案原樣搬過去、不改原檔，要修就加新編號的 patch。這個 repo 的 `tools/hadron/build-runtime.sh` 呼叫 fork 的 `build-wine.sh`，把 KosmicKrisp 和 ARM64EC 的 vkd3d-proton、DXVK 一起帶進 runtime。

Wine 的 loader 是 runtime 裡的 `Wine.app`，要有 Cross-architecture Compatibility Framework 權限才能在 arm64 上跑 x86 程式碼：Apple Developer 網站上建一個勾了這項的 App ID，`xcodebuild -allowProvisioningUpdates` 就會產生描述檔（Xcode 不會替這項權限自己註冊 App ID）。

## 我們的 Wine patch（fork 的 `runtime/patches/wine-11.21-highball/`，`wine-11.18-fex/` 同號）

| patch | 內容 |
|---|---|
| 0004 | aarch64 loader 的連結參數（PAGEZERO、image base、x86_64 版面）和從 `Wine.app` 找 `ntdll.so`。Hadron 原本的 0004 其餘部分 Highball 都有，而且更完整 |
| 0053 | Highball 0030 的 `dlopen_host_lib` 加轉型，讓 `wine/unixlib.h` 也能當 C++ 編（lsteamclient 的 unix 端） |
| 0054 | `HADRON_WINE_USER` 指定 Windows 使用者名稱。Wine 的 DPAPI 把使用者名稱混進金鑰，CrossOver 時代以 `crossover` 加密的資料（Xbox 登入）要同一個名字才解得開；NotProton 留下的 prefix 由 `compat_run.sh` 自動設 |
| 0055 | `HADRON_VK_HOST_SHARING=1` 不給程式 `VK_KHR_external_memory_win32`。Highball 0036 透過 Metal 物件提供它，我們的 DXVK／vkd3d-proton 看到它就不走驗證過的宿主記憶體共用，D3D11↔D3D12 共用貼圖會失敗；選我們的圖形層時自動設 |
| 0056 | `HADRON_MAC_BACKGROUND=1` 背景模式，給自動化測試用：視窗放在桌面圖層底下（畫面上看不到，但照常畫、截得到）、永遠不搶前景、不動主機游標和解析度、不經 macOS 輸入法，輸入只從 Wine 內部送 |
| 0057 | crypt32 `PFXImportCertStore` 只把私鑰掛給公鑰相符的那張憑證。Wine 原本掛給 PFX 裡每一張，.NET 刪掉不要的憑證時連共用的金鑰容器一起刪，留下的伺服器憑證就沒有私鑰（MSFS Map Enhancement 的本機 HTTPS 伺服器踩到）。上游還沒修 |
| 0058 | schannel 找伺服器憑證的 CAPI 私鑰時，HKCU 找不到再找 HKLM（.NET 的 `MachineKeySet`） |
| 0059 | `SQUARK_FAKEPAD=<FIFO 路徑>`（或 prefix 裡有 `squark-fakepad` 這個 FIFO）時，winebus 的 SDL 匯流排多掛一支模擬手把（045e:02fd），從 FIFO 讀文字指令。沒有實體手把時測試輸入、背景操作用 |
| 0060 | winemac 的 `OnMainThread` 在主執行緒上就直接執行。主執行緒在 `viewWillDraw` 更新 OpenGL context 時排隊等自己，整個程式卡死（TFDi MD-11 的 Install Manager，WPF 走 d3d9→wined3d OpenGL）。上游 master 還是一樣 |
| 0061 | 執行中才打開的等待紀錄器：prefix 裡有 `squark-waitlog` 時，寫一個 `ctl` 檔就記下幾秒內每條執行緒的等待（wineserver 的等待和叫醒它的執行緒、critical section、SRW lock、condition variable、WaitOnAddress、sleep、yield），時間到才寫出來。關著時每次等待只多一次讀取 |
| 0062 | thread pool 的 timer queue 執行緒在沒有相對 timer 時一直等，不再空轉。修前模擬器 10 秒等了 22.7 萬次，吃掉三分之一個核心，wineserver 另外再陪一份 |
| 0063 | `WINEDEBUG=+tptimer` 記下 thread pool timer 的設定和 timer queue 執行緒每秒跑幾輪，平常關著 |
| 0064 | msync（CrossOver 的程序內同步，marzent/winecx `ff-wine-11.17` 的 `94044df0`，搬到 11.21）：event、semaphore、mutex 放在跟 wineserver 共用的記憶體，等待用 Mach semaphore／ulock，`SetEvent`、`ReleaseSemaphore` 和等它們都不再經過 wineserver |
| 0065 | Highball 的 msync 0014 原樣：多物件等待提早回傳時撤銷註冊，不然 wineserver 會一直長到記憶體用完 |
| 0066 | msync 預設開，`WINEMSYNC=0` 才關（啟動選項寫 `WINEMSYNC=0 %command%`，`compat_run.sh` 會傳給模擬器） |
| 0067 | 等待紀錄（0061）在 msync 底下照樣記，標 `WAITLOG_F_INPROC`，沒有叫醒者 |
| 0068 | msync 的兩個 mutex 錯誤：`NtReleaseMutant` 回傳的前一個狀態、handle 都關掉後擁有者死掉時等待者要拿到 `WAIT_ABANDONED`（Wine 自己的測試抓到的） |
| 0069 | msync 的 `ReleaseSemaphore(1)`、auto-reset `SetEvent`、`ReleaseMutex` 只叫醒一條等待者，不再全部叫醒（release 2 個以上照舊全部叫醒）；WaitAll 醒來沒拿走時把喚醒傳給下一條，`tooslow` 放回去時也叫一條。`SQUARK_MSYNC_WAKE_ALL=1` 退回 |
| 0070 | 配合 FEX 0043：syscall 和 unix call 分派進 unix 端前清掉 FEX 留在 FPCR 的 JIT 位元（AH、NEP、trap enable），unix call 分派返回時放回去；ntdll 的除錯輸出入口和 ARM64EC 的 syscall 包裝一進來就清掉 |
| 0071 | 背景模式（0056）的視窗都在桌面底下，macOS 把程式當成沒人看得到的 app，開始後約 20 秒把所有執行緒壓到 utility QoS（`ps -M` 的 20T）。背景模式的 activity 多帶 `NSActivityLatencyCritical`，執行緒留在 46／37／31，照樣允許閒置睡眠 |
| 0072 | 0051 給 kernel32 的 `-import` 匯出的 x64 入口（hotpatch 開頭加 `jmp *__imp_名稱(%rip)`），`arm64x_check_call` 原本認不得，ARM64EC 的程式碼每次呼叫都走 exit thunk 進 FEX 再出來。現在開頭沒被改過就直接接到匯入表格子裡的位址；x64 掛勾改過的照舊進 FEX |
| 0073 | 配合 FEX 0044：msvcrt 的 `math_error`（數學函式的錯誤路徑，會呼叫程式的 matherr 處理函式）一進來先清掉 FEX 留在 FPCR 的 JIT 位元 |

## 圖形與啟動選項

模擬器的 Squark 面板「圖形」選「vkd3d-proton + KosmicKrisp」（`HADRON_GRAPHICS=vkd3d`）：覆蓋層 `lib/graphics/vkd3d`＋`lib/graphics/dxvk` 排在 Wine 自己的 DLL 前面，Vulkan 走 KosmicKrisp，並設 `VKD3D_FEATURE_LEVEL=12_1`、`VKD3D_SHADER_MODEL=6_7`、`DXVK_CONFIG`。只有 arm64（FEX）runtime 有這個選項。MSFS 現在的 Steam 啟動選項還是 NotProton 時期的寫法，`compat_run.sh` 會對應成 `HADRON_*` 的名稱（改名成 Squark 之後，這些變數名稱照舊）：

```
VKD3D_SQUARK_RT_NOCAST=1 VKD3D_CONFIG=no_staggered_submit CX_GRAPHICS_BACKEND=vkd3d %command%
```

`VKD3D_SQUARK_RT_NOCAST=1`（11/5 20:16 起）：vkd3d-proton 不是 TYPELESS、不是 UAV 的 render target 格式清單只留自己和 sRGB 雙胞胎，配合 KosmicKrisp `patches/kk/0013`，RGBA8、RGB10A2 這類 RT 拿回 Apple 的無損壓縮（見 `patches/README.md`）。模擬器如果真的把這種 RT 轉成 UINT 之類的格式來讀，Wine log 會有 `kk: view as …`，那時畫面可能不對，把這個變數拿掉就回到原本的行為。

`VKD3D_CONFIG=no_staggered_submit`（11/6 07:34 起）：KosmicKrisp 只有一個 queue family，模擬器的 DIRECT 和 COMPUTE queue 同時在用時，vkd3d-proton 會開 staggered submissions：每次提交後在 CPU 上等前一次在 GPU 做完，跨 queue 的 fence 也改在 CPU 上等。這個旗標兩個都關。模擬器的 Wine log 顯示約七成五的時間開著；離線測試（`tools/gpu-bench` 的 `stagger` 模式，兩條 queue、每幀重錄）快 8–16%，每次提交量大時沒差。上游 vkd3d-proton 對 UE 的遊戲預設開這個旗標，Highball 的 MSFS 配方也設了。模擬器裡省多少還沒量。拿掉就回到原本的行為。

11/5 以前還帶 `NOTPROTON_ENV_JSC_useJIT=false`，讓 Coherent GT 的 JavaScriptCore 只走直譯器，因為開 JIT 時 FEX 會偶爾崩潰。FEX patch 0040 修掉之後拿掉了，A380X 從 21 FPS 變成 36–38 FPS（見上面的現況）。

`CX_GRAPHICS_BACKEND` 對應 `HADRON_GRAPHICS`，`NOTPROTON_ENV_<名稱>` 對應 `HADRON_ENV_<名稱>`（已經有 Hadron 名稱的優先）。MSFS（2537590）在 arm64 runtime 上自動帶 Highball 的 MSFS SMC 設定（`HB_FEX_SMC_RETIRE=1 HB_FEX_SMC_SKIP_SAME=1 HB_FEX_SMC_HOT_MAXINST=64 HB_FEX_VM_FASTPATH=1 HB_FEX_SMC_DEFER_CALLRET=1`），以及 `SQUARK_FEX_ABI_FLAGS=\wasm\msfs2024\`（FEX 0037，只作用在模擬器為飛機和儀表編出來的 WebAssembly 模組），啟動選項有設的優先。

DXVK 和 vkd3d-proton 跟模擬器在同一個行程裡。編成 ARM64EC 之後模擬器照樣當 x64 DLL 載入，裡面的程式碼直接跑原生 ARM64，D3D 轉 Vulkan 這一步不用再跟模擬器一起在 FEX 裡模擬。離線測試（`tools/d3d-bench/`）：D3D12 錄每次 draw 的時間少約 7–16%，第一次建 PSO 快很多（8 條執行緒同時建 96 個：x64 0.6–1 秒、ARM64EC 0.03 秒）；代價是每次呼叫都要跨一次 x64／ARM64EC 的邊界，D3D11 這種一次只做一點事的呼叫反而慢（約 50 → 190 ns）。11/3 模擬器在 Hadron 上用的就是 ARM64EC 這組，主選單和駕駛艙都畫得正常；跟 x64 版在模擬器裡的 FPS 還沒比過。

### ARM64 D3DMetal 與 MetalFX（選用）

`wine-11.21-highball` 可在本機加入 Apple Game Porting Toolkit 4.0 beta 4 的 ARM64X
圖形元件。掛載工具包裡的「Evaluation environment for Windows games」磁碟映像檔後，
把掛載點或其中的 `redist/lib` 路徑放進 `SQUARK_GPTK_ARM64`，再執行
`tools/hadron/build-runtime.sh`。需搭配 squark-app 的 Wine 0081–0084 和更新後的 Steam 面板。
Apple 的元件只留在本機。既有的 KK、vkd3d-proton 和 DXVK 一起保留。

在 Steam 的 Squark 面板「圖形」選「D3DMetal (Apple GPTK 4)」時，啟動腳本只為該程式
設定 `HADRON_GRAPHICS=d3dmetal` 對應的覆蓋層。預設開啟「DLSS → MetalFX」，
可用 `D3DM_ENABLE_METALFX=0` 關閉。這個選項提供介面，實際使用的升頻模式和補幀
仍由模擬器設定。改選「vkd3d-proton + KosmicKrisp」就會再走 KK。

D3DMetal 4.0 beta 4 未提供完整的 D3D11 NT 共用材質和 D3D12 彈性格式轉換。
跨後端重播前，應先比較 `D3D12_FEATURE_D3D12_OPTIONS12`，尤其是
`RelaxedFormatCastingSupported`。測試用的 `tools/np-gfx/d3d12test.c` 加上 `--hlsl`
可輸出原始著色器。用 DXC 編成 `<入口名稱>.dxil` 後，以 `--dxil` 執行同一個測試，
會要求幾何和曲面細分兩項都通過像素讀回。編譯指令見 [build-dxil.bat](tools/np-gfx/build-dxil.bat)。

## 背景模式（自動化測試用）

開模擬器測試時，模擬器畫面不能出現在使用者的螢幕上，也不能搶走鍵盤焦點，因為使用者同時在用這台 Mac。做法分三層：

- **Wine（0056）**：`HADRON_MAC_BACKGROUND=1` 時，視窗一建立就放在最低的視窗層（桌面圖層底下），還在螢幕上，所以照常畫、`screencapture -l` 截得到；程式永遠不自己啟用、不取消隱藏，不動、不鎖主機游標，不改解析度，按鍵不經 macOS 輸入法。0071 起執行緒不會因為視窗看不到被壓成低優先（之前約 20 秒後全掉到 utility QoS）。
- **Squark `compat_run.sh`**：啟動選項 `HADRON_MAC_BACKGROUND=1`，或一次性請求檔 `~/Library/Application Support/squark/background/<AppID>`（10 分鐘內有效）。設好之後才跑任何 Wine 程序（prefix 更新的 wineboot 也藏住），`open -g` 啟動、不開 Squark 的啟動視窗。Steam 開模擬器之前會先跑一次安裝腳本（`iscriptevaluator.exe`，verb `run`），那次也走背景，但請求留給模擬器本身那次（`waitforexitandrun`）拿；11/3 第一次試的時候請求被安裝腳本先用掉，模擬器變成正常模式出現在畫面上（fork `56dcd8b` 修掉）。
- **輸入**：從 Wine 內部送硬體輸入（一支小的 Windows 程式加入模擬器的 wineserver，透過 win32u 的 `SendHardwareInput` 送，跟 winemac 轉送 Mac 輸入走同一條路），不動 Mac 的游標和前景。MSFS 的按鈕要先 hover，移動兩次再點就按得到；搜尋框打字也收得到。監看程式每 30 ms 檢查模擬器和 Steam 的視窗，有視窗跑到桌面之上就立刻藏起來、搶走前景就還回去。這部分工具只放本機，不在 repo 裡。

11/3 一整輪（開模擬器、登入、主選單、Free Flight、進駕駛艙、退出）模擬器視窗 0 次出現在畫面上、0 次搶前景。

## 修掉的問題

下面 1–5 是 NotProton 路線上查到、修好的。換到 Hadron 後，每一項怎麼處理寫在各段最後。11/3 在 Hadron 上開模擬器，1、2、3、5 都沒再出現（Xbox 自動登入、沒有條紋、過了 8/22、按開始飛行進到駕駛艙）。

### 1. Xbox 每次重開都要重新登入

- XAL 只用 `CredEnumerateW(filter*)` 讀存好的憑證，包括 DeviceKey。
- Wine 的 `CredEnumerateW` 會把登錄檔裡的憑證，跟 mountmgr 從宿主鑰匙圈查到的合在一起。macOS 版的 `search_credentials` 找不到符合項目時回 `STATUS_NOT_FOUND`，到 advapi32 變成 `ERROR_NOT_FOUND`（1168）；advapi32 只把 `ERROR_NOT_SUPPORTED` 當成「宿主沒有」，所以整個列舉失敗。Linux 回的是 `NOT_SUPPORTED`，不會出事。
- 結果 XAL 每次都以為沒有裝置金鑰，重新產生一把，登入也就跟著要重來。
- 修法：`ERROR_NOT_FOUND` 也當成宿主沒有憑證（`patches/wine/advapi32-steamac.patch`）。
- 驗證（NotProton）：DeviceKey 的雜湊重開後不變，權杖靜默更新，沒有再跳登入畫面。`tools/cred-test/` 測 CredWrite／Read／Enumerate、沒有符合項目的情況、BCrypt ECDSA。
- **Hadron 路線**：Highball 的 Wine 0034 是同一個修法。另外 Wine 的 DPAPI 把使用者名稱混進金鑰，CrossOver 底下是 `crossover`、Hadron 是 `steamuser`，名字一換，舊的登入資料就解不開（`tools/cred-test/dpapitest.c` 實測），所以加了 0054，NotProton 留下的 prefix 照舊用 `crossover`。

### 2. 載入畫面背景整片直條紋、偏黃藍

- Wine 的 `msvproc.dll` 內建 FFmpeg，它的 ARM64EC `yuv2rgb_neon.S` 在 NV12→BGRA 時有暫存器衝突：每 16 個像素，前 8 個的藍色被後 8 個的紅色蓋掉。
- CrossOver 27 原本那顆，跟上游 Wine 11.17 原樣自己編出來的，輸出一模一樣，所以這是上游原始碼的問題。
- 修正後離線比對，藍色誤差從 67.75 降到 0.58；模擬器裡直條紋消失，同一塊天空的條紋強度從 37.48 降到 0.27。`tools/share-test/` 的 `mfgrab` 用來離線重現。
- **Hadron 路線**：Highball 的 Wine 0037 修的是同一個檔案、同一個錯。

### 3. 登入時卡在「Authentication in progress (8/22)」

- 模擬器每格都用 x86 硬體除錯暫存器設執行斷點，FEX ARM64EC 原本不支援。
- 補上之後還有一個問題：例外處理（VEH）改了 RIP 之後，FEX 沒清掉 RF 記號，下一次命中同一組斷點時被吞掉，接著存取違規。
- 修正在 `patches/fex/` 的 0001（執行斷點）和 0005（RF）。`tools/dr-test/`、`tools/eh-test/` 是對應的測試程式。
- **Hadron 路線**：Highball 的 FEX 0017 和 Wine 0029。它照真的 Windows 的語意做：handler 拿到的 context 沒有 RF，不改 context 就繼續的話，同一個斷點會一直觸發，直到 handler 自己關掉（Highball 在 Windows Server 上驗過）。我們的 `dr-test`、`eh-test` 是照 Linux 上 Wine 的行為寫的期待，在這套 FEX 上斷點那段會逾時，測試期待還沒改。

### 4. 載入時「四槽斷點」那段很慢

- 載入中有一段會反覆命中四個斷點約 700 輪，每輪都牽涉自我修改程式碼（SMC）。ARM64EC 的 FEX 每次 SMC 都要走一次頁故障，一輪約 0.8 秒，整段要 9 分鐘左右。
- 把在 Linux 版 FEX 做過的「熱頁」（同一頁故障太多次就改成逐指令檢查）搬到 ARM64EC 之後，698 輪 85.8 秒跑完（`patches/fex/` 的 0006）。`tools/smc-test/` 量單次 SMC 的成本。
- 同一段在 NotProton 上還少了硬體 TSO（`patches/fex/` 的 0007），`tools/tso-bench/` 量得到差別。
- **Hadron 路線**：Highball 的 FEX 有自己的 SMC 對策（0020、0023 等），MSFS 自動帶它的 MSFS 設定，比全關快 2–5 倍、全部正確（`tools/smc-msfs/`）；硬體 TSO 每條執行緒都開。資料和程式碼在同一頁、一直寫的情況，它仍比我們舊的熱頁慢（每輪約 2 萬 ns 對 17 ns）；Highball 的 `HB_FEX_SMC_INLINE=1` 快得多，但跨執行緒逐步改碼的測試會卡住，沒有開。

### 5. 按「開始飛行」後卡死

- MSFS 用 D3D12 的 ROV（rasterizer ordered views）。模擬器要 Feature Level 12_1，所以 `VKD3D_FEATURE_LEVEL=12_1` 讓 vkd3d-proton 回報支援，照樣產生 fragment shader interlock 的 SPIR-V。KosmicKrisp 不認得 `begin/end_invocation_interlock`，印成 `Unknown intrinsic`，Metal 編不過；`vkEndCommandBuffer` 回 `VK_ERROR_INVALID_SHADER_NV`，vkd3d-proton 照樣送出，接著在 `vkQueueSubmit2` 崩潰。主選單時就有 270 個這種 shader，按開始飛行才真的畫到。Mesa 上游的 KosmicKrisp 也還沒有。
- Metal 對應的功能是 raster order group，但實測（M5 Max，N 個重疊片段各做一次讀出、加一、寫回）只有「從帶 `raster_order_group` 屬性的參數推出來」的存取才有順序保證；KosmicKrisp 從普通位址轉型拿到的貼圖 handle 不算。
- 修法（`patches/kk/` 的 0001）：用到 interlock 的 fragment shader 多帶幾個有屬性的參數，可寫貼圖和 device 記憶體的存取位址都從這些參數推出來，並宣告 `VK_EXT_fragment_shader_interlock`。0002 讓編不過的 pipeline 只丟掉那次繪圖、不讓整個 command buffer 失敗，0003 把 Metal 拒絕的 MSL 存下來，0004 拿掉 KosmicKrisp 沒有對應的 `PrimitiveShadingRateKHR` 輸出（主選單另外 12 個 vertex shader），0005 讓除錯輸出預設關閉。0006–0011 是 Highball 的 KosmicKrisp patch（MSL 共用省記憶體、sparse 修正、較輕的 encoder barrier），見 `patches/README.md`。
- 驗證：原生 Vulkan 測試 N=1024 時有 interlock 每個像素剛好 1024，沒有的對照組會掉數。模擬器裡 `Unknown intrinsic` 從 270 次變 0 次，按開始飛行後進到機場，駕駛艙畫面正常。
- **Hadron 路線**：同一份 KosmicKrisp 帶進 runtime（`lib/libvulkan_kosmickrisp.dylib`）。

## NotProton 路線（11/3 中午之前，停用）

這幾樣只在 NotProton 路線用，留著當紀錄：

- [`patches/notproton/`](patches/notproton/)、`tools/np-build/`：把元件編進自己的 NotProton（fork `jason5545/NotProton-steamac` 分支 `steamac`），由它寫進 CrossOver 的 FEX runner。
- [`patches/fex/`](patches/fex/)：FEX 的七個 patch（執行斷點、例外紀錄、RF、SMC 熱頁、硬體 TSO），依序套在上游 main `02e24ca5c`，等於 fork 分支 `steamac-darwin`。0001 在執行期 detour CrossOver 閉源 ntdll 的 ARM64EC `NtSetContextThread`／`NtGetContextThread`，是在「不碰閉源二進位」原則定下之前做的，之後不再用這種做法。這些 patch 是 AI 協助寫的，FEX 上游的 `CONTRIBUTING.md` 寫明不收 AI 產生的程式碼，所以只放在這裡，不送上游。
- [`patches/wine/`](patches/wine/)、`tools/wine-advapi32/`、`tools/wine-msvproc/`：從上游 Wine 11.17 編 advapi32、msvproc，換掉 CrossOver 的。
- `tools/fex-unixlib/`：NotProton 的 FEX 用的 macOS unixlib（硬體 TSO）。

## 工具

| 路徑 | 用途 |
|---|---|
| `tools/hadron/` | `build-runtime.sh` 用 fork 編 runtime；`run.sh` 在 runtime 上、一次性 prefix 裡跑一支 Windows 測試程式；`suite.sh` 跑整套回歸（我們的測試加 Highball 的 x64 忠實度測試） |
| `tools/kk-build/` | 照 fxgl/steamac 的方式編 KosmicKrisp（底座 v1.9.14），`repro` 跑 steamac 的重現測試 |
| `tools/d3d-build/` | 編 DXVK／vkd3d-proton（x64 或 ARM64EC） |
| `tools/d3d-bench/` | D3D11／D3D12 轉 Vulkan 的 CPU 成本（x64 與 ARM64EC 比較），`ectest/` 是 ARM64EC DLL 的 C++ 例外與回呼測試 |
| `tools/cred-test/` | Credential Manager、BCrypt、DPAPI（`dpapitest.c`）測試 |
| `tools/dr-test/` | `SetThreadContext` 除錯暫存器測試 |
| `tools/eh-test/` | ARM64EC 例外處理與斷點恢復測試 |
| `tools/fault-test/` | JIT 程式碼裡的存取違規要回報正確的 RIP（入口區塊、call 回來的區塊、三層深、熱迴圈、編過幾千個區塊之後），加跨快取線的未對齊 LOCK 指令；驗 FEX 0039 |
| `tools/smc-test/`、`tools/smc-msfs/` | 自我修改程式碼的成本與正確性；`smc-msfs` 模擬 MSFS 那幾種寫法 |
| `tools/smc-subpage/` | 改寫已經翻譯過的程式碼旁邊的碼：16 KB 主機頁裡的其他 4 KB 頁、跨執行緒同時寫資料；S9（被呼叫的函式改寫 call 回去的那條指令）在 FEX 0040 之前約三成拿到舊值 |
| `tools/wine-decommit/` | Wine 的 `MEM_DECOMMIT` 再 `MEM_COMMIT` 是否把不對齊 16 KB 的頁清成零（FEX 清 call-ret 堆疊靠這個） |
| `tools/tso-bench/` | x86 記憶體順序（軟體與硬體 TSO）的正確性與成本 |
| `tools/share-test/` | D3D11↔D3D12 共用貼圖、Media Foundation 影片解碼與 `msvproc` 輸出 |
| `tools/np-gfx/` | Vulkan 與 D3D12 基本測試 |
| `tools/tls-server-test/` | Wine 裡的 .NET HTTPS 伺服器：自產憑證或載入 PFX（各種金鑰儲存方式）當 TLS 伺服器，重現 0057、0058 |
| `tools/clrstack/` | 用 ClrMD 印出執行中 .NET Framework 程式每條執行緒的堆疊（在 Wine 裡跟目標同一個 runner、prefix 跑），找到 0060 的死結 |
| `tools/padprobe/` | 手把：`padprobe` 在 Wine 裡讀 XInput，`macpad`、`sdlpad` 在 Mac 端讀實體手把，`fakepad.py` 驅動 0059 的模擬手把 |
| `tools/wasm-bench/` | WASM 航電基準：C 或 Rust → wasm32 → wasm2c → x64（跟 MSFS 把 WASM 編成 x64 dll 同一型），另編 Mac 原生當對照。`fbwbench` 是 FlyByWire A380X 的 Rust 系統模擬（GPL-3.0，原始碼另外 clone），`bigbench` 量大量程式碼，`fexstats.py` 讀 FEX 的執行緒統計。量 FEX 改動用 `bench2.sh`（暖機期差分，算每 tick 的指令數與週期，`proc_pid_rusage`）、`bench-time.sh`；看翻譯出來的程式碼用 `jitdump.sh`（lldb 只接測試程式）→ `jitimg.py` → `jitcat.py`／`jitann.py`；模擬器的 `sample` 用 `gameprof.py` 分模組；`leatest/` 是 LEA 正確性測試；`fexexp-build.sh`、`fexexp-swap.sh` 編 FEX、把 DLL 換進測試 runtime 和測試 prefix 的 system32 |
| `tools/hb-fex/` | NotProton 時期（停用）：把 FEX DLL 換進測試用 runner 複本、跑回歸測試 |

Wine 的 DLL 和測試程式用 llvm-mingw（含 arm64ec）編。

## 原則

- 只補環境，不改、不打補丁、不反組譯模擬器檔案。
- 閉源的部分（D3DMetal、Metal 驅動、Rosetta、Steam、模擬器，以及 NotProton 時期的 CrossOver Preview）只看公開介面和行為，不反組譯。要知道某個元件怎麼做，讀對應的開放原始碼。

## 授權

`patches/` 底下的 patch 沿用各自上游的授權：Wine 是 LGPL 2.1 以上，DXVK 是 zlib，vkd3d-proton 是 LGPL 2.1，Mesa（KosmicKrisp）是 MIT，FEX 是 MIT。
