#include "d3d12_hook.h"
#include "../features/config.h"
#include "../features/menu.h"
#include "../features/features.h"
#include "../game/race.h"
#include "../utils/log.h"
#include "../utils/hookguard.h"
#include "../utils/hotkeys.h"

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <string>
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
// Owned, not borrowed: the game can destroy and recreate its queue after a
// device-lost recovery, and calling into the freed one would crash the render
// thread. Re-captured on every direct-queue ExecuteCommandLists so a recreated
// queue is picked up automatically.
static ComPtr<ID3D12CommandQueue> g_queue;
static IDXGISwapChain3*  g_init_sc = nullptr;   // identity only, never dereferenced
static bool              g_inited = false;
static bool              g_needRebuild = false;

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

static bool is_input_msg(UINT msg) {
    return (msg >= WM_KEYFIRST   && msg <= WM_KEYLAST)   ||
           (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) ||
            msg == WM_CHAR || msg == WM_SETCURSOR;
}

static LRESULT WINAPI hooked_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    // Into the drain set: shutdown must not free ImGui's Win32 backend data
    // while a message is still inside the handler below.
    hookguard::Scope guard;

    // Before ImGui, which may consume the message.
    hotkeys::on_message(msg, wp, lp);

    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp))
        return 1;

    // Keep menu interaction out of the game, but only what actually belongs to
    // the menu.
    //
    // WantCaptureKeyboard is the wrong test: it is true for as long as an ImGui
    // window is focused, so gating on it swallowed every keystroke while the menu
    // was open — including the accelerate key. WantTextInput is true only while a
    // text field is being typed into, which is the only time the game genuinely
    // must not see the keys.
    if (features::menu::visible && ImGui::GetCurrentContext() && is_input_msg(msg)) {
        ImGuiIO& io = ImGui::GetIO();
        bool mouse = (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || msg == WM_SETCURSOR;
        if (mouse ? io.WantCaptureMouse : io.WantTextInput)
            return 1;
    }

    return CallWindowProcW(g_origWndProc, hwnd, msg, wp, lp);
}

// The game's splash screen subclasses the main window and, on closing, writes back
// the procedure it saved. A hook installed in between would be dropped with it.
static void hook_wnd_proc_after_splash() {
    if (g_origWndProc || FindWindowExA(g_hwnd, nullptr, "SplashChildWindow", nullptr))
        return;

    g_origWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(hooked_wnd_proc))
    );
    if (g_origWndProc) {
        hotkeys::window_hooked = true;
        logger::write("[imgui] input hook installed, previous WndProc=%p\n", g_origWndProc);
    }
}

// ---- helpers ----
// False when the fence did not signal in time. A lost device or a wedged queue
// would otherwise park the render thread here forever, holding the hookguard
// count above zero and stalling shutdown forever with it.
static bool wait_for_frame(UINT frameIdx) {
    if (!g_fence || !g_fenceEvent) return true;
    if (frameIdx >= g_frameFenceVals.size()) return true;
    UINT64 required = g_frameFenceVals[frameIdx];
    if (g_fence->GetCompletedValue() >= required) return true;
    if (FAILED(g_fence->SetEventOnCompletion(required, g_fenceEvent))) return false;
    return WaitForSingleObject(g_fenceEvent, 1000) == WAIT_OBJECT_0;
}

static bool flush_gpu() {
    // Stall until all queued work is done; only used during init/shutdown.
    if (!g_queue || !g_fence || !g_fenceEvent) return false;
    if (FAILED(g_queue->Signal(g_fence.Get(), ++g_fenceVal))) return false;
    if (FAILED(g_fence->SetEventOnCompletion(g_fenceVal, g_fenceEvent))) return false;
    if (WaitForSingleObject(g_fenceEvent, 2000) != WAIT_OBJECT_0) return false;
    for (auto& v : g_frameFenceVals) v = 0;
    return true;
}

static void create_rtvs(IDXGISwapChain3* sc) {
    DXGI_SWAP_CHAIN_DESC desc{};
    sc->GetDesc(&desc);
    UINT bufCount = desc.BufferCount;
    logger::write("[rtv] bufCount=%u\n", bufCount);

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
        logger::write("[rtv] GetBuffer[%u] hr=%08lx  rt=%p\n", i, hr, g_frames[i].rt.Get());
        if (FAILED(hr)) return;
        g_device->CreateRenderTargetView(g_frames[i].rt.Get(), nullptr, rtvHandle);
        g_frames[i].rtv   = rtvHandle;
        rtvHandle.ptr    += rtvStride;

        if (!g_frames[i].alloc) {
            hr = g_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&g_frames[i].alloc));
            logger::write("[rtv] CreateCommandAllocator[%u] hr=%08lx\n", i, hr);
        }
    }
}

static void init_imgui(IDXGISwapChain3* sc) {
    logger::write("[imgui] init start\n");

    // A failed attempt leaves half-built state behind; clearing it up front
    // keeps retries from leaking a device, heap or fence each time.
    g_device.Reset();
    g_srvHeap.Reset();
    g_cmdList.Reset();
    g_fence.Reset();
    g_rtvHeap.Reset();
    g_frames.clear();
    g_frameFenceVals.clear();

    HRESULT hr = g_queue->GetDevice(IID_PPV_ARGS(&g_device));
    logger::write("[imgui] GetDevice hr=%08lx  dev=%p\n", hr, g_device.Get());
    if (FAILED(hr) || !g_device) return;

    DXGI_SWAP_CHAIN_DESC desc{};
    sc->GetDesc(&desc);
    g_hwnd = desc.OutputWindow;
    logger::write("[imgui] hwnd=%p  fmt=%u  bufs=%u\n", g_hwnd, desc.BufferDesc.Format, desc.BufferCount);

    D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
    srvDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors = 1;
    srvDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    hr = g_device->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&g_srvHeap));
    logger::write("[imgui] CreateDescriptorHeap(SRV) hr=%08lx\n", hr);
    if (FAILED(hr)) return;

    create_rtvs(sc);
    logger::write("[imgui] create_rtvs done  frames=%d\n", (int)g_frames.size());
    if (g_frames.empty() || !g_frames[0].alloc) {
        logger::write("[imgui] no usable frame contexts, aborting init\n");
        return;
    }

    hr = g_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
        g_frames[0].alloc.Get(), nullptr, IID_PPV_ARGS(&g_cmdList));
    logger::write("[imgui] CreateCommandList hr=%08lx\n", hr);
    if (FAILED(hr)) return;
    g_cmdList->Close();

    hr = g_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence));
    logger::write("[imgui] CreateFence hr=%08lx\n", hr);
    if (FAILED(hr)) return;
    if (!g_fenceEvent) g_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    logger::write("[imgui] ImGui::CreateContext\n");
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    // Deliberately NOT enabling ImGuiConfigFlags_NavEnableKeyboard: it makes ImGui
    // claim the keyboard whenever a window is focused, which in an overlay means
    // taking the arrow keys, space and WASD away from the game that is still
    // running underneath. The menu is driven with the mouse.
    // ImGui would overwrite a shared file, so config saves the layout with the settings.
    io.IniFilename  = nullptr;
    if (const std::string& layout = features::config::window_layout; !layout.empty())
        ImGui::LoadIniSettingsFromMemory(layout.data(), layout.size());
    ImGui::StyleColorsDark();

    logger::write("[imgui] ImGui_ImplWin32_Init hwnd=%p\n", g_hwnd);
    ImGui_ImplWin32_Init(g_hwnd);

    ImGui_ImplDX12_InitInfo dx12Info{};
    dx12Info.Device             = g_device.Get();
    dx12Info.CommandQueue       = g_queue.Get();  // required for font texture upload
    dx12Info.NumFramesInFlight  = static_cast<int>(desc.BufferCount);
    dx12Info.RTVFormat          = desc.BufferDesc.Format;
    dx12Info.DSVFormat          = DXGI_FORMAT_UNKNOWN;
    dx12Info.SrvDescriptorHeap  = g_srvHeap.Get();
    dx12Info.LegacySingleSrvCpuDescriptor = g_srvHeap->GetCPUDescriptorHandleForHeapStart();
    dx12Info.LegacySingleSrvGpuDescriptor = g_srvHeap->GetGPUDescriptorHandleForHeapStart();
    bool dx12ok = ImGui_ImplDX12_Init(&dx12Info);
    logger::write("[imgui] ImGui_ImplDX12_Init returned %d\n", dx12ok);
    if (!dx12ok) {
        // The context and its Win32 backend data would leak on every retry.
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        return;
    }

    g_init_sc = sc;
    g_inited  = true;
    logger::write("[imgui] init complete\n");
}

// ---- ExecuteCommandLists hook — only to capture the game's command queue ----
static void WINAPI hooked_exec_cmd_lists(ID3D12CommandQueue* self,
                                          UINT count,
                                          ID3D12CommandList* const* lists) {
    hookguard::Scope guard;
    // Only a DIRECT queue can present. Games also submit on COPY/COMPUTE queues,
    // and capturing one of those would make every later Signal/ExecuteCommandLists
    // land on the wrong queue.
    if (self->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT && g_queue.Get() != self) {
        g_queue = self;   // holds a reference; releases the previous capture
        logger::write("[hook] direct queue captured: %p\n", self);
    }
    oExecCmdLists(self, count, lists);
}

// ---- ResizeBuffers hook ----
static HRESULT WINAPI hooked_resize_buffers(IDXGISwapChain3* sc,
                                             UINT bufCount, UINT w, UINT h,
                                             DXGI_FORMAT fmt, UINT flags) {
    hookguard::Scope guard;
    // Only our own chain: a second window resizing must not drop our render
    // targets, and the rebuild in Present must not run against its buffers.
    if (g_inited && sc == g_init_sc) {
        for (auto& f : g_frames) f.rt.Reset();
        flush_gpu();
        g_needRebuild = true;
    }
    return oResizeBuffers(sc, bufCount, w, h, fmt, flags);
}

// ---- Present hook ----
static int  g_presentCount  = 0;
static int  g_fenceTimeouts = 0;    // consecutive; one good frame resets it
static bool g_render_dead   = false;
static HRESULT WINAPI hooked_present(IDXGISwapChain3* sc, UINT syncInterval, UINT flags) {
    hookguard::Scope guard;
    if (++g_presentCount <= 3)
        logger::write("[hook] Present fired #%d  sc=%p  queue=%p  inited=%d\n",
            g_presentCount, sc, g_queue.Get(), g_inited);
    // init_imgui bails out on any failed D3D call. Retrying it every frame would
    // leak a device/heap per frame, so give it a bounded number of attempts.
    static int s_initAttempts = 0;
    if (!g_inited && g_queue && s_initAttempts < 8) {
        ++s_initAttempts;
        init_imgui(sc);
        if (!g_inited && s_initAttempts == 8)
            logger::write("[imgui] init failed 8 times, giving up\n");
    }

    if (!g_inited)
        return oPresent(sc, syncInterval, flags);

    hook_wnd_proc_after_splash();

    // After repeated fence timeouts the GPU path is presumed wedged. Stop
    // burning a second per frame on it; probe once every 10 s so a recovered
    // device brings the overlay back on its own.
    static ULONGLONG s_nextReviveCheck = 0;
    if (g_render_dead) {
        if (GetTickCount64() < s_nextReviveCheck)
            return oPresent(sc, syncInterval, flags);
    }

    if (g_needRebuild) {
        create_rtvs(sc);
        g_needRebuild = false;
    }

    UINT frameIdx = sc->GetCurrentBackBufferIndex();
    // The game can present a swapchain we never built contexts for (a second
    // window, or a resize we did not see); drawing into g_frames blindly would
    // read past the end of the vector.
    if (frameIdx >= g_frames.size() || !g_frames[frameIdx].rt || !g_frames[frameIdx].alloc)
        return oPresent(sc, syncInterval, flags);

    auto& frame = g_frames[frameIdx];
    if (g_presentCount <= 3)
        logger::write("[render] frameIdx=%u  alloc=%p  rt=%p\n",
            frameIdx, frame.alloc.Get(), frame.rt.Get());

    if (!wait_for_frame(frameIdx)) {
        if (++g_fenceTimeouts >= 5 && !g_render_dead) {
            g_render_dead = true;
            logger::write("[render] fence timed out %d frames in a row - "
                          "overlay paused, will retry\n", g_fenceTimeouts);
        }
        if (g_render_dead)
            s_nextReviveCheck = GetTickCount64() + 10000;
        return oPresent(sc, syncInterval, flags);
    }
    g_fenceTimeouts = 0;
    if (g_render_dead) {
        g_render_dead = false;
        logger::write("[render] fence completed again - overlay resumed\n");
    }

    HRESULT rhr;
    rhr = frame.alloc->Reset();
    if (g_presentCount <= 3) logger::write("[render] alloc->Reset hr=%08lx\n", rhr);
    rhr = g_cmdList->Reset(frame.alloc.Get(), nullptr);
    if (g_presentCount <= 3) logger::write("[render] cmdList->Reset hr=%08lx\n", rhr);

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource   = frame.rt.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
    g_cmdList->ResourceBarrier(1, &barrier);
    if (g_presentCount <= 3) logger::write("[render] ResourceBarrier(PRESENT->RT) done\n");

    g_cmdList->OMSetRenderTargets(1, &frame.rtv, FALSE, nullptr);
    g_cmdList->SetDescriptorHeaps(1, g_srvHeap.GetAddressOf());
    if (g_presentCount <= 3) logger::write("[render] SetDescriptorHeaps done\n");

    ImGui_ImplDX12_NewFrame();
    if (g_presentCount <= 3) logger::write("[render] DX12_NewFrame done\n");
    ImGui_ImplWin32_NewFrame();
    if (g_presentCount <= 3) logger::write("[render] Win32_NewFrame done\n");
    ImGui::NewFrame();
    if (g_presentCount <= 3) logger::write("[render] NewFrame done\n");

    features::menu::render();
    if (g_presentCount <= 3) logger::write("[render] menu::render done\n");

    ImGui::Render();
    if (g_presentCount <= 3) logger::write("[render] ImGui::Render done\n");
    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), g_cmdList.Get());
    if (g_presentCount <= 3) logger::write("[render] RenderDrawData done\n");

    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_PRESENT;
    g_cmdList->ResourceBarrier(1, &barrier);
    if (g_presentCount <= 3) logger::write("[render] ResourceBarrier(RT->PRESENT) done\n");
    rhr = g_cmdList->Close();
    if (g_presentCount <= 3) logger::write("[render] cmdList->Close hr=%08lx\n", rhr);

    // Use the trampoline directly so we don't recurse through our own hook
    ID3D12CommandList* cmdLists[] = { g_cmdList.Get() };
    oExecCmdLists(g_queue.Get(), 1, cmdLists);
    if (g_presentCount <= 3) logger::write("[render] oExecCmdLists done\n");

    g_queue->Signal(g_fence.Get(), ++g_fenceVal);
    g_frameFenceVals[frameIdx] = g_fenceVal;
    if (g_presentCount <= 3) logger::write("[render] Signal done, calling oPresent\n");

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
        logger::write("[init] using pre-discovered vtable hints\n");
        presentTarget = hints->present;
        resizeTarget  = hints->resize_buffers;
        execTarget    = hints->exec_cmd_lists;
    } else {
        // Under wine/Proton this fallback is fatal: probing DXGI (let alone a
        // second D3D12 device) inside the game process faults in wine's dxgi
        // and takes the game down. Windows keeps the original behavior.
        if (GetProcAddress(GetModuleHandleA("ntdll.dll"), "wine_get_version")) {
            logger::write("[init] no vtable hints and running under wine - refusing "
                          "in-process device creation; D3D hooks disabled\n");
            return false;
        }
        logger::write("[init] running in-process vtable discovery\n");
        if (!get_vtable_targets(&presentTarget, &resizeTarget, &execTarget)) {
            logger::write("[init] vtable discovery FAILED\n");
            return false;
        }
    }
    logger::write("[init] present=%p  resize=%p  exec=%p\n", presentTarget, resizeTarget, execTarget);

    MH_Initialize();
    game::install_hooks();
    MH_STATUS s1 = MH_CreateHook(presentTarget, reinterpret_cast<void*>(hooked_present),        reinterpret_cast<void**>(&oPresent));
    MH_STATUS s2 = MH_CreateHook(resizeTarget,  reinterpret_cast<void*>(hooked_resize_buffers), reinterpret_cast<void**>(&oResizeBuffers));
    MH_STATUS s3 = MH_CreateHook(execTarget,    reinterpret_cast<void*>(hooked_exec_cmd_lists), reinterpret_cast<void**>(&oExecCmdLists));
    MH_STATUS s4 = MH_EnableHook(MH_ALL_HOOKS);
    logger::write("[init] MH_CreateHook: present=%d resize=%d exec=%d  EnableAll=%d\n", s1, s2, s3, s4);
    if (s3 != MH_OK)
        logger::write("[init] WARNING: ExecuteCommandLists hook failed (status %d) - "
                      "the game's queue cannot be captured, the overlay will not start\n", s3);
    if (s1 != MH_OK) {
        logger::write("[init] Present hook failed (status %d) - the menu cannot open\n", s1);
        return false;
    }
    return true;
}

bool hook::d3d12::shutdown() {
    features::farm::disable();
    MH_DisableHook(MH_ALL_HOOKS);
    features::wallet::remove();
    features::car_spoof::remove();
    features::rank_spoof::remove();

    // MinHook relocates threads parked in a trampoline, but a thread already
    // running one of our hook bodies has to be waited out before anything it
    // can still reach may be freed. If it cannot be waited out, tearing down
    // anyway would close the fence event under a waiting thread and destroy
    // ImGui under a live hook body — so leave everything resident instead:
    // the hooks are disabled, the image is inert, and the caller must not
    // unload it.
    if (!hookguard::drain(2000)) {
        logger::write("[shutdown] WARNING: hook bodies still active after 2s - "
                      "teardown and unload skipped, staying resident but inert\n");
        return false;
    }

    if (g_inited) {
        // Restore unconditionally: if something subclassed on top of us it loses
        // its handler, but leaving our WndProc installed while the DLL unloads
        // would leave the window calling into freed memory.
        if (g_origWndProc) {
            if (reinterpret_cast<WNDPROC>(GetWindowLongPtrW(g_hwnd, GWLP_WNDPROC)) != hooked_wnd_proc)
                logger::write("[shutdown] WndProc was subclassed after us, restoring anyway\n");
            SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
        }
        if (!flush_gpu())
            logger::write("[shutdown] GPU flush timed out - releasing overlay state anyway\n");
        features::config::window_layout = ImGui::SaveIniSettingsToMemory();
        ImGui_ImplDX12_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        CloseHandle(g_fenceEvent);
        g_fenceEvent = nullptr;
    }

    g_queue.Reset();
    MH_Uninitialize();
    return true;
}
