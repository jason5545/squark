/* mfrace.exe <file> [transfers=380] [draws=16]
 * An IMFMediaEngine writes an old-style shared D3D11 texture. An independent
 * D3D12 thread samples it while presenting. No synchronization in the test
 * between producer and consumer: this must exercise the runtime's handoff.
 * Use a moving 4K SDR clip without saturated magenta. Two 3x3 marks after
 * sampling are positive controls for the RGB10A2 readback. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <d3d11_1.h>
#include <d3d10.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfmediaengine.h>

static DWORD t0;
#define LOG(...)                                                                                                   \
    do {                                                                                                           \
        char b_[512];                                                                                              \
        snprintf(b_, sizeof(b_), __VA_ARGS__);                                                                     \
        printf("%6.2f %s", (GetTickCount() - t0) / 1000.0, b_);                                                    \
        fflush(stdout);                                                                                            \
    } while (0)
#define CK(x)                                                                                                      \
    do {                                                                                                           \
        HRESULT hr_ = (x);                                                                                         \
        if (FAILED(hr_)) {                                                                                         \
            LOG("FAIL %s = %#lx (line %d)\n", #x, (unsigned long)hr_, __LINE__);                                   \
            exit(1);                                                                                               \
        }                                                                                                          \
    } while (0)

static UINT W = 1920, H = 1200;
static ID3D12CommandQueue *sample_q;
static pD3DCompile compile;
static ID3DBlob *build(const char *src, const char *target) {
    ID3DBlob *code = NULL, *err = NULL;
    HRESULT hr = compile(src, strlen(src), NULL, NULL, NULL, "main", target, 0, 0, &code, &err);
    if (FAILED(hr))
        LOG("D3DCompile(%s) = %#lx: %s\n", target, (unsigned long)hr,
            err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "");
    return code;
}

static const char vs_src[] = "float4 main(uint id : SV_VertexID) : SV_Position {\n"
                             "  float2 uv = float2((id << 1) & 2, id & 2);\n"
                             "  return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); }\n";
static int wait_queue(ID3D12Device *dev, ID3D12CommandQueue *q) {
    ID3D12Fence *f;
    HANDLE ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    CK(ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&f));
    CK(ID3D12CommandQueue_Signal(q, f, 1));
    CK(ID3D12Fence_SetEventOnCompletion(f, 1, ev));
    if (WaitForSingleObject(ev, 10000))
        exit(6);
    ID3D12Fence_Release(f);
    CloseHandle(ev);
    return 0;
}

static int frame_id;
static volatile LONG gstop;
static int maxWrites, repeats, maxpink, changes;
static unsigned badframes, control, empty;
static IDXGISwapChain3 *chain;
static ID3D12Resource *buffers[2];
static void setup_chain(ID3D12Device *dev, ID3D12CommandQueue *queue) {
    IDXGIFactory4 *factory;
    IDXGISwapChain1 *sc;
    HWND hwnd = CreateWindowA("STATIC", "gray", WS_POPUP | WS_VISIBLE, 0, 0, W, H, NULL, NULL,
                              GetModuleHandleA(NULL), NULL);
    if (!hwnd)
        exit(5);
    DXGI_SWAP_CHAIN_DESC1 sd = {0};
    sd.Width = W;
    sd.Height = H;
    sd.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    CK(CreateDXGIFactory2(0, &IID_IDXGIFactory4, (void **)&factory));
    CK(IDXGIFactory4_CreateSwapChainForHwnd(factory, (IUnknown *)queue, hwnd, &sd, NULL, NULL, &sc));
    CK(IDXGISwapChain1_QueryInterface(sc, &IID_IDXGISwapChain3, (void **)&chain));
    for (int i = 0; i < 2; i++)
        CK(IDXGISwapChain3_GetBuffer(chain, i, &IID_ID3D12Resource, (void **)&buffers[i]));
}
static int ps_sample(ID3D12Device *dev, ID3D12CommandQueue *q, ID3D12Resource *srctex) {
    static char ps_samp[512];
    ID3D12CommandQueue *q_exec = sample_q ? sample_q : q;
    ID3D12Fence *sample_done = NULL;
    D3D12_HEAP_PROPERTIES rbk = {D3D12_HEAP_TYPE_READBACK};
    D3D12_DESCRIPTOR_HEAP_DESC sh = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1,
                                     D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE};
    D3D12_DESCRIPTOR_HEAP_DESC smh = {D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 1,
                                      D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE};
    D3D12_DESCRIPTOR_HEAP_DESC rth = {D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1};
    D3D12_DESCRIPTOR_RANGE r0 = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0},
                           r1 = {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 1, 0, 0, 0};
    D3D12_ROOT_PARAMETER params[2] = {{D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE},
                                      {D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE}};
    D3D12_ROOT_SIGNATURE_DESC rsd = {2, params, 0, NULL, 0};
    D3D12_SAMPLER_DESC sd = {D3D12_FILTER_MIN_MAG_MIP_LINEAR,
                             D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                             D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                             D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                             0,
                             1,
                             D3D12_COMPARISON_FUNC_NEVER,
                             {0},
                             0,
                             D3D12_FLOAT32_MAX};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd = {0};
    D3D12_SHADER_RESOURCE_VIEW_DESC srv = {0};
    D3D12_RESOURCE_DESC rd = {D3D12_RESOURCE_DIMENSION_TEXTURE2D,
                              0,
                              W,
                              H,
                              1,
                              1,
                              DXGI_FORMAT_R10G10B10A2_UNORM,
                              {1, 0},
                              D3D12_TEXTURE_LAYOUT_UNKNOWN,
                              D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET},
                        bd = {0};
    D3D12_VIEWPORT vp = {0, 0, (float)W, (float)H, 0, 1};
    D3D12_RECT sc = {0, 0, W, H};
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
    D3D12_TEXTURE_COPY_LOCATION dst, src;
    D3D12_RESOURCE_BARRIER b = {D3D12_RESOURCE_BARRIER_TYPE_TRANSITION};
    D3D12_CPU_DESCRIPTOR_HANDLE rtv;
    D3D12_CPU_DESCRIPTOR_HANDLE c0, c1;
    D3D12_GPU_DESCRIPTOR_HANDLE g0, g1;
    ID3D12DescriptorHeap *hs, *hsm, *hrt;
    ID3D12RootSignature *rs;
    ID3D12PipelineState *pso;
    ID3D12Resource *rt, *rb;
    ID3D12CommandAllocator *ca;
    ID3D12GraphicsCommandList *cl;
    ID3DBlob *rsb, *rse = NULL, *vsb, *psb;
    UINT64 total;
    unsigned char *map;

    snprintf(ps_samp, sizeof(ps_samp),
             "Texture2D<float4> t : register(t0); SamplerState s : register(s0);\n"
             "float4 main(float4 pos : SV_Position) : SV_Target { return t.Sample(s, (pos.xy / float2(%u, %u) - "
             "0.5) * float2(0.9,1.0) + 0.5); }\n",
             W, H);
    if (!(vsb = build(vs_src, "vs_5_0")) || !(psb = build(ps_samp, "ps_5_0")))
        return 1;
    params[0].DescriptorTable.NumDescriptorRanges = 1;
    params[0].DescriptorTable.pDescriptorRanges = &r0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges = &r1;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    CK(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsb, &rse));
    CK(ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(rsb), ID3D10Blob_GetBufferSize(rsb),
                                        &IID_ID3D12RootSignature, (void **)&rs));
    pd.pRootSignature = rs;
    pd.VS.pShaderBytecode = ID3D10Blob_GetBufferPointer(vsb);
    pd.VS.BytecodeLength = ID3D10Blob_GetBufferSize(vsb);
    pd.PS.pShaderBytecode = ID3D10Blob_GetBufferPointer(psb);
    pd.PS.BytecodeLength = ID3D10Blob_GetBufferSize(psb);
    pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pd.SampleMask = 0xffffffff;
    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pd.RasterizerState.DepthClipEnable = TRUE;
    pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets = 1;
    pd.RTVFormats[0] = DXGI_FORMAT_R10G10B10A2_UNORM;
    pd.SampleDesc.Count = 1;
    CK(ID3D12Device_CreateGraphicsPipelineState(dev, &pd, &IID_ID3D12PipelineState, (void **)&pso));
    if (!chain)
        setup_chain(dev, q);
    if (sample_q)
        CK(ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&sample_done));
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
        DispatchMessageW(&msg);

    ID3D12Device_GetCopyableFootprints(dev, &rd, 0, 1, 0, &fp, NULL, NULL, &total);
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bd.Width = total;
    bd.Height = 1;
    bd.DepthOrArraySize = 1;
    bd.MipLevels = 1;
    bd.SampleDesc.Count = 1;
    bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    CK(ID3D12Device_CreateCommittedResource(dev, &rbk, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST,
                                            NULL, &IID_ID3D12Resource, (void **)&rb));
    CK(ID3D12Device_CreateDescriptorHeap(dev, &sh, &IID_ID3D12DescriptorHeap, (void **)&hs));
    CK(ID3D12Device_CreateDescriptorHeap(dev, &smh, &IID_ID3D12DescriptorHeap, (void **)&hsm));
    CK(ID3D12Device_CreateDescriptorHeap(dev, &rth, &IID_ID3D12DescriptorHeap, (void **)&hrt));
    hs->lpVtbl->GetCPUDescriptorHandleForHeapStart(hs, &c0);
    hs->lpVtbl->GetGPUDescriptorHandleForHeapStart(hs, &g0);
    hsm->lpVtbl->GetCPUDescriptorHandleForHeapStart(hsm, &c1);
    hsm->lpVtbl->GetGPUDescriptorHandleForHeapStart(hsm, &g1);
    hrt->lpVtbl->GetCPUDescriptorHandleForHeapStart(hrt, &rtv);
    srv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    ID3D12Device_CreateShaderResourceView(dev, srctex, &srv, c0);
    ID3D12Device_CreateSampler(dev, &sd, c1);

    CK(ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator,
                                           (void **)&ca));
    CK(ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, ca, pso,
                                      &IID_ID3D12GraphicsCommandList, (void **)&cl));
    CK(ID3D12GraphicsCommandList_Close(cl));
    while (!InterlockedCompareExchange(&gstop, 0, 0)) {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&msg);
        rt = buffers[IDXGISwapChain3_GetCurrentBackBufferIndex(chain)];
        ID3D12Device_CreateRenderTargetView(dev, rt, NULL, rtv);
        CK(ID3D12CommandAllocator_Reset(ca));
        CK(ID3D12GraphicsCommandList_Reset(cl, ca, pso));
        frame_id++;
        {
            ID3D12DescriptorHeap *heaps[2] = {hs, hsm};
            ID3D12GraphicsCommandList_SetDescriptorHeaps(cl, 2, heaps);
        }
        ID3D12GraphicsCommandList_SetGraphicsRootSignature(cl, rs);
        ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(cl, 0, g0);
        ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(cl, 1, g1);
        ID3D12GraphicsCommandList_RSSetViewports(cl, 1, &vp);
        ID3D12GraphicsCommandList_RSSetScissorRects(cl, 1, &sc);
        b.Transition.pResource = rt;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        ID3D12GraphicsCommandList_ResourceBarrier(cl, 1, &b);
        ID3D12GraphicsCommandList_OMSetRenderTargets(cl, 1, &rtv, FALSE, NULL);
        ID3D12GraphicsCommandList_IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        for (int k = 0; k < repeats; k++)
            ID3D12GraphicsCommandList_DrawInstanced(cl, 3, 1, 0, 0);
        if (frame_id == 60 || frame_id == 200) {
            const FLOAT pink[4] = {1.0f, 0, 1.0f, 1};
            RECT region = {871, 659, 874, 662};
            ID3D12GraphicsCommandList_ClearRenderTargetView(cl, rtv, pink, 1, &region);
        }
        b.Transition.pResource = rt;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        ID3D12GraphicsCommandList_ResourceBarrier(cl, 1, &b);
        dst.pResource = rb;
        dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint = fp;
        src.pResource = rt;
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        src.SubresourceIndex = 0;
        ID3D12GraphicsCommandList_CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        ID3D12GraphicsCommandList_ResourceBarrier(cl, 1, &b);
        CK(ID3D12GraphicsCommandList_Close(cl));

        ID3D12CommandQueue_ExecuteCommandLists(q_exec, 1, (ID3D12CommandList **)&cl);
        if (sample_done) {
            // Present is ordered on q, not q_exec. Hand off the back buffer
            // without synchronizing the independent D3D11 video producer.
            CK(ID3D12CommandQueue_Signal(q_exec, sample_done, frame_id));
            CK(ID3D12CommandQueue_Wait(q, sample_done, frame_id));
        }
        CK(IDXGISwapChain3_Present(chain, 0, 0));
        if (wait_queue(dev, q))
            exit(6);
        if (sample_done && ID3D12Fence_GetCompletedValue(sample_done) < (UINT64)frame_id) {
            LOG("FAIL present queue completed before sample %d\n", frame_id);
            exit(6);
        }

        CK(ID3D12Resource_Map(rb, 0, NULL, (void **)&map));
        int peak = 0, pink = 0;
        long long bright = 0;
        for (UINT y = 0; y < H; y++) {
            UINT32 *row = (UINT32 *)(map + fp.Offset + y * fp.Footprint.RowPitch);
            for (UINT x = 0; x < W; x++) {
                int r = row[x] & 1023, g = (row[x] >> 10) & 1023, b = (row[x] >> 20) & 1023;
                int c = min(r, b) - g;
                if (c > peak)
                    peak = c;
                if (c >= 624 && r >= 780 && b >= 660 && g < 264)
                    pink++;
                bright += g;
            }
        }
        ID3D12Resource_Unmap(rb, 0, NULL);
        int expected = frame_id == 60 || frame_id == 200;
        if (pink != expected * 9)
            badframes++;
        if (expected && pink == 9)
            control++;
        if (bright / (W * H) < 32)
            empty++;
        if (expected || pink)
            LOG("check %d avgG %lld maxDelta %d pink %d expected %d\n", frame_id, bright / (W * H), peak, pink,
                expected * 9);
        if (pink > expected * 9 && pink > maxpink)
            maxpink = pink;
        static long long last;
        if (frame_id > 1 && bright != last)
            changes++;
        last = bright;
    }
    if (sample_done)
        ID3D12Fence_Release(sample_done);
    ID3D12Resource_Release(rb);
    ID3D12GraphicsCommandList_Release(cl);
    ID3D12CommandAllocator_Release(ca);
    ID3D12DescriptorHeap_Release(hrt);
    ID3D12DescriptorHeap_Release(hsm);
    ID3D12DescriptorHeap_Release(hs);
    ID3D12RootSignature_Release(rs);
    ID3D12PipelineState_Release(pso);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);
    ID3D10Blob_Release(rsb);
    return 0;
}

static HANDLE ev_canplay, ev_error, ev_ended;
static HRESULT STDMETHODCALLTYPE n_qi(IMFMediaEngineNotify *This, REFIID riid, void **obj) {
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IMFMediaEngineNotify)) {
        *obj = This;
        return S_OK;
    }
    *obj = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE n_addref(IMFMediaEngineNotify *This) { return 2; }
static ULONG STDMETHODCALLTYPE n_release(IMFMediaEngineNotify *This) { return 1; }
static HRESULT STDMETHODCALLTYPE n_event(IMFMediaEngineNotify *This, DWORD event, DWORD_PTR p1, DWORD p2) {
    if (event == MF_MEDIA_ENGINE_EVENT_CANPLAY)
        SetEvent(ev_canplay);
    if (event == MF_MEDIA_ENGINE_EVENT_ERROR) {
        LOG("EventNotify ERROR (%#llx, %#lx)\n", (unsigned long long)p1, p2);
        SetEvent(ev_error);
    }
    if (event == MF_MEDIA_ENGINE_EVENT_ENDED)
        SetEvent(ev_ended);
    return S_OK;
}
static IMFMediaEngineNotifyVtbl n_vtbl = {n_qi, n_addref, n_release, n_event};
static IMFMediaEngineNotify notify = {&n_vtbl};

static ID3D12Device *dev12;
static ID3D12Resource *tex12;
static ID3D12CommandQueue *q;
static DWORD WINAPI reader(void *data) {
    if (ps_sample(dev12, q, tex12))
        exit(5);
    return 0;
}
static int run_engine(const WCHAR *file) {
    ID3D11Device *dev11 = NULL;
    ID3D11DeviceContext *ctx = NULL;
    ID3D10Multithread *mt;
    IMFDXGIDeviceManager *mgr = NULL;
    UINT token;
    IMFMediaEngineClassFactory *fac;
    IMFAttributes *attr;
    IMFMediaEngine *engine;
    BSTR url;
    ID3D11Texture2D *tex;
    D3D_FEATURE_LEVEL fl;
    DWORD w = 0, hgt = 0, waited, play_start;
    int transfers = 0;
    RECT rect;
    HANDLE h, worker = NULL;
    IDXGIResource *dr;
    D3D11_TEXTURE2D_DESC desc = {0,
                                 0,
                                 1,
                                 1,
                                 DXGI_FORMAT_B8G8R8A8_UNORM,
                                 {1, 0},
                                 D3D11_USAGE_DEFAULT,
                                 D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
                                 0,
                                 D3D11_RESOURCE_MISC_SHARED};
    D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT};
    ev_canplay = CreateEventA(NULL, TRUE, FALSE, NULL);
    ev_error = CreateEventA(NULL, TRUE, FALSE, NULL);
    ev_ended = CreateEventA(NULL, TRUE, FALSE, NULL);
    CK(CoCreateInstance(&CLSID_MFMediaEngineClassFactory, NULL, CLSCTX_INPROC_SERVER,
                        &IID_IMFMediaEngineClassFactory, (void **)&fac));
    CK(MFCreateAttributes(&attr, 3));
    CK(IMFAttributes_SetUnknown(attr, &MF_MEDIA_ENGINE_CALLBACK, (IUnknown *)&notify));
    CK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL,
                         D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, NULL, 0,
                         D3D11_SDK_VERSION, &dev11, &fl, &ctx));
    CK(ID3D11Device_QueryInterface(dev11, &IID_ID3D10Multithread, (void **)&mt));
    ID3D10Multithread_SetMultithreadProtected(mt, TRUE);
    CK(MFCreateDXGIDeviceManager(&token, &mgr));
    CK(IMFDXGIDeviceManager_ResetDevice(mgr, (IUnknown *)dev11, token));
    CK(IMFAttributes_SetUnknown(attr, &MF_MEDIA_ENGINE_DXGI_MANAGER, (IUnknown *)mgr));
    CK(IMFAttributes_SetUINT32(attr, &MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM));
    CK(IMFMediaEngineClassFactory_CreateInstance(fac, 0, attr, &engine));
    IMFMediaEngine_SetMuted(engine, TRUE);
    if (!(url = SysAllocString(file)))
        return 3;
    CK(IMFMediaEngine_SetSource(engine, url));
    waited = WaitForMultipleObjects(2, (HANDLE[]){ev_canplay, ev_error}, FALSE, 30000);
    LOG("SetSource -> %s\n", waited == 0 ? "CANPLAY" : waited == 1 ? "ERROR" : "timeout");
    if (waited != 0)
        return 2;
    CK(IMFMediaEngine_GetNativeVideoSize(engine, &w, &hgt));
    LOG("video %lux%lu\n", w, hgt);
    desc.Width = w;
    desc.Height = hgt;
    CK(ID3D11Device_CreateTexture2D(dev11, &desc, NULL, &tex));
    CK(ID3D11Texture2D_QueryInterface(tex, &IID_IDXGIResource, (void **)&dr));
    CK(IDXGIResource_GetSharedHandle(dr, &h));
    CK(D3D12CreateDevice(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev12));
    CK(ID3D12Device_OpenSharedHandle(dev12, h, &IID_ID3D12Resource, (void **)&tex12));
    CK(ID3D12Device_CreateCommandQueue(dev12, &qd, &IID_ID3D12CommandQueue, (void **)&q));
    {
        const char *dual = getenv("MF_DUAL_QUEUE");
        if (dual && dual[0] == '1') {
            CK(ID3D12Device_CreateCommandQueue(dev12, &qd, &IID_ID3D12CommandQueue, (void **)&sample_q));
            LOG("dual queue: sampling on a separate DIRECT queue\n");
        }
    }
    CK(IMFMediaEngine_Play(engine));
    SetRect(&rect, 0, 0, w, hgt);
    play_start = GetTickCount();
    while (transfers < maxWrites && GetTickCount() - play_start < 60000 && WaitForSingleObject(ev_ended, 0)) {
        LONGLONG pts;
        if (IMFMediaEngine_OnVideoStreamTick(engine, &pts) == S_OK) {
            CK(IMFMediaEngine_TransferVideoFrame(engine, (IUnknown *)tex, NULL, &rect, NULL));
            ID3D11DeviceContext_Flush(ctx);
            if (!transfers && !(worker = CreateThread(NULL, 0, reader, NULL, 0, NULL)))
                return 7;
            transfers++;
        }
        Sleep(2);
    }
    InterlockedExchange(&gstop, 1);
    if (!worker || WaitForSingleObject(worker, 10000) != WAIT_OBJECT_0)
        return 7;
    if (sample_q)
        ID3D12CommandQueue_Release(sample_q);
    IMFMediaEngine_Shutdown(engine);
    IMFMediaEngine_Release(engine);
    SysFreeString(url);
    LOG("transfers %d rendered %d bad %u maxPink %d controls %u changes %d empty %u\n", transfers, frame_id,
        badframes, maxpink, control, changes, empty);
    return transfers == maxWrites && control == 2 && !empty && changes >= 10 ? (badframes ? 4 : 0) : 3;
}
int wmain(int argc, WCHAR **argv) {
    if (argc < 2 || argc > 4)
        return 2;
    maxWrites = argc >= 3 ? _wtoi(argv[2]) : 380;
    repeats = argc >= 4 ? _wtoi(argv[3]) : 16;
    if (maxWrites <= 0 || repeats <= 0 || repeats > 64)
        return 2;
    t0 = GetTickCount();
    {
        const char *marker = getenv("MF_LOAD_MARKER");
        if (marker && marker[0] && !LoadLibraryA(marker)) return 9;
    }
    CK(CoInitializeEx(NULL, COINIT_MULTITHREADED));
    HMODULE compiler = LoadLibraryW(L"d3dcompiler_47.dll");
    if (!compiler || !(compile = (pD3DCompile)(void *)GetProcAddress(compiler, "D3DCompile")))
        return 3;
    CK(MFStartup(MF_VERSION, MFSTARTUP_FULL));
    int rc = run_engine(argv[1]);
    LOG("RESULT %s\n", rc == 4 ? "FLASH" : rc ? "INCOMPLETE" : "PASS");
    return rc;
}
