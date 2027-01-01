#include "vtable_hints.h"
#include "log.h"
#include <windows.h>

// Everything goes through raw vtable slots and GetProcAddress, so that the injector does not
// depend on D3D. Check the GUIDs against the SDK headers: a wrong one only fails under Proton.
static const GUID kIIDFactory4   = {0x1bc6ea02,0xef36,0x464f,{0xbf,0x0c,0x21,0xca,0x39,0xe5,0x16,0x8a}};
static const GUID kIIDAdapter    = {0x2411e7e1,0x12ac,0x4ccf,{0xbd,0x14,0x97,0x98,0xe8,0x53,0x4d,0xc0}};
static const GUID kIID12Device   = {0x189819f1,0x1db6,0x4b57,{0xbe,0x54,0x18,0x21,0x33,0x9b,0x85,0xf7}};
static const GUID kIID12Queue    = {0x0ec870a6,0x5d7e,0x4c22,{0x8c,0xfc,0x5b,0xaa,0xe0,0x76,0x16,0xed}};
static const GUID kIIDSwapChain1 = {0x790a45f7,0x0d42,0x4876,{0x98,0x3a,0x0a,0x55,0xcf,0xe6,0xf4,0xaa}};
static const GUID kIIDSwapChain3 = {0x94d99bdb,0xf1f8,0x4ab0,{0xb2,0x36,0x7d,0xa0,0x17,0x0e,0xda,0xb1}};

// Call a COM vtable slot --obj is the raw interface pointer, slot is the vtable index.
template<typename Ret, typename... Args>
static Ret vt(void* obj, int slot, Args... args) {
    using Fn = Ret(WINAPI*)(void*, Args...);
    return reinterpret_cast<Fn>((*reinterpret_cast<void***>(obj))[slot])(obj, args...);
}

using PFN_F2  = HRESULT(WINAPI*)(UINT, const GUID*, void**);
using PFN_D3D = HRESULT(WINAPI*)(void*, UINT, const GUID*, void**);

// Runs the device -> queue -> composition-swapchain chain on one adapter and
// fills the hints. False (with the failing step in the log) means: try the
// next adapter.
static bool try_adapter_targets(void* adapter, void* factory, PFN_D3D pfnD3D, VtableHints* out) {
    // D3D12_COMMAND_QUEUE_DESC --field order must match the SDK exactly
    struct { UINT Type; INT Priority; UINT Flags, NodeMask; } cqd{};
    // DXGI_SWAP_CHAIN_DESC1 exact field layout from the SDK
    struct {
        UINT Width, Height, Format, Stereo;
        UINT SampleCount, SampleQuality;
        UINT BufferUsage, BufferCount, Scaling, SwapEffect, AlphaMode, Flags;
    } scd{};
    scd.Width        = 8;
    scd.Height       = 8;
    scd.Format       = 28;   // DXGI_FORMAT_R8G8B8A8_UNORM
    scd.SampleCount  = 1;
    scd.BufferUsage  = 0x20; // DXGI_USAGE_RENDER_TARGET_OUTPUT
    scd.BufferCount  = 2;
    scd.SwapEffect   = 4;    // DXGI_SWAP_EFFECT_FLIP_DISCARD

    void *device = nullptr, *queue = nullptr, *sc1 = nullptr, *sc = nullptr;
    bool ok = false;
    HRESULT hr;

    // D3D_FEATURE_LEVEL_11_0 = 0xb000
    hr = pfnD3D(adapter, 0xb000, &kIID12Device, &device);
    ilog(L"[vtable] D3D12CreateDevice              hr=%08lx  ptr=%p\n", hr, device);
    if (FAILED(hr)) goto done;

    // ID3D12Device::CreateCommandQueue is vtable slot 8
    hr = vt<HRESULT>(device, 8, &cqd, &kIID12Queue, &queue);
    ilog(L"[vtable] CreateCommandQueue             hr=%08lx  ptr=%p\n", hr, queue);
    if (FAILED(hr)) goto done;

    // Slot 24 is CreateSwapChainForComposition, which needs no window. Wine does not implement
    // it, so slot 15, CreateSwapChainForHwnd, then gets a message-only window of this process.
    hr = vt<HRESULT>(factory, 24, queue, &scd, nullptr, &sc1);
    ilog(L"[vtable] CreateSwapChainForComposition  hr=%08lx  ptr=%p\n", hr, sc1);
    if (FAILED(hr)) {
        HWND hwnd = CreateWindowExW(0, L"STATIC", L"a9probe", 0,
                                    0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
        ilog(L"[vtable] probe window                hwnd=%p (err %lu)\n", hwnd, GetLastError());
        if (!hwnd) goto done;
        hr = vt<HRESULT>(factory, 15, queue, hwnd, &scd, nullptr, nullptr, &sc1);
        ilog(L"[vtable] CreateSwapChainForHwnd      hr=%08lx  ptr=%p\n", hr, sc1);
        DestroyWindow(hwnd);
        if (FAILED(hr)) goto done;
    }

    // IUnknown::QueryInterface is vtable slot 0
    hr = vt<HRESULT>(sc1, 0, &kIIDSwapChain3, &sc);
    ilog(L"[vtable] QueryInterface(SwapChain3)     hr=%08lx  ptr=%p\n", hr, sc);
    if (FAILED(hr)) goto done;

    // Verify vtable before call so we can detect slot mismatches
    { void** devVT = *reinterpret_cast<void***>(device);
      ilog(L"[vtable] device vtable=%p  slot7=%p  slot8=%p\n",
              devVT, devVT[7], devVT[8]); }

    out->present        = (*reinterpret_cast<void***>(sc))[8];
    out->resize_buffers = (*reinterpret_cast<void***>(sc))[13];
    out->exec_cmd_lists = (*reinterpret_cast<void***>(queue))[10];
    ok = true;

done:
    // IUnknown::Release is vtable slot 2
    if (sc)      vt<ULONG>(sc,      2);
    if (sc1)     vt<ULONG>(sc1,     2);
    if (queue)   vt<ULONG>(queue,   2);
    if (device)  vt<ULONG>(device,  2);
    return ok;
}

bool find_vtable_hints(VtableHints* out) {
    HMODULE hDxgi  = LoadLibraryA("dxgi.dll");
    HMODULE hD3d12 = LoadLibraryA("d3d12.dll");
    ilog(L"[vtable] dxgi=%p  d3d12=%p\n", hDxgi, hD3d12);
    if (!hDxgi || !hD3d12) {
        if (hDxgi)  FreeLibrary(hDxgi);
        if (hD3d12) FreeLibrary(hD3d12);
        return false;
    }

    auto* pfnF2  = reinterpret_cast<PFN_F2> (GetProcAddress(hDxgi,  "CreateDXGIFactory2"));
    auto* pfnD3D = reinterpret_cast<PFN_D3D>(GetProcAddress(hD3d12, "D3D12CreateDevice"));
    ilog(L"[vtable] CreateDXGIFactory2=%p  D3D12CreateDevice=%p\n", pfnF2, pfnD3D);
    if (!pfnF2 || !pfnD3D) { FreeLibrary(hDxgi); FreeLibrary(hD3d12); return false; }

    void* factory = nullptr;
    HRESULT hr = pfnF2(0, &kIIDFactory4, &factory);
    ilog(L"[vtable] CreateDXGIFactory2            hr=%08lx  ptr=%p\n", hr, factory);
    bool ok = false;
    if (SUCCEEDED(hr) && factory) {
        // WARP first: on Windows it keeps this probe off the game's adapter. Wine's can
        // create a device and then no queue, so any failure falls through to the real ones.
        void* adapter = nullptr;
        hr = vt<HRESULT>(factory, 27, &kIIDAdapter, &adapter);   // IDXGIFactory4::EnumWarpAdapter
        ilog(L"[vtable] EnumWarpAdapter             hr=%08lx  ptr=%p\n", hr, adapter);
        if (SUCCEEDED(hr) && adapter) {
            ok = try_adapter_targets(adapter, factory, pfnD3D, out);
            vt<ULONG>(adapter, 2);
        }
        if (!ok) {
            // Wine can list the same software adapter again at index 0, so one retry is
            // not enough to reach the GPU.
            for (UINT i = 0; !ok && i < 4; i++) {
                adapter = nullptr;
                hr = vt<HRESULT>(factory, 7, i, &adapter);       // IDXGIFactory::EnumAdapters
                if (FAILED(hr) || !adapter) break;
                ilog(L"[vtable] EnumAdapters(%u)            hr=%08lx  ptr=%p\n", i, hr, adapter);
                ok = try_adapter_targets(adapter, factory, pfnD3D, out);
                vt<ULONG>(adapter, 2);
            }
        }
        vt<ULONG>(factory, 2);
    }
    if (ok)
        ilog(L"[vtable] Present=%p  ResizeBuffers=%p  ExecCmdLists=%p\n",
             out->present, out->resize_buffers, out->exec_cmd_lists);
    FreeLibrary(hD3d12);
    FreeLibrary(hDxgi);
    return ok;
}
