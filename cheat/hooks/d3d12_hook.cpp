#define WIN32_LEAN_AND_MEAN
#include "d3d12_hook.h"
#include "../features/menu.h"
#include "../features/speedhack.h"
#include "../game/race.h"
#include "../utils/memory.h"

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <vector>
#include <stdarg.h>
#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx12.h>
#include <MinHook.h>
#include "../utils/comptr.h"

extern HANDLE g_logFile;
static void dbg(const char* fmt, ...) {
    if (g_logFile == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st; GetLocalTime(&st);
    char ts[24]; wsprintfA(ts, "[%02d:%02d:%02d.%03d] ",
        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    char buf[512];
    va_list ap; va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    DWORD w;
    WriteFile(g_logFile, ts,  lstrlenA(ts),  &w, nullptr);
    WriteFile(g_logFile, buf, lstrlenA(buf), &w, nullptr);
}

// ---- typedefs ----
using Present_t      = HRESULT(WINAPI*)(IDXGISwapChain3*, UINT, UINT);
using ResizeBuffers_t = HRESULT(WINAPI*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using ExecCmdLists_t = void(WINAPI*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

static Present_t       oPresent       = nullptr;
static ResizeBuffers_t oResizeBuffers = nullptr;
static ExecCmdLists_t  oExecCmdLists  = nullptr;

// ---- captured game objects ----
static ID3D12CommandQueue* g_queue  = nullptr;
static bool                g_inited = false;
static bool                g_needRebuild = false;

// ---- our D3D12 resources ----
struct FrameCtx {
    ComPtr<ID3D12CommandAllocator> alloc;
    ComPtr<ID3D12Resource>         rt;
    D3D12_CPU_DESCRIPTOR_HANDLE    rtv{};
};

static std::vector<FrameCtx>             g_frames;
static std::vector<UINT64>               g_frameFenceVals;
static ComPtr<ID3D12Device>              g_device;
static ComPtr<ID3D12GraphicsCommandList> g_cmdList;
static ComPtr<ID3D12DescriptorHeap>      g_rtvHeap;
static ComPtr<ID3D12DescriptorHeap>      g_srvHeap;
static ComPtr<ID3D12Fence>               g_fence;
static HANDLE                            g_fenceEvent = nullptr;
static UINT64                            g_fenceVal   = 0;
static HWND                              g_hwnd       = nullptr;
static WNDPROC                           g_origWndProc = nullptr;

// ---- win32 input forwarding ----
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static LRESULT WINAPI hooked_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp))
        return true;
    return CallWindowProcW(g_origWndProc, hwnd, msg, wp, lp);
}

// ---- helpers ----
static void wait_for_frame(UINT frameIdx) {
    if (!g_fence || !g_fenceEvent) return;
    UINT64 required = g_frameFenceVals[frameIdx];
    if (g_fence->GetCompletedValue() < required) {
        g_fence->SetEventOnCompletion(required, g_fenceEvent);
        WaitForSingleObject(g_fenceEvent, INFINITE);
    }
}

static void flush_gpu() {
    // Stall until all queued work is done; only used during init/shutdown.
    g_queue->Signal(g_fence.Get(), ++g_fenceVal);
    g_fence->SetEventOnCompletion(g_fenceVal, g_fenceEvent);
    WaitForSingleObject(g_fenceEvent, INFINITE);
    for (auto& v : g_frameFenceVals) v = 0;
}

static void create_rtvs(IDXGISwapChain3* sc) {
    DXGI_SWAP_CHAIN_DESC desc{};
    sc->GetDesc(&desc);
    UINT bufCount = desc.BufferCount;
    dbg("[rtv] bufCount=%u\n", bufCount);

    g_rtvHeap.Reset();

    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
    rtvDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = bufCount;
    g_device->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&g_rtvHeap));

    UINT rtvStride = g_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    auto rtvHandle = g_rtvHeap->GetCPUDescriptorHandleForHeapStart();

    g_frames.resize(bufCount);
    g_frameFenceVals.resize(bufCount, 0);

    for (UINT i = 0; i < bufCount; i++) {
        HRESULT hr = sc->GetBuffer(i, IID_PPV_ARGS(&g_frames[i].rt));
        dbg("[rtv] GetBuffer[%u] hr=%08lx  rt=%p\n", i, hr, g_frames[i].rt.Get());
        if (FAILED(hr)) return;
        g_device->CreateRenderTargetView(g_frames[i].rt.Get(), nullptr, rtvHandle);
        g_frames[i].rtv   = rtvHandle;
        rtvHandle.ptr    += rtvStride;

        if (!g_frames[i].alloc) {
            hr = g_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&g_frames[i].alloc));
            dbg("[rtv] CreateCommandAllocator[%u] hr=%08lx\n", i, hr);
        }
    }
}

static void init_imgui(IDXGISwapChain3* sc) {
    dbg("[imgui] init start\n");

    HRESULT hr = g_queue->GetDevice(IID_PPV_ARGS(&g_device));
    dbg("[imgui] GetDevice hr=%08lx  dev=%p\n", hr, g_device.Get());
    if (FAILED(hr) || !g_device) return;

    DXGI_SWAP_CHAIN_DESC desc{};
    sc->GetDesc(&desc);
    g_hwnd = desc.OutputWindow;
    dbg("[imgui] hwnd=%p  fmt=%u  bufs=%u\n", g_hwnd, desc.BufferDesc.Format, desc.BufferCount);

    D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
    srvDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors = 1;
    srvDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    hr = g_device->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&g_srvHeap));
    dbg("[imgui] CreateDescriptorHeap(SRV) hr=%08lx\n", hr);
    if (FAILED(hr)) return;

    create_rtvs(sc);
    dbg("[imgui] create_rtvs done  frames=%d\n", (int)g_frames.size());

    hr = g_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
        g_frames[0].alloc.Get(), nullptr, IID_PPV_ARGS(&g_cmdList));
    dbg("[imgui] CreateCommandList hr=%08lx\n", hr);
    if (FAILED(hr)) return;
    g_cmdList->Close();

    hr = g_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence));
    dbg("[imgui] CreateFence hr=%08lx\n", hr);
    if (FAILED(hr)) return;
    g_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    dbg("[imgui] ImGui::CreateContext\n");
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename  = nullptr;
    ImGui::StyleColorsDark();

    dbg("[imgui] ImGui_ImplWin32_Init hwnd=%p\n", g_hwnd);
    ImGui_ImplWin32_Init(g_hwnd);

    ImGui_ImplDX12_InitInfo dx12Info{};
    dx12Info.Device             = g_device.Get();
    dx12Info.CommandQueue       = g_queue;  // required for font texture upload
    dx12Info.NumFramesInFlight  = static_cast<int>(desc.BufferCount);
    dx12Info.RTVFormat          = desc.BufferDesc.Format;
    dx12Info.DSVFormat          = DXGI_FORMAT_UNKNOWN;
    dx12Info.SrvDescriptorHeap  = g_srvHeap.Get();
    dx12Info.LegacySingleSrvCpuDescriptor = g_srvHeap->GetCPUDescriptorHandleForHeapStart();
    dx12Info.LegacySingleSrvGpuDescriptor = g_srvHeap->GetGPUDescriptorHandleForHeapStart();
    bool dx12ok = ImGui_ImplDX12_Init(&dx12Info);
    dbg("[imgui] ImGui_ImplDX12_Init returned %d\n", dx12ok);
    if (!dx12ok) return;

    dbg("[imgui] SetWindowLongPtrW\n");
    g_origWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(hooked_wnd_proc))
    );

    g_inited = true;
    dbg("[imgui] init complete\n");
}

// ---- ExecuteCommandLists hook — only to capture the game's command queue ----
static void WINAPI hooked_exec_cmd_lists(ID3D12CommandQueue* self,
                                          UINT count,
                                          ID3D12CommandList* const* lists) {
    if (!g_queue) {
        g_queue = self;
        dbg("[hook] ExecCmdLists fired, queue captured: %p\n", self);
    }
    oExecCmdLists(self, count, lists);
}

// ---- ResizeBuffers hook ----
static HRESULT WINAPI hooked_resize_buffers(IDXGISwapChain3* sc,
                                             UINT bufCount, UINT w, UINT h,
                                             DXGI_FORMAT fmt, UINT flags) {
    if (g_inited) {
        for (auto& f : g_frames) f.rt.Reset();
        flush_gpu();
        g_needRebuild = true;
    }
    return oResizeBuffers(sc, bufCount, w, h, fmt, flags);
}

// ---- Present hook ----
static int g_presentCount = 0;
static HRESULT WINAPI hooked_present(IDXGISwapChain3* sc, UINT syncInterval, UINT flags) {
    if (++g_presentCount <= 3)
        dbg("[hook] Present fired #%d  sc=%p  queue=%p  inited=%d\n",
            g_presentCount, sc, g_queue, g_inited);
    if (!g_inited && g_queue)
        init_imgui(sc);

    if (!g_inited)
        return oPresent(sc, syncInterval, flags);

    if (g_needRebuild) {
        create_rtvs(sc);
        g_needRebuild = false;
    }

    UINT frameIdx = sc->GetCurrentBackBufferIndex();
    auto& frame   = g_frames[frameIdx];
    if (g_presentCount <= 3)
        dbg("[render] frameIdx=%u  alloc=%p  rt=%p\n",
            frameIdx, frame.alloc.Get(), frame.rt.Get());

    wait_for_frame(frameIdx);

    HRESULT rhr;
    rhr = frame.alloc->Reset();
    if (g_presentCount <= 3) dbg("[render] alloc->Reset hr=%08lx\n", rhr);
    rhr = g_cmdList->Reset(frame.alloc.Get(), nullptr);
    if (g_presentCount <= 3) dbg("[render] cmdList->Reset hr=%08lx\n", rhr);

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource   = frame.rt.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
    g_cmdList->ResourceBarrier(1, &barrier);
    if (g_presentCount <= 3) dbg("[render] ResourceBarrier(PRESENT->RT) done\n");

    g_cmdList->OMSetRenderTargets(1, &frame.rtv, FALSE, nullptr);
    g_cmdList->SetDescriptorHeaps(1, g_srvHeap.GetAddressOf());
    if (g_presentCount <= 3) dbg("[render] SetDescriptorHeaps done\n");

    ImGui_ImplDX12_NewFrame();
    if (g_presentCount <= 3) dbg("[render] DX12_NewFrame done\n");
    ImGui_ImplWin32_NewFrame();
    if (g_presentCount <= 3) dbg("[render] Win32_NewFrame done\n");
    ImGui::NewFrame();
    if (g_presentCount <= 3) dbg("[render] NewFrame done\n");

    if (features::tokens::enabled)
        features::tokens::tick(mem::module_base());

    features::menu::render();
    if (g_presentCount <= 3) dbg("[render] menu::render done\n");

    ImGui::Render();
    if (g_presentCount <= 3) dbg("[render] ImGui::Render done\n");
    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), g_cmdList.Get());
    if (g_presentCount <= 3) dbg("[render] RenderDrawData done\n");

    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_PRESENT;
    g_cmdList->ResourceBarrier(1, &barrier);
    if (g_presentCount <= 3) dbg("[render] ResourceBarrier(RT->PRESENT) done\n");
    rhr = g_cmdList->Close();
    if (g_presentCount <= 3) dbg("[render] cmdList->Close hr=%08lx\n", rhr);

    // Use the trampoline directly so we don't recurse through our own hook
    ID3D12CommandList* cmdLists[] = { g_cmdList.Get() };
    oExecCmdLists(g_queue, 1, cmdLists);
    if (g_presentCount <= 3) dbg("[render] oExecCmdLists done\n");

    g_queue->Signal(g_fence.Get(), ++g_fenceVal);
    g_frameFenceVals[frameIdx] = g_fenceVal;
    if (g_presentCount <= 3) dbg("[render] Signal done, calling oPresent\n");

    return oPresent(sc, syncInterval, flags);
}

// ---- vtable target discovery ----
static bool get_vtable_targets(void** outPresent, void** outResize, void** outExecCmdLists) {
    // Use the WARP (software) adapter so we never touch the same GPU adapter the game
    // is already using. Creating a second D3D12 device on the same hardware adapter
    // triggers DXGI_ERROR_DEVICE_REMOVED on the game's device, causing a clean exit.
    ComPtr<IDXGIFactory4> factory;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))))
        return false;

    ComPtr<IDXGIAdapter> warpAdapter;
    if (FAILED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warpAdapter))))
        return false;

    ComPtr<ID3D12Device> device;
    if (FAILED(D3D12CreateDevice(warpAdapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))))
        return false;

    D3D12_COMMAND_QUEUE_DESC cqDesc{};
    ComPtr<ID3D12CommandQueue> cmdQueue;
    if (FAILED(device->CreateCommandQueue(&cqDesc, IID_PPV_ARGS(&cmdQueue))))
        return false;

    // CreateSwapChainForComposition needs no HWND, so we never call CreateWindowExW.
    // Games commonly install WH_CBT hooks to detect injected-DLL window creation;
    // skipping the window sidesteps that check entirely.
    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.Width       = 8;
    scDesc.Height      = 8;
    scDesc.Format      = DXGI_FORMAT_R8G8B8A8_UNORM;
    scDesc.SampleDesc  = { 1, 0 };
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.BufferCount = 2;
    scDesc.SwapEffect  = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    ComPtr<IDXGISwapChain1> sc1;
    if (FAILED(factory->CreateSwapChainForComposition(cmdQueue.Get(), &scDesc, nullptr, &sc1)))
        return false;

    ComPtr<IDXGISwapChain3> sc;
    if (FAILED(sc1->QueryInterface(IID_PPV_ARGS(&sc))))
        return false;

    void** scVT = *reinterpret_cast<void***>(sc.Get());
    void** cqVT = *reinterpret_cast<void***>(cmdQueue.Get());
    *outPresent      = scVT[8];   // IDXGISwapChain::Present
    *outResize       = scVT[13];  // IDXGISwapChain::ResizeBuffers
    *outExecCmdLists = cqVT[10];  // ID3D12CommandQueue::ExecuteCommandLists

    return true;
}

// ---- public API ----
bool hook::d3d12::init(const VtableHints* hints) {
    void *presentTarget, *resizeTarget, *execTarget;
    if (hints && hints->present && hints->resize_buffers && hints->exec_cmd_lists) {
        dbg("[init] using pre-discovered vtable hints\n");
        presentTarget = hints->present;
        resizeTarget  = hints->resize_buffers;
        execTarget    = hints->exec_cmd_lists;
    } else {
        dbg("[init] running in-process vtable discovery\n");
        if (!get_vtable_targets(&presentTarget, &resizeTarget, &execTarget)) {
            dbg("[init] vtable discovery FAILED\n");
            return false;
        }
    }
    dbg("[init] present=%p  resize=%p  exec=%p\n", presentTarget, resizeTarget, execTarget);

    MH_Initialize();
    game::install_hooks();
    MH_STATUS s1 = MH_CreateHook(presentTarget, reinterpret_cast<void*>(hooked_present),        reinterpret_cast<void**>(&oPresent));
    MH_STATUS s2 = MH_CreateHook(resizeTarget,  reinterpret_cast<void*>(hooked_resize_buffers), reinterpret_cast<void**>(&oResizeBuffers));
    MH_STATUS s3 = MH_CreateHook(execTarget,    reinterpret_cast<void*>(hooked_exec_cmd_lists), reinterpret_cast<void**>(&oExecCmdLists));
    MH_STATUS s4 = MH_EnableHook(MH_ALL_HOOKS);
    dbg("[init] MH_CreateHook: present=%d resize=%d exec=%d  EnableAll=%d\n", s1, s2, s3, s4);
    return true;
}

void hook::d3d12::shutdown() {
    MH_DisableHook(MH_ALL_HOOKS);
    Sleep(100); // let any in-flight hook calls finish

    if (g_inited) {
        SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
        flush_gpu();
        ImGui_ImplDX12_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        CloseHandle(g_fenceEvent);
    }

    MH_Uninitialize();
}
