#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <algorithm>
#include <cstdio>
#include <cstdarg>
#include <cwchar>
#include <string>
#include <unordered_map>
#include <vector>

// Proton/wine gives console apps their own wineconsole window and does not
// attach them to the caller's terminal, so the failure messages would only be
// readable from a window that may already be gone. Mirror every line to a log
// file in the working directory as well.
static FILE* s_log = nullptr;

static void ilog(const wchar_t* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfwprintf(stdout, fmt, ap);
    va_end(ap);
    fflush(stdout);
    if (s_log) {
        va_start(ap, fmt);
        vfwprintf(s_log, fmt, ap);
        va_end(ap);
        fflush(s_log);
    }
}

// ---- vtable pre-discovery ----
// No D3D/DXGI headers --everything goes through raw vtable indices and
// GetProcAddress so there are zero compile-time or load-time D3D dependencies.
// GUIDs and struct layouts are defined inline from the Windows SDK spec.

// Values verified against the MinGW SDK headers (d3d12.h / dxgi1_*.h). The
// 2026-11-20 Proton run caught two of these hand-written copies being wrong -
// vkd3d returns E_NOINTERFACE for a bogus riid, which had silently disabled
// vtable pre-discovery everywhere (Windows hid it behind the DLL's in-process
// fallback).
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

struct VtableHints {
    void* present;        // IDXGISwapChain::Present        [slot  8]
    void* resize_buffers; // IDXGISwapChain::ResizeBuffers  [slot 13]
    void* exec_cmd_lists; // ID3D12CommandQueue::ExecuteCommandLists [slot 10]
};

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

    // CreateSwapChainForComposition needs no HWND, so we never call
    // CreateWindowExW inside the game. Under wine it is E_NOTIMPL, so fall
    // back to CreateSwapChainForHwnd with a message-only window in THIS
    // process: the game's window hooks only see its own process, so this
    // stays invisible to the anti-injection checks the composition path
    // was avoiding. (Composition = slot 24, Hwnd = slot 15.)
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

static bool get_vtable_targets(VtableHints* out) {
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
        // WARP first: on Windows it keeps this probe off the game's adapter.
        // Under wine the WARP adapter can exist and still be crippled - the
        // 2026-11-20 log had D3D12CreateDevice(WARP) succeed and then
        // CreateCommandQueue fail with E_NOINTERFACE - so ANY failure falls
        // through to the real adapter, which is the one the game itself runs
        // on and therefore the one that works.
        void* adapter = nullptr;
        hr = vt<HRESULT>(factory, 27, &kIIDAdapter, &adapter);   // IDXGIFactory4::EnumWarpAdapter
        ilog(L"[vtable] EnumWarpAdapter             hr=%08lx  ptr=%p\n", hr, adapter);
        if (SUCCEEDED(hr) && adapter) {
            ok = try_adapter_targets(adapter, factory, pfnD3D, out);
            vt<ULONG>(adapter, 2);
        }
        if (!ok) {
            // Wine enumerated llvmpipe as BOTH the WARP adapter and index 0 on
            // the 2026-11-20 build, so a single retry hit the same crippled
            // software adapter. Walk the list until one creates a working
            // queue - the game's real GPU is somewhere below.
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

// ---- Process helpers ----

static DWORD find_pid(const wchar_t* exe_name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W e{};
    e.dwSize = sizeof(e);
    DWORD pid = 0;
    if (Process32FirstW(snap, &e))
        do { if (!_wcsicmp(e.szExeFile, exe_name)) { pid = e.th32ProcessID; break; } }
        while (Process32NextW(snap, &e));
    CloseHandle(snap);
    return pid;
}

struct RemoteModule {
    HMODULE     base;
    std::string name;
};

static std::vector<RemoteModule> list_modules(HANDLE proc) {
    HMODULE mods[1024];
    DWORD needed = 0;
    std::vector<RemoteModule> out;
    if (!EnumProcessModules(proc, mods, sizeof(mods), &needed)) return out;
    const DWORD count = std::min<DWORD>(needed / sizeof(HMODULE), ARRAYSIZE(mods));
    out.reserve(count);
    char name[MAX_PATH];
    for (DWORD i = 0; i < count; i++)
        if (GetModuleBaseNameA(proc, mods[i], name, sizeof(name)))
            out.push_back({ mods[i], name });
    return out;
}

static HMODULE find_module(const std::vector<RemoteModule>& modules, const char* dll_name) {
    for (const RemoteModule& m : modules)
        if (!_stricmp(m.name.c_str(), dll_name)) return m.base;
    return nullptr;
}

static bool read_nt_headers(HANDLE proc, HMODULE mod, IMAGE_NT_HEADERS64& out) {
    auto* base = reinterpret_cast<const BYTE*>(mod);
    IMAGE_DOS_HEADER dos{};
    return ReadProcessMemory(proc, base, &dos, sizeof(dos), nullptr) &&
           dos.e_magic == IMAGE_DOS_SIGNATURE &&
           ReadProcessMemory(proc, base + dos.e_lfanew, &out, sizeof(out), nullptr) &&
           out.Signature == IMAGE_NT_SIGNATURE;
}

// Wine and DXVK ship different dxgi.dll files under one name, and an offset taken
// from one points at arbitrary bytes in the other.
static bool is_same_image(HMODULE local, HANDLE proc, HMODULE remote) {
    IMAGE_NT_HEADERS64 ours{}, theirs{};
    return read_nt_headers(GetCurrentProcess(), local, ours) &&
           read_nt_headers(proc, remote, theirs) &&
           ours.FileHeader.TimeDateStamp == theirs.FileHeader.TimeDateStamp &&
           ours.OptionalHeader.SizeOfImage == theirs.OptionalHeader.SizeOfImage &&
           ours.OptionalHeader.AddressOfEntryPoint == theirs.OptionalHeader.AddressOfEntryPoint;
}

static constexpr DWORD kProcessWaitMs = 30000;
static constexpr DWORD kModuleWaitMs = 60000;

// Null (with the reason logged) if the target exits or the deadline passes.
static HMODULE wait_for_module(HANDLE proc, const char* dll_name, ULONGLONG deadline) {
    bool announced = false;
    for (;;) {
        if (HMODULE mod = find_module(list_modules(proc), dll_name)) return mod;
        if (!announced) {
            ilog(L"[*] Waiting for the game to load %hs...\n", dll_name);
            announced = true;
        }
        if (WaitForSingleObject(proc, 250) == WAIT_OBJECT_0) {
            ilog(L"[-] The game exited before loading %hs\n", dll_name);
            return nullptr;
        }
        if (GetTickCount64() >= deadline) {
            ilog(L"[-] The game did not load %hs within %lu s\n", dll_name, kModuleWaitMs / 1000);
            return nullptr;
        }
    }
}

static bool remote_load(HANDLE proc, const char* dll_name) {
    size_t len = strlen(dll_name) + 1;
    void* rem = VirtualAllocEx(proc, nullptr, len, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!rem) return false;
    WriteProcessMemory(proc, rem, dll_name, len, nullptr);
    auto* loadLibA = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(GetModuleHandleA("kernel32.dll"), "LoadLibraryA"));
    HANDLE t = CreateRemoteThread(proc, nullptr, 0, loadLibA, rem, 0, nullptr);
    if (!t) { VirtualFreeEx(proc, rem, 0, MEM_RELEASE); return false; }
    WaitForSingleObject(t, 5000);
    DWORD code = 0;
    GetExitCodeThread(t, &code);
    CloseHandle(t);
    VirtualFreeEx(proc, rem, 0, MEM_RELEASE);
    return code != 0;
}

// ---- Shellcode ----
// rcx = &LoaderData on entry.
// Calls DllMainCRTStartup(base, DLL_PROCESS_ATTACH, vtable_hints).
//
//  0: 53             push rbx
//  1: 48 83 EC 20    sub  rsp, 0x20
//  5: 48 89 CB       mov  rbx, rcx
//  8: 48 8B 0B       mov  rcx, [rbx]       ; hinstDLL = base
//  B: BA 01 00 00 00 mov  edx, 1            ; DLL_PROCESS_ATTACH
// 10: 4C 8B 43 10    mov  r8, [rbx+0x10]   ; lpvReserved = vtable_hints
// 14: FF 53 08       call qword [rbx+8]    ; DllMainCRTStartup
// 17: 48 83 C4 20    add  rsp, 0x20
// 1B: 5B             pop  rbx
// 1C: C3             ret

struct alignas(8) LoaderData {
    void* base;         // +0   hinstDLL
    void* dllmain;      // +8   AddressOfEntryPoint (absolute)
    void* vtable_hints; // +16  lpvReserved --nullptr if discovery failed
};

static const BYTE kShell[] = {
    0x53,
    0x48, 0x83, 0xEC, 0x20,
    0x48, 0x89, 0xCB,
    0x48, 0x8B, 0x0B,
    0xBA, 0x01, 0x00, 0x00, 0x00,
    0x4C, 0x8B, 0x43, 0x10,
    0xFF, 0x53, 0x08,
    0x48, 0x83, 0xC4, 0x20,
    0x5B,
    0xC3
};

// ---- Import resolution ----

static HMODULE local_owner_of(FARPROC fn) {
    HMODULE owner = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(fn), &owner);
    return owner;
}

// Turns this process's function addresses into the target's: Wine can map a
// system DLL at a different base in each process.
class ImportRebaser {
public:
    explicit ImportRebaser(HANDLE proc) : m_proc(proc), m_modules(list_modules(proc)) {}

    DWORD64 rebase(FARPROC fn, const char* imported_dll) {
        const auto addr = reinterpret_cast<DWORD64>(fn);
        HMODULE owner = local_owner_of(fn);
        if (!owner) return addr;
        HMODULE remote = remote_base(owner, imported_dll);
        if (!remote) return addr;
        return addr - reinterpret_cast<DWORD64>(owner) + reinterpret_cast<DWORD64>(remote);
    }

private:
    HMODULE remote_base(HMODULE owner, const char* imported_dll) {
        const auto cached = m_bases.find(owner);
        if (cached != m_bases.end()) return cached->second;

        char name[MAX_PATH];
        HMODULE remote = nullptr;
        if (GetModuleBaseNameA(GetCurrentProcess(), owner, name, sizeof(name))) {
            remote = find_module(m_modules, name);
            if (!remote) {
                ilog(L"[map] Remote-loading dependency: %hs ... ", imported_dll);
                const bool loaded = remote_load(m_proc, imported_dll);
                ilog(L"%ls\n", loaded ? L"ok" : L"FAILED");
                m_modules = list_modules(m_proc);
                remote = find_module(m_modules, name);
            }
            if (!remote)
                ilog(L"  [!] %hs is not in the target - its addresses are passed as-is\n", name);
        }
        m_bases.emplace(owner, remote);
        return remote;
    }

    HANDLE                               m_proc;
    std::vector<RemoteModule>            m_modules;
    std::unordered_map<HMODULE, HMODULE> m_bases;
};

static void resolve_imports(HANDLE proc, BYTE* image, DWORD import_rva) {
    ImportRebaser rebaser(proc);
    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(image + import_rva);
    for (; desc->Name; desc++) {
        const char* dllName = reinterpret_cast<const char*>(image + desc->Name);

        HMODULE hmod = LoadLibraryExA(dllName, nullptr, DONT_RESOLVE_DLL_REFERENCES);
        if (!hmod) hmod = LoadLibraryA(dllName);
        if (!hmod) {
            ilog(L"[map] Cannot load %hs locally for resolution --skipping\n", dllName);
            continue;
        }

        const DWORD namesRva = desc->OriginalFirstThunk ? desc->OriginalFirstThunk
                                                        : desc->FirstThunk;
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA64*>(image + namesRva);
        auto* iat   = reinterpret_cast<IMAGE_THUNK_DATA64*>(image + desc->FirstThunk);

        DWORD resolved = 0, failed = 0;
        for (; names->u1.AddressOfData; names++, iat++) {
            FARPROC fn = nullptr;
            if (names->u1.Ordinal & IMAGE_ORDINAL_FLAG64) {
                const auto ordinal = IMAGE_ORDINAL64(names->u1.Ordinal);
                fn = GetProcAddress(hmod, MAKEINTRESOURCEA(ordinal));
                if (!fn) ilog(L"  [!] Unresolved import: %hs!#%u\n", dllName,
                              static_cast<unsigned>(ordinal));
            } else {
                auto* ibn = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(
                    image + names->u1.AddressOfData);
                fn = GetProcAddress(hmod, ibn->Name);
                if (!fn) ilog(L"  [!] Unresolved import: %hs!%hs\n", dllName, ibn->Name);
            }
            iat->u1.Function = fn ? rebaser.rebase(fn, dllName) : 0;
            fn ? resolved++ : failed++;
        }
        ilog(L"[map] %hs: %lu resolved, %lu unresolved\n", dllName, resolved, failed);
    }
}

// ---- Manual mapper ----

static bool manual_map(HANDLE proc, const wchar_t* dll_path, const VtableHints* hints) {
    // 1. Read DLL
    HANDLE hf = CreateFileW(dll_path, GENERIC_READ, FILE_SHARE_READ,
                             nullptr, OPEN_EXISTING, 0, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        ilog(L"[-] Cannot open DLL (err %lu): %ls\n", GetLastError(), dll_path);
        return false;
    }
    DWORD fsize = GetFileSize(hf, nullptr);
    ilog(L"[map] DLL size: %lu bytes\n", fsize);
    if (fsize == INVALID_FILE_SIZE || fsize < sizeof(IMAGE_DOS_HEADER)) {
        ilog(L"[-] Bad DLL size (err %lu)\n", GetLastError());
        CloseHandle(hf);
        return false;
    }
    std::vector<BYTE> buf(fsize);
    DWORD rd = 0;
    BOOL readOk = ReadFile(hf, buf.data(), fsize, &rd, nullptr);
    CloseHandle(hf);
    if (!readOk || rd != fsize) {
        ilog(L"[-] Short read: %lu of %lu bytes (err %lu)\n", rd, fsize, GetLastError());
        return false;
    }

    // 2. Validate PE64. Every later step indexes into buf using header fields, so
    // the headers themselves have to be inside the file before we trust any of them.
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(buf.data());
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 ||
        static_cast<DWORD>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > fsize) {
        ilog(L"[-] Not a valid PE file\n");
        return false;
    }
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(buf.data() + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE
            || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) {
        ilog(L"[-] Not a valid x64 PE\n");
        return false;
    }
    if (nt->OptionalHeader.SizeOfHeaders > fsize ||
        nt->OptionalHeader.SizeOfHeaders > nt->OptionalHeader.SizeOfImage) {
        ilog(L"[-] PE headers are inconsistent with the file size\n");
        return false;
    }
    ilog(L"[map] PE64 ok --%u sections  image size %lu\n",
            nt->FileHeader.NumberOfSections, nt->OptionalHeader.SizeOfImage);

    // 3. Allocate image in target
    DWORD   imgSz    = nt->OptionalHeader.SizeOfImage;
    DWORD64 prefBase = nt->OptionalHeader.ImageBase;
    auto* remoteBase = reinterpret_cast<BYTE*>(
        VirtualAllocEx(proc, reinterpret_cast<void*>(prefBase), imgSz,
                       MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!remoteBase)
        remoteBase = reinterpret_cast<BYTE*>(
            VirtualAllocEx(proc, nullptr, imgSz,
                           MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!remoteBase) {
        ilog(L"[-] VirtualAllocEx (image) failed: %lu\n", GetLastError());
        return false;
    }
    ilog(L"[map] Image allocated at %p (preferred %llx, delta %lld)\n",
            remoteBase, prefBase,
            reinterpret_cast<INT64>(remoteBase) - static_cast<INT64>(prefBase));

    // 4. Lay the image out in this process, so that the target takes one write
    // instead of one per section, relocation and import.
    std::vector<BYTE> image(imgSz);
    memcpy(image.data(), buf.data(), nt->OptionalHeader.SizeOfHeaders);

    IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        if (!sec->SizeOfRawData) continue;
        char name[9]{}; memcpy(name, sec->Name, 8);
        // A truncated or hand-edited PE can point a section past the end of the
        // file; copying it would read off the end of our own buffer.
        if (static_cast<UINT64>(sec->PointerToRawData) + sec->SizeOfRawData > fsize ||
            static_cast<UINT64>(sec->VirtualAddress)   + sec->SizeOfRawData > imgSz) {
            ilog(L"[-] Section %-8hs is out of bounds - aborting\n", name);
            VirtualFreeEx(proc, remoteBase, 0, MEM_RELEASE);
            return false;
        }
        memcpy(image.data() + sec->VirtualAddress,
               buf.data() + sec->PointerToRawData, sec->SizeOfRawData);
        ilog(L"[map] Section %-8hs  rva=%08lx  size=%lu\n",
                name, sec->VirtualAddress, sec->SizeOfRawData);
    }

    // 5. Relocations
    INT64 delta = reinterpret_cast<INT64>(remoteBase) - static_cast<INT64>(prefBase);
    if (delta) {
        auto& rd2 = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
        DWORD fixups = 0;
        if (rd2.VirtualAddress && rd2.Size) {
            auto* rb = reinterpret_cast<IMAGE_BASE_RELOCATION*>(image.data() + rd2.VirtualAddress);
            DWORD done = 0;
            while (done < rd2.Size && rb->VirtualAddress) {
                DWORD n = (rb->SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION)) / 2;
                auto* entries = reinterpret_cast<WORD*>(rb + 1);
                for (DWORD j = 0; j < n; j++) {
                    if ((entries[j] >> 12) != IMAGE_REL_BASED_DIR64) continue;
                    DWORD rva = rb->VirtualAddress + (entries[j] & 0xFFF);
                    DWORD64 val;
                    if (static_cast<UINT64>(rva) + sizeof(val) > imgSz) {
                        ilog(L"[-] Relocation at %08lx is out of bounds - aborting\n", rva);
                        VirtualFreeEx(proc, remoteBase, 0, MEM_RELEASE);
                        return false;
                    }
                    memcpy(&val, image.data() + rva, sizeof(val));
                    val += static_cast<DWORD64>(delta);
                    memcpy(image.data() + rva, &val, sizeof(val));
                    fixups++;
                }
                done += rb->SizeOfBlock;
                rb = reinterpret_cast<IMAGE_BASE_RELOCATION*>(
                    reinterpret_cast<BYTE*>(rb) + rb->SizeOfBlock);
            }
        }
        ilog(L"[map] Applied %lu base relocations (delta=%lld)\n", fixups, delta);
    } else {
        ilog(L"[map] No relocations needed (loaded at preferred base)\n");
    }

    // 6. Import resolution
    auto& id = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (id.VirtualAddress && id.Size)
        resolve_imports(proc, image.data(), id.VirtualAddress);

    // 7. Write the finished image
    if (!WriteProcessMemory(proc, remoteBase, image.data(), imgSz, nullptr)) {
        ilog(L"[-] WriteProcessMemory (image) failed: %lu\n", GetLastError());
        VirtualFreeEx(proc, remoteBase, 0, MEM_RELEASE);
        return false;
    }

    // 8. Write vtable hints so DllMain skips in-process device creation
    BYTE* remoteHints = nullptr;
    if (hints) {
        remoteHints = reinterpret_cast<BYTE*>(
            VirtualAllocEx(proc, nullptr, sizeof(VtableHints),
                           MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (remoteHints) {
            WriteProcessMemory(proc, remoteHints, hints, sizeof(VtableHints), nullptr);
            ilog(L"[map] Vtable hints written at %p\n", remoteHints);
        } else {
            ilog(L"[map] VirtualAllocEx (hints) failed: %lu --DLL will fall back\n",
                    GetLastError());
        }
    } else {
        ilog(L"[map] No vtable hints --DLL will do in-process device creation\n");
    }

    // 9. Run DllMainCRTStartup via shellcode
    LoaderData ld;
    ld.base         = remoteBase;
    ld.dllmain      = remoteBase + nt->OptionalHeader.AddressOfEntryPoint;
    ld.vtable_hints = remoteHints;
    ilog(L"[map] Entry point: %p  vtable hints: %p\n", ld.dllmain, ld.vtable_hints);

    SIZE_T shellSz  = sizeof(kShell);
    SIZE_T dataOff  = (shellSz + 7) & ~7u;
    SIZE_T totalSz  = dataOff + sizeof(LoaderData);
    auto* remoteMem = reinterpret_cast<BYTE*>(
        VirtualAllocEx(proc, nullptr, totalSz,
                       MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!remoteMem) {
        ilog(L"[-] VirtualAllocEx (shellcode) failed: %lu\n", GetLastError());
        if (remoteHints) VirtualFreeEx(proc, remoteHints, 0, MEM_RELEASE);
        return false;
    }

    WriteProcessMemory(proc, remoteMem,           kShell, shellSz,    nullptr);
    WriteProcessMemory(proc, remoteMem + dataOff, &ld,    sizeof(ld), nullptr);

    HANDLE t = CreateRemoteThread(proc, nullptr, 0,
                                  reinterpret_cast<LPTHREAD_START_ROUTINE>(remoteMem),
                                  remoteMem + dataOff, 0, nullptr);
    if (!t) {
        ilog(L"[-] CreateRemoteThread failed: %lu\n", GetLastError());
        VirtualFreeEx(proc, remoteMem,  0, MEM_RELEASE);
        if (remoteHints) VirtualFreeEx(proc, remoteHints, 0, MEM_RELEASE);
        return false;
    }
    ilog(L"[map] Shellcode thread created, waiting up to 10 s for DllMain...\n");

    DWORD waitResult  = WaitForSingleObject(t, 10000);
    DWORD threadExit  = 0;
    GetExitCodeThread(t, &threadExit);
    CloseHandle(t);
    ilog(L"[map] Thread finished: wait=%lu  DllMain returned %lu\n",
            waitResult, threadExit);

    VirtualFreeEx(proc, remoteMem, 0, MEM_RELEASE);
    // DllMain has returned and already copied VtableHints to its own static.
    if (remoteHints) VirtualFreeEx(proc, remoteHints, 0, MEM_RELEASE);
    // remoteBase is NOT freed --the injected DLL lives there.

    return threadExit != 0; // DllMain returns TRUE (1) on success
}

// ---- Entry point ----

int wmain(int argc, wchar_t* argv[]) {
    // Unbuffered wide output costs one console write per character; ilog flushes each call.
    setvbuf(stdout, nullptr, _IOFBF, 4096);
    s_log = _wfopen(L"a9inject_log.txt", L"w");

    // Discovery-only mode: runs the vtable walk and exits without touching the
    // game. Used to diagnose the adapter chain under Proton without injecting.
    if (argc >= 2 && wcscmp(argv[1], L"--probe") == 0) {
        ilog(L"[*] Probe mode: vtable discovery only, no injection.\n");
        VtableHints hints{};
        bool ok = get_vtable_targets(&hints);
        ilog(ok ? L"[+] Probe: vtable targets found\n"
                : L"[-] Probe: vtable discovery failed\n");
        return ok ? 0 : 1;
    }

    if (argc < 3) {
        ilog(L"Usage: a9inject.exe <game.exe> <a9cheat.dll>\n");
        return 1;
    }

    const wchar_t* exeName = argv[1];
    const wchar_t* dllPath = argv[2];

    wchar_t fullDll[MAX_PATH];
    GetFullPathNameW(dllPath, MAX_PATH, fullDll, nullptr);
    ilog(L"[*] Target exe : %ls\n", exeName);
    ilog(L"[*] DLL path   : %ls\n", fullDll);

    // Check the DLL exists before wasting time waiting for the game
    if (GetFileAttributesW(fullDll) == INVALID_FILE_ATTRIBUTES) {
        ilog(L"[-] DLL not found: %ls\n", fullDll);
        return 1;
    }

    ilog(L"[*] Waiting for process (up to %lu s)...\n", kProcessWaitMs / 1000);
    DWORD pid = 0;
    const ULONGLONG processDeadline = GetTickCount64() + kProcessWaitMs;
    while (!(pid = find_pid(exeName)) && GetTickCount64() < processDeadline)
        Sleep(100);
    ilog(L"\n");
    if (!pid) { ilog(L"[-] Process not found: %ls\n", exeName); return 1; }
    ilog(L"[+] Found PID: %lu\n", pid);

    HANDLE proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!proc) {
        DWORD err = GetLastError();
        ilog(L"[-] OpenProcess failed: %lu", err);
        if (err == ERROR_ACCESS_DENIED)
            ilog(L" (access denied --try running as Administrator)");
        ilog(L"\n");
        return 1;
    }
    ilog(L"[+] Process handle: %p\n", proc);

    // A live instance keeps this marker; a manual-mapped image never shows up
    // in EnumProcessModules, so the named object is the reliable tell.
    HANDLE marker = OpenMutexA(MUTEX_ALL_ACCESS, FALSE, "a9tool_a9cheat_active");
    if (marker) {
        CloseHandle(marker);
        ilog(L"[-] a9cheat is already running in the target - press END in-game "
             L"(or restart it) before injecting again\n");
        CloseHandle(proc);
        return 1;
    }

    ilog(L"[*] Running vtable pre-discovery in injector process...\n");
    VtableHints hints{};
    bool hasHints = get_vtable_targets(&hints);
    ilog(hasHints ? L"[+] Vtable hints ready\n" : L"[!] Vtable discovery failed --DLL will fall back to in-process\n");

    const ULONGLONG deadline = GetTickCount64() + kModuleWaitMs;
    if (hasHints) {
        // Each implementation can live in any module (d3d12.dll forwards into
        // d3d12core.dll) at a per-process base, so rebase by its actual owner.
        struct { void** target; const char* what; } fixups[] = {
            { &hints.present,         "Present" },
            { &hints.resize_buffers,  "ResizeBuffers" },
            { &hints.exec_cmd_lists,  "ExecuteCommandLists" },
        };
        for (auto& f : fixups) {
            HMODULE local = nullptr;
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                    GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    reinterpret_cast<LPCWSTR>(*f.target), &local) || !local) {
                ilog(L"[vtable] %-18hs: no local module owns %p - passing as-is\n",
                     f.what, *f.target);
                continue;
            }
            char path[MAX_PATH];
            DWORD n = GetModuleFileNameA(local, path, sizeof(path));
            const char* base = "?";
            if (n && n < sizeof(path)) {
                base = path;
                for (DWORD i = 0; i < n; i++)
                    if (path[i] == '\\') base = path + i + 1;
            }
            HMODULE remote = wait_for_module(proc, base, deadline);
            if (!remote) {
                ilog(L"[-] Injection failed\n");
                CloseHandle(proc);
                return 1;
            }
            if (!is_same_image(local, proc, remote)) {
                ilog(L"[-] The injector and the game loaded different %hs files, so the "
                     L"overlay addresses would be wrong\n[-] Injection failed\n", base);
                CloseHandle(proc);
                return 1;
            }
            void* was = *f.target;
            *f.target = reinterpret_cast<BYTE*>(was) - reinterpret_cast<BYTE*>(local)
                      + reinterpret_cast<BYTE*>(remote);
            ilog(L"[vtable] %-18hs via %-18hs %p -> %p\n", f.what, base, was, *f.target);
        }
    } else if (!wait_for_module(proc, "dxgi.dll", deadline) ||
               !wait_for_module(proc, "d3d12.dll", deadline)) {
        ilog(L"[-] Injection failed\n");
        CloseHandle(proc);
        return 1;
    }

    ilog(L"[*] Manual-mapping DLL...\n");
    bool ok = manual_map(proc, fullDll, hasHints ? &hints : nullptr);
    // An exiting process denies allocations (error 5) before its handle signals.
    if (!ok && WaitForSingleObject(proc, 3000) == WAIT_OBJECT_0)
        ilog(L"[-] The game process exited during injection\n");
    CloseHandle(proc);

    if (!ok) { ilog(L"[-] Injection failed\n"); return 1; }
    ilog(L"[+] Done --DLL is running in %ls\n", exeName);
    return 0;
}
