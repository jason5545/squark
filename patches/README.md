# patches

`kk/`、`dxvk/`、`vkd3d-proton/` 是 Hadron 路線照舊在用的（KosmicKrisp 和 ARM64EC 的 D3D 層，`tools/hadron/build-runtime.sh` 帶進 runtime）。`wine/`、`fex/`、`notproton/` 是 NotProton 路線（11/3 中午之前）用的，停用、留著當紀錄：Hadron 路線的 Wine 和 FEX patch 在 fork `jason5545/Hadron` 的 `runtime/`。

| 檔案 | 套在哪 | 內容 |
|---|---|---|
| `wine/advapi32-steamac.patch` | 上游 Wine 11.17（`36b6a2c`） | `CredEnumerateW` 把宿主回的 `ERROR_NOT_FOUND` 也當成沒有宿主憑證；`GetUserNameA/W` 照 CrossOver Hack 12735 回 `crossover` |
| `wine/msvproc-arm64ec-yuv2rgb.patch` | 上游 Wine 11.17（`36b6a2c`） | 內建 FFmpeg 的 ARM64EC `yuv2rgb_neon.S`：先收窄 B1／B2，避免後 8 個像素的紅色蓋掉前 8 個的藍色 |
| `dxvk/0001-…` | DXVK `3cb664e1`（v2.6.2-23） | D3D11 共用貼圖改走宿主記憶體，不靠 Win32 handle |
| `dxvk/0002-…` | 接在 0001 後面 | 讓 libc++（llvm-mingw，編 ARM64EC 用）編得過：`unordered_map::emplace` 的空 key tuple 改成直接傳預設 key。缺的 `<algorithm>`、`<new>`、`<exception>` 由 `tools/d3d-build/cross-arm64ec.txt` 強制 include，不改子模組 |
| `vkd3d-proton/0001-…` | vkd3d-proton `21a49c97`（v3.0b） | 同上，D3D12 那一側 |
| `vkd3d-proton/0002-…` | 接在 0001 後面 | `VKD3D_SQUARK_RT_NOCAST=1`（預設關）：不是 TYPELESS、不是 UAV、沒指定 castable 格式的 render target，格式清單只留自己和 sRGB 雙胞胎，不再放 D3D12 轉型規則允許的 UINT／SINT 等。配合 `kk/0013`，R8G8B8A8_UNORM、R10G10B10A2_UNORM 這類 RT 拿回 Apple 的無損壓縮（離線 −40%，紀錄 25.56）。程式真的開了轉型 view 時，KosmicKrisp 會印 `kk: view as …` |
| `vkd3d-proton/0003-…` | 接在 0002 後面 | `VKD3D_SQUARK_CENSUS=1`（預設關）：數一個程式用了哪些 D3D12 功能（draw、barrier、copy、query、描述元、PSO、格式……），寫成文字檔（紀錄 25.62 的普查局）。關著時每個點一次不太會成立的全域檢查 |
| `vkd3d-proton/0004-…` | 接在 0003 後面 | 配合 FEX 0043：`vkd3d_squark_native_fpcr` 清掉 FEX 留在 FPCR 的 JIT 位元（0x9f06，跟 Wine 0070 一樣），`VK_CALL` 和除錯輸出（`vkd3d_dbg_printf`、`vkd3d_dbg_vsprintf`）先呼叫它。這樣 `fpcrscan.py` 走到它就停，`CopyDescriptorsSimple`、`SetGraphicsRootDescriptorTable`、`CreateConstantBufferView` 這類才能列進不切換的名單（紀錄 25.79）。原生呼叫者（FPCR 裡沒有那些位元）只多一個 `mrs` 和分支 |
| `vkd3d-proton/0005-…` | 接在 0004 後面。模擬器重複指定相同的 RTV／DSV 時，符合條件就沿用目前的 render pass。`VKD3D_SQUARK_OM_REUSE=0` 關閉，重播程式要用 `=1` 開啟。用 0003 普查的 `OM_REUSED` 查看實際略過次數。 |
| `vkd3d-proton/0006-…` | 接在 0005 後面 | 搭配 KK 0021，符合條件的資源描述元由 vkd3d 直接複製。0023 與 0007 起，模擬器預設開啟。 |
| `vkd3d-proton/0007-…` | 接在 0006 後面 | 配合 Squark Wine 0080，同步送出資源表偏移和直接索引繪製。模擬器預設啟用這項與直接複製。 |
| `vkd3d-proton/0008-…` | 接在 0007 後面 | 配合 KK 0021 的主機映射，直接寫入非空 CBV 的描述元，省去 `vkUpdateDescriptorSets`。映射或配置不符時走原路徑。 |
| `vkd3d-proton/0009-…` | 接在 0008 後面 | 模擬器用 KosmicKrisp 且支援主機映射時預設啟用 CBV 直接建立。`VKD3D_SQUARK_CREATE_CBV=0` 可單獨關閉。 |

| `notproton/0001-…` | NotProton `4df944f`（上游 main，11/3） | 把 payload 的 `steamac/`（`tools/np-build/build-notproton.sh` 收進去）寫進 FEX runner 並驗證（`SteamacOverlay.swift`）；圖形後端多一個「vkd3d-proton + KosmicKrisp」（`CX_GRAPHICS_BACKEND=vkd3d`）；其他 FEX 遊戲的 Vulkan 經 loader 照舊走 MoltenVK；元件換了就讓 prefix 重跑 wine.inf；關掉 Sparkle 自動更新。等於 fork `jason5545/NotProton-steamac` 分支 `steamac` 的 `227fd2f` |

編法見 `tools/wine-advapi32/build.sh`、`tools/wine-msvproc/`、`tools/d3d-build/build-d3d.sh`（`ARCH=arm64ec` 編 ARM64EC）。

### vkd3d-proton 0005 的限制

預設只對 `FlightSimulator2024.exe` 開啟。每次都重新讀取描述元，核對資源、view、格式、尺寸、層數、取樣數及深度與模板的寫入權限。範圍限於單次取樣、VS＋PS、轉譯時兩個階段都沒有對應 UAV 的管線。舊快取缺少記號、直接索引 descriptor heap、模板測試、深度寫入、待處理的查詢或複製等都保留原路徑。已合併的 pass 切到不符合條件的圖形管線時先結束。沒有放寬其他同步規則。

`tools/d3d-build/test-om-reuse.py <vkd3d-proton 原始碼目錄>` 取出實際判斷函式在主機測試。換 ARM64EC DLL 後一併重建 FEX 0043 的函式名單，讓 d3d12core 的時間戳、程式碼大小及函式位址對得上。

### vkd3d-proton 0008、0009 的 CBV 直接建立

0009 在建立 Vulkan 裝置後檢查驅動名稱、`VK_VALVE_descriptor_set_host_mapping` 擴充與對應功能。只有 KosmicKrisp 具備映射能力，且 heap 實際取得位址才走直接寫入。`FlightSimulator2024.exe` 預設啟用，其他程式預設關閉。開關只控制直接建立，`VKD3D_SQUARK_CREATE_CBV=0` 仍保留第二項的描述元複製最佳化。關閉 `VKD3D_SQUARK_HOST_COPY` 則兩項都不使用映射。

重播器測開關時，兩組都設 `VKD3D_SQUARK_HOST_COPY=1`，另設 `VKD3D_SQUARK_CREATE_CBV=0` 或 `1`。用 `VKD3D_SQUARK_CENSUS=1` 確認開啟組有 `CBV_DIRECT`，關閉組為零（零值不列出）。普查包含重建錄檔初始狀態的呼叫，不能直接除以幀數。計時時關閉普查。

只處理非空、大小對齊的 CBV。沿用 KK 的主機映射格式：buffer 描述元是 16 位元組 `{u64 base_addr, u32 size, u32 zero}`，split mutable 的 sibling 是 32 位元組的零（null uniform texel buffer）。vkd3d 把 `BufferLocation` 與 vkd3d 算出的 clamp 後 range 直接寫進目的描述元槽，`d.view`、`d.types` 的中繼資料仍照原路徑填寫。split 時 raw 槽的 stride 至少 16、typed sibling 槽至少 32，且兩者都有映射；不符合或缺少映射就回到原本的 `vkUpdateDescriptorSets`，空位址維持原本的 null 描述元模板。

描述元內容只由位址與 clamp 後 range 決定，與 `resource` 物件無關，所以資源釋放或位址重用時每次都直接算出正確內容，不需要快取。先前試過每執行緒 8 筆 LRU 的位元組快取（四幀共 231,541 次 CBV、命中 160,886 次，69.48%），但 CPU 對照 0/13 輪較快、反而增加成本，因此定案改成直接寫入；四幀同序列換算 231,541 次全部直接寫入、0 次 `vkUpdateDescriptorSets`。

`python3 tools/d3d-build/test-cbv-create.py <已建置 Mesa build> [--capture <GFXR JSONL> --bench]` 取出 vkd3d 實際的 `d3d12_desc_create_cbv` 和 KK 實際的描述元寫入，在 CPU 上以模擬裝置、heap、資源比對開關兩組的負載與中繼資料。可涵蓋空值、未對齊、零位址、分裂與單一描述元集、缺映射 fallback、資源大小 clamp 與位址重用。計時只算這段 CPU 路徑，不含 Wine、FEX、Metal 或 GPU。

## kk/

套在 Mesa `ce576c29ed` 加 fxgl/steamac v1.9.14 的 KosmicKrisp patch 0001–0098 之後（11/17 從 v1.9.7 的 0001–0077 升上來，Mesa commit 相同；steamac 的檔案由 `build-kk.sh fetch` 從 tag 下載）：`tools/kk-build/build-kk.sh prepare $PWD/patches/kk/00*.patch`（0001–0027 依序，路徑要寫絕對路徑）。`prepare` 先比對下載到的 steamac patch 跟 `build-kk.sh` 的 `rev_known`（v1.9.14 是 `8b63e1f8`），不同就停；換新 tag 時要把它的 rev 加進去。驗收：`KK_NAME=rel build-kk.sh repro` 跑 steamac 的重現測試（原生 Vulkan，約一分鐘，900 項 OK）；11/23 起整輪用驅動的預設設定，跟模擬器一樣，只有 `metal-diagnostics` 那項帶 `MESA_KK_ENCODER_LOG=1`，因為它要檢查的診斷 0005、0016 預設關著；`tools/gpu-bench/accept-kk.sh`；改到 shader 產生或畫面的，再用 harness 的 `gfxr` 重播模擬器錄檔逐像素比。`build-kk.sh` 另外把 Mesa 磁碟 shader 快取的預設上限編成 8 GB（`-Dshader-cache-max-size`，Mesa 原本 1 GB，MSFS 11/4 塞滿過；環境變數 `MESA_SHADER_CACHE_MAX_SIZE` 照樣能蓋）。

| 檔案 | 內容 |
|---|---|
| `0001-…fragment-shader-interlock…` | D3D12 的 ROV（vkd3d-proton 轉成 `SPV_EXT_fragment_shader_interlock`）改用 Metal 的 raster order group。用到 interlock 的 fragment shader，每種可寫貼圖型別多一個 `[[buffer(3+N)]]` 參數，device 記憶體多一個 `[[buffer(11), raster_order_group(0)]]` 參數，所有存取的位址都從這些參數推出來。並宣告 `VK_EXT_fragment_shader_interlock`。原本 `begin/end_invocation_interlock` 會印成 `Unknown intrinsic`，Metal 編譯失敗，`vkEndCommandBuffer` 回 `VK_ERROR_INVALID_SHADER_NV`，接著 `vkQueueSubmit2` 崩潰 |
| `0002-…drop-the-draw…` | 背景編譯失敗的 pipeline 只丟掉那次繪圖，不再讓 `vkEndCommandBuffer` 回錯誤（vkd3d-proton 會照樣送出這種 command buffer，在 `vkQueueSubmit2` 崩潰） |
| `0003-…keep-the-MSL…` | Metal 編譯失敗時把 MSL 和錯誤存到 `~/Library/Logs/kk-failed-msl/`（最多 200 份；0005 之後要設 `MESA_KK_DUMP_FAILED_MSL=1`） |
| `0004-…PrimitiveShadingRateKHR…` | 拿掉 vertex shader 的 `PrimitiveShadingRateKHR` 輸出：dxil-spirv 看到 `SV_ShadingRate` 就會宣告，KK 沒有可變速率著色、MSL 也沒有這個輸出名稱，原本印成 `(null)` 編不過（MSFS 主選單 12 個 shader）。沒有 VRS 本來就是全速率著色 |
| `0005-…only-on-request` | 除錯輸出預設關閉：steamac 0073 的 encoder 診斷原本在 Apple9 以上的 GPU 自動打開（M5 Max 每秒約 500 行，佔 Wine log 94%），改成要設 `MESA_KK_ENCODER_LOG=1`；0003 的 MSL 保存要設 `MESA_KK_DUMP_FAILED_MSL=1`。v1.9.14：steamac 0078 的「每種形狀只記一次」和 `MESA_KK_DEBUG=shapes` 照留；0082 把 render pass 那段的檢查拿掉（每個 GPU 都記），這裡加回去，因為算形狀的雜湊要透過 Objective-C 讀 10 個 attachment，不管記不記每個 render pass 都要付 |
| `0006`–`0010` | Highball（highball-engine `kosmickrisp-arm64/highball/0001`–`0005`，`34bd3b0`）原樣搬來：sparse 資源可用 CPU 看得到的記憶體、產生的 MSL 壓縮並共用相同內容（Forza Horizon 6 的世界載入 19.5 GB → 4 GB）、壓縮貼圖不要求 shader 寫入、可寫 sparse 貼圖先排佇列分隔再對應、`HB_PRESENT_PACE_FPS` 平均送幀（預設不開）。0007 改 MSL 字串擁有權，steamac 0050–0077 和我們 0003 碰到這個字串的地方都核對過（0078–0098 沒碰這個字串） |
| `0011-…lighter-encoder-end-barriers…` | Highball 的 `0007`，兩處上下文手動放（`u_debug.h` include、`null_ubo` 釋放移到 `vk_pipeline_cache_destroy` 之前），程式碼是 Highball 的。**改預設**：encoder 結尾的 barrier 要 Device 可見性、不再用 ResourceAlias（Forza GPU 時間 −9%），除非 render encoder 跑過 occlusion query；`HB_KK_ALIAS_BARRIERS=1` 換回舊的。`HB_KK_NO_UBO_ROBUST=1` 預設不開。Highball 的 `0006`（磁碟快取）沒搬：steamac 0055 已經有，還多算了 GPU 家族、MSL 版本、workaround |
| `0012-…robust-uniform-buffer-loads-per-16-byte-row` | 我們的。robustness 開著時（vkd3d-proton 一定開），每個 vec4 的 constant buffer 讀取原本被 NIR 拆成 4 個純量讀取、每個帶條件。KK 回報的 `robustUniformBufferAccessSizeAlignment` 是 64，所以不跨 16 B 列的讀取檢查起點一次就合規：新的 `nir_shader_compiler_options::bounded_ubo_row_loads` 讓這種讀取保持完整；越界時改讀 root 表尾端永遠是零的 32 B（`kk_root_descriptor_table::zero`），讀取本身不再帶條件。越界和 null CBV 照樣讀到 0。離線：動態索引 4.4 → 2.5 ms、固定位移 22.0 → 16.7–17.4 ms（`HB_KK_NO_UBO_ROBUST=1` 完全不檢查是 1.8、15.2–15.6），紀錄 25.56 |
| `0013-…no-PixelFormatView-for-format-lists-of-sRGB-twins` | 我們的。`VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT` 原本一律加 `MTLTextureUsagePixelFormatView`，它會關掉 Apple 的無損壓縮（M5 Max 小程式：4 張 RGBA16F＋D32 的 load／store pass 3.1 倍；ShaderWrite 沒影響）。Metal 不帶這個旗標也能開只差 sRGB、或只改型別／層級／swizzle 的 view，所以格式清單只有自己和 sRGB 雙胞胎時不加；在算大小之前決定（壓縮要額外空間）。清單外的 view 會印 `kk: view as …`（最多 8 次）。vkd3d-proton 的清單一定含 UINT 等，要配 `vkd3d-proton/0002` 的開關才有效 |
| `0014-…resolve-timestamps-at-the-end-of-the-Metal-command-buffer` | 我們的。timestamp 的 counter heap resolve 原本在每個寫過 timestamp 的 encoder 結束後馬上做，下一個 encoder 要等它（M5 Max 沒錄 trace 時每次約 16–26 µs；trace 上是 command buffer 裡 40–160 µs、少一個 encoder 編號的空檔，飛行中每幀約 76 個，紀錄 25.57–25.59）。改成延到 Metal command buffer 結尾一起做，相鄰的照舊合併；`vkCmdCopyQueryPoolResults` 讀、`vkCmdResetQueryPool` 清 pool 之前，和換下一個 Metal command buffer 之前（16384 次上限、pre_gfx）先落地；reset 的 dispatch 另外對 Blit stage 下 barrier（copy 原本就有）。小程式：dispatch 和 draw 之間有 timestamp 54.6 → 29.0 µs、draw 後面有 timestamp 43.5 → 23.0 µs（沒 timestamp 是 22.3），照模擬器形狀的 list（timestamp、dispatch、draw、render pass 裡的 timestamp、ResolveQueryData）99.4 → 83.3 µs；copy 前那次 resolve 省不掉。`MESA_KK_EAGER_TS_RESOLVE=1` 退回逐個 encoder 做 |
| `0015-…command-pools-keep-the-BOs-their-command-buffers-use` | 我們的。command pool 原本最多留 33 個空閒的上傳 BO（每個 128 KiB）。vkd3d-proton 每個 D3D12 command list 用一個 command buffer，加一個放 query reset 的 init command buffer，各自第一筆上傳就拿一個 BO，所以一個 allocator 兩次 Reset 之間錄超過約 16 個 list，每次 `vkFreeCommandBuffers`（`ID3D12CommandAllocator::Reset`）就毀掉多的、錄下一批時再建：每次一個 Metal heap 加 buffer，進出 residency set，下一次提交的 residency commit 再處理一次。MSFS 每幀約 129 個 list（25.64），跑道頭 5 秒的 Time Profiler 扣掉錄製成本，建 BO 約 360 ms（Render Thread）、主執行緒毀 34 ms、提交執行緒釋放 heap 118 ms，紀錄 25.72。改成留到上次 `vkResetCommandPool` 以來同時在用的最多個數（下限 32、上限 1024），Reset 時放掉多的；順便補上建 pool 時沒初始化的空閒計數。小程式 `d3d12gpu cpool`：128 個 list 一個 allocator，Reset 2.43 → 0.33 ms、錄製 5.78 → 3.55 ms、程序 CPU 18.1 → 13.9 ms／幀；4 個 allocator 錄製 4.55 → 3.27 ms；16 個 allocator（各 8 個）不變；footprint 多 5–43 MB。`MESA_KK_CMD_POOL_FIXED_CAP=1` 退回舊的上限 |
| `0016-…sample-counter-resolves-only-on-request` | 我們的。steamac 0083 每條執行緒把前 64 次 counter heap resolve 的呼叫和返回都印出來（每條 129 行，找 macOS 26.0 beta 的一個 AGX 崩潰用）。改成跟 0005 一樣要設 `MESA_KK_ENCODER_LOG=1`；不合法的參數照樣一定印，`MESA_KK_DEBUG=cbs` 照樣全印。0018 補上多執行緒同步。 |
| `0017-…declare-registers-after-the-SSA-temporaries` | 我們的。steamac 0090 為了把超過 128 層的分支改寫成並排的區塊，把 NIR 暫存器改成在函式開頭宣告，位置排在 SSA 暫存值前面；原本印在函式主體的第一行，也就是暫存值後面。兩種寫法意思一樣，但 Metal 編出來的捨入不同：重播模擬器 30 幀的錄檔（4,224 個 shader，2,997 個有暫存器），每一幀都跟沒有 0090 時不同，單一通道最多差 10/255、一幀最多 2.9% 的像素，而且每次重播結果固定。改成排在暫存值後面：4,224 個 shader 的 MSL 文字跟沒有 0090 時相同，30 幀逐像素相同，steamac 的 `sentry-g-brackets` 四項照過。目的是讓跨版本的逐像素比對還能用 |
| `0018-…synchronize-encoder-diagnostics` | 0005 和 0016 改用 `pthread_once` 讀取 `MESA_KK_ENCODER_LOG`，避免多條執行緒在第一次呼叫時同時寫入快取。 |
| `0019-…batch-direct-triangle-tessellation` | 把多筆曲面細分的前置計算分成五個階段，沿用 steamac 0044 的 `pre_gfx`。只在 vkd3d 回報的程式名稱為 `FlightSimulator2024.exe` 時預設開啟。重播程式要設 `SQUARK_KK_TESS_BATCH=1`。 |
| `0020-…opt-in-dispatch-timestamps` | 選用的 Metal 命令緩衝區與逐筆 Dispatch 計時。預設關閉，搭配 `tools/kk-build/dispatch-times.py`。 |
| `0021-…descriptor-host-mapping` | 搭配 vkd3d-proton 0006，讓 CPU 直接存取可逐位元組複製的描述元。預設值見 0023。 |
| `0022-…compact-root-uploads` | `SQUARK_KK_COMPACT_ROOT=1` 開啟較短的根描述表上傳，並省去重複綁定相同位址。預設值見 0023。 |
| `0023-…enable-host-copy-and-compact-roots-for-msfs` | vkd3d 回報 `FlightSimulator2024.exe` 時，0021、0022 預設開啟。 |
| `0024-…address-root-zero-in-bytes` | 修正 0012 的越界零值位址錯誤：`root_zero_offset` 是位元組位移，卻被當成 `uint64_t contents[]` 的索引，實際指到表外 8 倍的位置。改成加到 `&buf0.contents[0]` 的位址；快取格式升到 4。 |
| `0025-…vector-uniform-buffer-loads` | 對齊證明的完整四分量 32 位元常數列讀取，改產生一般的向量載入，不再包成 packed 向量；根表配置在開啟時改用 16 byte 對齊。`SQUARK_KK_VECTOR_UBO=1` 開啟，預設值見 0026。 |
| `0026-…enable-vector-ubo-for-msfs` | vkd3d 回報 `FlightSimulator2024.exe` 時，0025 預設開啟。 |
| `0027-…recycle-draw-scratch` | 回收直接繪製的頂點和細分控制著色器暫存區，減少命令緩衝區重設時的 Metal heap 釋放。只在 vkd3d 回報 `FlightSimulator2024.exe` 時預設啟用。設 `SQUARK_KK_DRAW_CACHE=0` 關閉，其他程式可設為 `1` 測試。 |

### 0027 的生命週期與驗證

超過 128 KiB、最多 1 MiB 的直接繪製輸出按 256 位元組對齊，依序放進每份命令錄製專用的 2 MiB 區塊。小筆照用原本的上傳區，其他大型配置維持獨立 BO。原始命令與每次重錄各自持有區塊，直到原本允許釋放 BO 的重設或銷毀時點。裝置快取只收閒置區塊，沿用原本的 residency set 項目。取用、歸還、清空清單時持有快取的鎖，釋放或配置 Metal 物件前已解鎖。每次提交和重錄仍先 commit，再要求駐留。

閒置上限取 Metal 建議工作集的 1/32 與 1 GiB 中較小值。使用中的區塊另限三倍預算，超出就改按原大小配置。清理命令池或以 RELEASE_RESOURCES 重設命令池時，清空共用快取的閒置區塊。配置 heap 或 buffer 失敗且能回收閒置區塊時，先清空、commit 再試一次。區塊配置失敗會再試原本的大小。另檢查輸出大小乘法溢位及幾何 heap 配置失敗。

`python3 tools/kk-build/test-draw-cache.py <Mesa build>` 在 CPU 直接編入配置與歸還函式，跑 ASan、UBSan、TSan、八條錄製執行緒與兩條提交執行緒、配置失敗及交錯計時。可加第二個參數指定各命令的大小序列。加 `--metal` 會呼叫實際的 Metal heap 與 residency set API，無 GPU 命令。此時可用 `--sequence <檔案>` 重現跨幀交錯，每行為命令編號和位元組數，大小 0 代表整份歸還。主機端計時只涵蓋暫存配置、歸還和集合提交，無法推算模擬器 FPS。

### 0019 的適用範圍與驗證

單筆直接繪製、三控制點的三角形面片，且沒有幾何著色器、點輸出，頂點與細分控制著色器也不寫外部記憶體，才進入批次。每筆保留自己的根描述表、繪製參數、管線和輸出範圍。繪製順序不變。在同一個 render encoder 的前置運算裡依序執行頂點、細分控制、計數、前綴和、產生頂點與索引，階段之間才同步。碰到記憶體屏障、換 encoder 或空間不足，另起一批。

每個裝置第一次需要時才配置暫存區，上限為 Metal 建議工作集的 1/32 或 2 GiB，取較小值。低於 512 MiB、配置失敗或單筆放不下時沿用原路徑。每批最多 16 筆，空間以細分等級 64 的最壞情況計算。`src/poly/cl/tessellator.h` 的三角形最多有 3,169 個座標、18,432 個索引，分別按 8 和 4 位元組計算，對齊後共 99,088 位元組。每個面片保留 100 KiB。修改細分上限或輸出格式時要重算。

`tools/kk-build/test-tess-batch.py ~/GitHub/msfs-src/kk/stage-rel/kosmickrisp_icd.json` 使用 steamac 的 `tess_components` 測試程式和著色器。以每筆不同的 push constant 和 firstInstance 畫 32 個色塊，檢查逐像素結果、兩種拆批條件、預設開關與強制開關。模擬器若有異常，可在啟動選項加 `HADRON_ENV_SQUARK_KK_TESS_BATCH=0` 停用批次。

Metal 只對「透過帶 `raster_order_group` 屬性的參數」做的存取保證順序；從普通位址轉型拿到的貼圖 handle 或結構成員，屬性不會生效（M5 Max 實測：N 個重疊片段各做一次讀出加一寫回，只有經過參數的才剛好等於 N）。

### 0020 的兩種計時方式

- `SQUARK_KK_TIMING=cb` 只在提交完成後記錄 Metal 的 GPU 起訖時間、繪製、運算及 encoder 次數。比較 0005 開關時兩組都用這種模式。
- `SQUARK_KK_TIMING=dispatch` 另在 Vulkan Dispatch 前後寫 Metal 精確時間戳，每個命令緩衝區最多 128 筆。在完成回呼中讀取並釋放專用的計數器區段。這會影響排程，只用來找出耗時的運算。它不包含驅動程式內部的曲面細分等輔助運算。
- 每次重播的 stderr 分檔保存，執行 `tools/kk-build/dispatch-times.py <記錄檔>…`。每筆列出提交序號、Dispatch 順序、MSL 雜湊、工作群組數、群組大小及微秒數。間接呼叫不讀 GPU 上的群組數。缺樣、重複或時間戳異常都會報錯。`--ultra` 專供 12/28 的 4 幀錄檔，以 28 次運算接 14 筆繪製定位幀首，再找 3 筆繪製加 27 次運算和末段的 50 次運算。`work_ms` 是含繪製或運算的提交區間聯集，沒有包含純複製或提交間的空檔。
- `tools/kk-build/test-dispatch-timing.py <Mesa 原始碼目錄>` 在 CPU 上模擬時間戳與回呼，檢查解析、錯誤處理及資源回收。

### 0021 與 vkd3d-proton 0006 的描述元直接複製

兩端都讀取 `VKD3D_SQUARK_HOST_COPY=1`。KK 只在啟用時公布 [VK_VALVE_descriptor_set_host_mapping](https://docs.vulkan.org/refpages/latest/refpages/source/VK_VALVE_descriptor_set_host_mapping.html)。此擴充只適用於雙方已知記憶體配置的環境。vkd3d-proton 沿用[上游移除舊支援](https://github.com/HansKristian-Work/vkd3d-proton/commit/0a68c67204bb94e8d4e61691d33f5c5ff47dda18)後留下來的複製函式，限 KosmicKrisp。原來的 `VK_EXT_descriptor_buffer` 路徑優先。

- 建立配置時比對 CPU 專用與著色器可見的描述元偏移、間距。建立 heap 時取得各組位址，複製時逐組確認來源與目的都有對應的複製函式。任一端沒有位址，該組仍用 `vkUpdateDescriptorSets`。不延後寫入，不改變建立 CBV、SRV、UAV 的流程。
- 只處理 CBV／SRV／UAV 資源。若整組中有取樣器、動態緩衝區、未列明型別的可變描述元或其他不在名單上的項目，KK 不提供直接複製。這能保留 min/max 取樣器計數和動態緩衝區狀態。vkd3d 繼續維護原本的位址、範圍與檢視資訊。
- CPU 驗證用 `python3 tools/d3d-build/test-host-copy.py <已編譯的 Mesa build 目錄>`，可加 `--vkd3d <原始碼目錄>`。使用 KK 原始碼與 vkd3d 的複製函式，模擬裝置及 heap，用 ASan／UBSan 比對完整結果。另加 `--capture <GFXReconstruct JSONL> --bench` 可取出擷取初始化後的單筆資源複製索引，使用合成的 64 位元組內容，將索引套在一組來源和目的記憶體，另編最佳化版本量 CPU 時間。這項測試不經 Wine、FEX 或 Metal。
- 實際驗證要先用搭配的 DLL 與驅動程式，在隔離環境比較開關兩組的畫面與 CPU 時間。開 `VKD3D_SQUARK_CENSUS=1` 檢查 `HOST_COPY_SETS`（成功取得位址的組數）、`HOST_COPY_SLOTS`（直接複製的底層描述元個數）和 `COPY_UPDATE_CALLS`（複製仍需呼叫 Vulkan 的次數）。多組可以共用一次 Vulkan 呼叫。計時時關閉普查。換 DLL 後要用同一批未剝除符號的映像重建 FEX 的 FPCR 名單。

### 0022 的根描述表上傳

每次上傳都配置獨立空間，保留前面各筆繪製與曲面細分批次的資料。開啟後，圖形與運算分開記錄是否曾綁定動態緩衝區。尚未綁定時只複製前 1,232 位元組，該綁定點一旦用過動態緩衝區，就複製完整的 2,272 位元組，直到命令緩衝區重設。Metal 參數表的第 0 格已經是同一個位址時，省去重複設定。新增會暫借這一格的程式碼時，結束前須還原 `cmd->state.root_addr`。

零值區移到動態緩衝區之前，短表仍包含越界讀取用的 32 個零位元組和記憶體屏障會讀的 `dynamic_buffers[0].zero`。**開關兩組共用新的欄位位置**。快取格式升到 3，避免載入仍使用舊偏移的著色器。首次使用這版時需要重建快取。

`python3 tools/kk-build/test-compact-root.py <已建置的 Mesa build 目錄>` 直接編入 KK 上傳函式，在 CPU 上用模擬的記憶體和參數表比對開關兩組，另以最佳化版本交錯計時。開啟後的中位數須較低，且須贏過半數的配對。實際重播時另用 `MESA_KK_DEBUG=cbs` 查 `root uploads`、`short` 和 `skipped-binds`，計時時關閉診斷。驗證畫面要同時和改版前比對，單比開關兩組無法排除欄位移動造成的問題。

### 0023、vkd3d-proton 0007 與 Wine 0080

模擬器在 vkd3d ＋ KosmicKrisp 上預設啟用三項最佳化。個別設成 `0` 關閉，`1` 開啟。其他程式預設關閉。使用 Steam 啟動選項時，前兩個 VKD3D 變數可以直接傳，KK 的開關寫成 `HADRON_ENV_SQUARK_KK_COMPACT_ROOT=0`。

- `VKD3D_SQUARK_PUSH_DRAW` 讓 vkd3d 在繪製階段已開始、沒有進行中的查詢、不需要條件繪製替代路徑、實際要傳描述表偏移時，透過 Wine 的 `vkCmdPushDrawIndexedSQUARK1` 送出一對指令。兩筆在 Unix 端仍依序呼叫，資料在同一次呼叫返回前用完。只有實際送完才略過外層的繪製。profiling 建置和沒有對應 Wine 入口的環境維持原路徑。可用普查的 `PUSH_DRAW_PAIRS` 確認命中。
- `VKD3D_SQUARK_HOST_COPY` 控制描述元直接複製。僅改 KK 或僅改 vkd3d 時，兩端沒有同意使用映射就會走原路。
- `SQUARK_KK_COMPACT_ROOT` 控制根描述表上傳長度和重複綁定。關閉時仍要使用配合新版配置的著色器。

[CPU 測試](../tools/vk-push-draw/)會模擬 Vulkan 驅動，測量 Wine 邊界及 vkd3d 選路，不能用來推算整幀或實飛 FPS。

### 0024–0026 的越界修正與向量常數讀取

- 0012 讓越界 UBO 讀取改讀根描述表的零值區（`kk_root_descriptor_table::zero`），但 MSL 產生器把位元組位移寫成 `&buf0.contents[1184]`。`Buffer::contents` 是 `uint64_t` 陣列，Apple 離線編譯後實際指到 9,472 位元組處，超出 2,272 位元組的根表。`0` 改由 `&buf0.contents[0] + 1184ul` 取得。0024 同時把 shader cache 格式版本升到 4，避免載入舊的錯讀 MSL。CPU 測試在表外放測試資料時，舊版越界讀回 50，修正後為 0。
- 0025 只在同時滿足以下條件時把 bounded UBO 讀取寫成 `*(constant T4*)`：四分量、32 位元、`nir_intrinsic_access == 0`、`nir_intrinsic_align >= 16`、四個分量都被讀取、`root_zero_offset` 不為 0 且是 16 的倍數。其他情況維持原本的 `packed` 載入，包含只讀部分分量、未對齊證明、空描述元與 `TEST_WEAK_ALIGN`。開啟時根描述表的 `kk_pool_alloc` 對齊改為 16，並以 `static_assert` 檢查零值區位移；shader cache 的鍵加入 `vector-ubo-v1`。0026 把 `kk_parse_environment_options` 移到 `vk_physical_device_init` 之後，才能讀取程式名稱，僅在 `FlightSimulator2024.exe` ＋ `vkd3d` 時預設開啟；`SQUARK_KK_VECTOR_UBO=0` 可關閉，其他程式預設關閉。
- `python3 tools/kk-build/ubo/run.py <已建置 Mesa build>` 在 CPU 上把自寫 GLSL 經 KK 原始碼產生 MSL，再交給 `xcrun metal` 離線編譯成 ARM64 中間碼執行，逐筆比對 16,640 個輸出。整數與浮點各讀八列常數時，const 位址空間載入由 34 筆降到 10 筆、16-byte 對齊的向量載入由 0 筆變 8 筆（原本 32 筆純量載入）；部分讀取、弱對齊與關閉時 MSL 相同。這項檢查只看離線編譯的 IR 與輸出，不是 GPU 執行時間；實飛效果與逐像素正確性仍待 GPU 空閒時驗證。`tools/kk-build/test-compact-root.py` 另加入開關交替與 16-byte 對齊斷言。

## sdl/

套在 SDL `release-3.4.20`（`f00dc91`，Homebrew 11/7 的版本）上，`tools/sdl-build/build-sdl.sh` 每次把原始碼樹重設回 tag 再套一次，編好的 `libSDL3.0.dylib` 放 `~/GitHub/msfs-src/sdl/stage/`，`tools/hadron/build-runtime.sh` 用 `HADRON_SDL3` 換掉 Homebrew 的 SDL3（sdl2-compat 照舊用 Homebrew 的）。

| 檔案 | 內容 |
|---|---|
| `0001-hidapi-mac-match-only-controllers…` | 我們的。SDL 預設只列舉手把（`SDL_HINT_HIDAPI_ENUMERATE_ONLY_CONTROLLERS`），但 mac 的 hidapi 原本用 NULL 比對：IOHIDManager 每次列舉都替機器上每個 HID 裝置（鍵盤、觸控板、加速度計、光感……，這台 18 個）建一個 IOHIDDevice、開一次 user client，列完才丟掉不是手把的。SDL 只要有任何 HID 裝置出現或消失就重新列舉。11/7 12:50 核心在這條路上 panic（MTE 抓到 use-after-free，`IOConnectSetCFProperties` ← `IOHIDDeviceCreate` ← `IOHIDManagerSetDeviceMatchingMultiple`，winedevice 的 SDL 執行緒）。改成一開始就只比對過濾會留下的那些：Generic Desktop 的 Joystick、GamePad、MultiAxis（任一組 usage 都算），加上 Valve、Flydigi。這台每次列舉建的裝置 18 → 0；hint 關掉、指定 VID／PID 的列舉照舊 |

## fex/

依序套在上游 FEX main `02e24ca5c`，結果等於 fork 分支 `steamac-darwin` 的 `995db7b36`。

| 檔案 | 內容 |
|---|---|
| `0001-…x86-execute-breakpoints…` | FEXCore 的 JIT 在已設斷點的位址前插檢查，命中送 #DB（DR6、EFLAGS.RF 語意）；ARM64EC 前端每執行緒保存 DR0–DR7，執行期 detour CrossOver ntdll 的 ARM64EC `NtSetContextThread`／`NtGetContextThread`（它的 x64 context 轉換會丟掉除錯暫存器） |
| `0002`–`0004` `…STEAMAC_EXCLOG…` | 只記錄：`STEAMAC_EXCLOG=1` 時記下交給模擬器的例外、模擬器的堆疊、主程式頭幾次存取違規的暫存器與可讀字串 |
| `0005-…drop-the-pending-RF…` | 例外處理把執行位置改到別處時清掉待處理的 RF，否則下一次命中同一個斷點會被吞掉 |
| `0006-…adaptive-per-page-SMC…` | SMC 熱頁：同一頁寫入故障太頻繁就不再防寫，改成從那頁編出的指令執行前逐條檢查自己的位元組（`STEAMAC_SMC_HOT=0` 關閉，`STEAMAC_SMCSTATS=1` 印統計） |
| `0007-…hardware-TSO-on-macOS…` | unixlib 可以在 macOS 編：`SetHardwareTSOControl` 呼叫 `thread_set_x86_64_compat()`（macOS 26 SDK 的公開函式，Wine 的 loader 有它要的權限），其他只有 Linux 有的控制回 `STATUS_NOT_SUPPORTED`；這個開關只管呼叫它的執行緒，所以 `ThreadInit` 每條新執行緒都再開一次。沒有這個 unixlib 時 FEX 用軟體模擬 x86 記憶體順序（`tools/tso-bench`） |

只支援執行斷點，watchpoint 沒做。x64 程式碼直接呼叫 `NtSetContextThread` 的 syscall thunk 時拿不到除錯暫存器，現在只涵蓋經過 kernel32／kernelbase `SetThreadContext` 的路徑。

編譯（Mac，llvm-mingw 20261020）：

```sh
cmake -S FEX -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=arm64ec-w64-mingw32-clang -DCMAKE_CXX_COMPILER=arm64ec-w64-mingw32-clang++ \
  -DMINGW_TRIPLE=arm64ec-w64-mingw32 -DTUNE_CPU=none \
  -DENABLE_LTO=False -DBUILD_TESTING=False -DENABLE_JEMALLOC_GLIBC_ALLOC=False
ninja -C build arm64ecfex
```

產物 `build/Bin/libarm64ecfex.dll` 就是 `xtajit64.dll`。Python 要裝 `setuptools<81`。

unixlib（runner 的 `lib/wine/aarch64-unix/libarm64ecfex.so`，取代 CrossOver 的；CrossOver 那份的呼叫編號跟上游不同）用 Xcode 的 clang 編，見 `tools/fex-unixlib/build.sh`：

```sh
xcrun clang++ -std=c++20 -O2 -arch arm64 -mmacosx-version-min=26.0 -shared -fPIC \
  -o libarm64ecfex.so FEX/Source/Windows/UnixLib/FEXUnixLib.cpp
```

AI 協助寫的，不送 FEX 上游（上游 `CONTRIBUTING.md` 不收 AI 產生的程式碼）。
