#define WIN32_LEAN_AND_MEAN
#include "d3d12_hook.h"
#include "../features/menu.h"

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <vector>

#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx12.h>
#include <MinHook.h>
#include "../utils/comptr.h"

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
        sc->GetBuffer(i, IID_PPV_ARGS(&g_frames[i].rt));
        g_device->CreateRenderTargetView(g_frames[i].rt.Get(), nullptr, rtvHandle);
        g_frames[i].rtv   = rtvHandle;
        rtvHandle.ptr    += rtvStride;

        if (!g_frames[i].alloc)
            g_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&g_frames[i].alloc));
    }
}

static void init_imgui(IDXGISwapChain3* sc) {
    g_queue->GetDevice(IID_PPV_ARGS(&g_device));

    DXGI_SWAP_CHAIN_DESC desc{};
    sc->GetDesc(&desc);
    g_hwnd = desc.OutputWindow;

    // One SRV descriptor for ImGui's font texture
    D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
    srvDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors = 1;
    srvDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    g_device->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&g_srvHeap));

    create_rtvs(sc);

    g_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
        g_frames[0].alloc.Get(), nullptr, IID_PPV_ARGS(&g_cmdList));
    g_cmdList->Close();

    g_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence));
    g_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename  = nullptr;
    ImGui::StyleColorsDark();

    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX12_Init(
        g_device.Get(),
        static_cast<int>(desc.BufferCount),
        desc.BufferDesc.Format,
        g_srvHeap.Get(),
        g_srvHeap->GetCPUDescriptorHandleForHeapStart(),
        g_srvHeap->GetGPUDescriptorHandleForHeapStart()
    );

    g_origWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(hooked_wnd_proc))
    );

    g_inited = true;
}

// ---- ExecuteCommandLists hook — only to capture the game's command queue ----
static void WINAPI hooked_exec_cmd_lists(ID3D12CommandQueue* self,
                                          UINT count,
                                          ID3D12CommandList* const* lists) {
    if (!g_queue)
        g_queue = self;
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
static HRESULT WINAPI hooked_present(IDXGISwapChain3* sc, UINT syncInterval, UINT flags) {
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

    // Ensure the GPU has finished its last use of this frame's allocator
    wait_for_frame(frameIdx);

    frame.alloc->Reset();
    g_cmdList->Reset(frame.alloc.Get(), nullptr);

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource   = frame.rt.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
    g_cmdList->ResourceBarrier(1, &barrier);

    g_cmdList->OMSetRenderTargets(1, &frame.rtv, FALSE, nullptr);
    g_cmdList->SetDescriptorHeaps(1, g_srvHeap.GetAddressOf());

    ImGui_ImplDX12_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    features::menu::render();

    ImGui::Render();
    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), g_cmdList.Get());

    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_PRESENT;
    g_cmdList->ResourceBarrier(1, &barrier);
    g_cmdList->Close();

    // Use the trampoline directly so we don't recurse through our own hook
    ID3D12CommandList* cmdLists[] = { g_cmdList.Get() };
    oExecCmdLists(g_queue, 1, cmdLists);

    // Record fence value so next use of this frame slot waits correctly
    g_queue->Signal(g_fence.Get(), ++g_fenceVal);
    g_frameFenceVals[frameIdx] = g_fenceVal;

    return oPresent(sc, syncInterval, flags);
}

// ---- vtable target discovery ----
static bool get_vtable_targets(void** outPresent, void** outResize, void** outExecCmdLists) {
    WNDCLASSEXW wc{sizeof(WNDCLASSEXW)};
    wc.lpfnWndProc   = DefWindowProcW;
    wc.lpszClassName = L"_a9d";
    wc.hInstance     = GetModuleHandleW(nullptr);
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, L"_a9d", nullptr, WS_OVERLAPPEDWINDOW,
                                0, 0, 8, 8, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) return false;

    auto cleanup = [&] {
        DestroyWindow(hwnd);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
    };

    ComPtr<ID3D12Device> device;
    if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))))
    { cleanup(); return false; }

    D3D12_COMMAND_QUEUE_DESC cqDesc{};
    ComPtr<ID3D12CommandQueue> cmdQueue;
    device->CreateCommandQueue(&cqDesc, IID_PPV_ARGS(&cmdQueue));

    ComPtr<IDXGIFactory4> factory;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))))
    { cleanup(); return false; }

    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.BufferCount  = 2;
    scDesc.Width        = 8;
    scDesc.Height       = 8;
    scDesc.Format       = DXGI_FORMAT_R8G8B8A8_UNORM;
    scDesc.BufferUsage  = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.SampleDesc   = { 1, 0 };
    scDesc.SwapEffect   = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    ComPtr<IDXGISwapChain1> sc1;
    if (FAILED(factory->CreateSwapChainForHwnd(cmdQueue.Get(), hwnd, &scDesc, nullptr, nullptr, &sc1)))
    { cleanup(); return false; }

    ComPtr<IDXGISwapChain3> sc;
    if (FAILED(sc1->QueryInterface(IID_PPV_ARGS(sc.GetAddressOf()))))
    { cleanup(); return false; }

    // Vtable layout — see IDXGISwapChain and ID3D12CommandQueue docs
    void** scVT = *reinterpret_cast<void***>(sc.Get());
    void** cqVT = *reinterpret_cast<void***>(cmdQueue.Get());
    *outPresent       = scVT[8];   // IDXGISwapChain::Present
    *outResize        = scVT[13];  // IDXGISwapChain::ResizeBuffers
    *outExecCmdLists  = cqVT[10];  // ID3D12CommandQueue::ExecuteCommandLists

    cleanup();
    return true;
}

// ---- public API ----
bool hook::d3d12::init() {
    void *presentTarget, *resizeTarget, *execTarget;
    if (!get_vtable_targets(&presentTarget, &resizeTarget, &execTarget))
        return false;

    MH_Initialize();
    MH_CreateHook(presentTarget, reinterpret_cast<void*>(hooked_present),        reinterpret_cast<void**>(&oPresent));
    MH_CreateHook(resizeTarget,  reinterpret_cast<void*>(hooked_resize_buffers), reinterpret_cast<void**>(&oResizeBuffers));
    MH_CreateHook(execTarget,    reinterpret_cast<void*>(hooked_exec_cmd_lists), reinterpret_cast<void**>(&oExecCmdLists));
    MH_EnableHook(MH_ALL_HOOKS);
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
