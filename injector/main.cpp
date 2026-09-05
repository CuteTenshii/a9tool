#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <cstdio>
#include <vector>

// ---- vtable pre-discovery ----
// No D3D/DXGI headers --everything goes through raw vtable indices and
// GetProcAddress so there are zero compile-time or load-time D3D dependencies.
// GUIDs and struct layouts are defined inline from the Windows SDK spec.

static const GUID kIIDFactory4   = {0x1bc6ea02,0xef36,0x464f,{0xbf,0x0c,0x21,0xca,0x39,0xe5,0x16,0x8a}};
static const GUID kIIDAdapter    = {0x2411e7e1,0x12ac,0x4ccf,{0xbd,0x14,0x97,0x98,0xe8,0x53,0x4d,0xc0}};
static const GUID kIID12Device   = {0x189819f1,0x1db6,0x4b57,{0xbe,0x54,0x18,0x21,0x33,0x9b,0x85,0xf7}};
static const GUID kIID12Queue    = {0x0ec870a6,0x5d7e,0x4c22,{0x87,0x04,0xfe,0x0e,0x17,0x02,0x58,0x90}};
static const GUID kIIDSwapChain1 = {0x790a45f7,0x0d42,0x4876,{0x98,0x3a,0x0a,0x55,0xcf,0xe6,0xf4,0xaa}};
static const GUID kIIDSwapChain3 = {0x94d99bdb,0xf1f8,0x4ab0,{0xb2,0x36,0x7d,0xa0,0x17,0x0a,0x33,0x8a}};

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

static bool get_vtable_targets(VtableHints* out) {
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

    using PFN_F2  = HRESULT(WINAPI*)(UINT, const GUID*, void**);
    using PFN_D3D = HRESULT(WINAPI*)(void*, UINT, const GUID*, void**);

    HMODULE hDxgi  = LoadLibraryA("dxgi.dll");
    HMODULE hD3d12 = LoadLibraryA("d3d12.dll");
    wprintf(L"[vtable] dxgi=%p  d3d12=%p\n", hDxgi, hD3d12);
    if (!hDxgi || !hD3d12) {
        if (hDxgi)  FreeLibrary(hDxgi);
        if (hD3d12) FreeLibrary(hD3d12);
        return false;
    }

    auto* pfnF2  = reinterpret_cast<PFN_F2> (GetProcAddress(hDxgi,  "CreateDXGIFactory2"));
    auto* pfnD3D = reinterpret_cast<PFN_D3D>(GetProcAddress(hD3d12, "D3D12CreateDevice"));
    wprintf(L"[vtable] CreateDXGIFactory2=%p  D3D12CreateDevice=%p\n", pfnF2, pfnD3D);
    if (!pfnF2 || !pfnD3D) { FreeLibrary(hDxgi); FreeLibrary(hD3d12); return false; }

    void *factory = nullptr, *warp = nullptr, *device = nullptr;
    void *queue   = nullptr, *sc1  = nullptr, *sc     = nullptr;
    bool ok = false;
    HRESULT hr;

    hr = pfnF2(0, &kIIDFactory4, &factory);
    wprintf(L"[vtable] CreateDXGIFactory2          hr=%08lx  ptr=%p\n", hr, factory);
    if (FAILED(hr)) goto done;

    // IDXGIFactory4::EnumWarpAdapter is vtable slot 27
    hr = vt<HRESULT>(factory, 27, &kIIDAdapter, &warp);
    wprintf(L"[vtable] EnumWarpAdapter             hr=%08lx  ptr=%p\n", hr, warp);
    if (FAILED(hr)) goto done;

    // D3D_FEATURE_LEVEL_11_0 = 0xb000
    hr = pfnD3D(warp, 0xb000, &kIID12Device, &device);
    wprintf(L"[vtable] D3D12CreateDevice(WARP)     hr=%08lx  ptr=%p\n", hr, device);
    if (FAILED(hr)) goto done;

    // Verify vtable before call so we can detect slot mismatches
    { void** devVT = *reinterpret_cast<void***>(device);
      wprintf(L"[vtable] device vtable=%p  slot7=%p  slot8=%p\n",
              devVT, devVT[7], devVT[8]); }

    // ID3D12Device::CreateCommandQueue is vtable slot 8
    hr = vt<HRESULT>(device, 8, &cqd, &kIID12Queue, &queue);
    wprintf(L"[vtable] CreateCommandQueue          hr=%08lx  ptr=%p\n", hr, queue);
    if (FAILED(hr)) goto done;

    // IDXGIFactory2::CreateSwapChainForComposition is vtable slot 24
    hr = vt<HRESULT>(factory, 24, queue, &scd, nullptr, &sc1);
    wprintf(L"[vtable] CreateSwapChainForComposition hr=%08lx ptr=%p\n", hr, sc1);
    if (FAILED(hr)) goto done;

    // IUnknown::QueryInterface is vtable slot 0
    hr = vt<HRESULT>(sc1, 0, &kIIDSwapChain3, &sc);
    wprintf(L"[vtable] QueryInterface(SwapChain3)  hr=%08lx  ptr=%p\n", hr, sc);
    if (FAILED(hr)) goto done;

    out->present        = (*reinterpret_cast<void***>(sc))[8];
    out->resize_buffers = (*reinterpret_cast<void***>(sc))[13];
    out->exec_cmd_lists = (*reinterpret_cast<void***>(queue))[10];
    wprintf(L"[vtable] Present=%p  ResizeBuffers=%p  ExecCmdLists=%p\n",
            out->present, out->resize_buffers, out->exec_cmd_lists);
    ok = true;

done:
    // IUnknown::Release is vtable slot 2
    if (sc)      vt<ULONG>(sc,      2);
    if (sc1)     vt<ULONG>(sc1,     2);
    if (queue)   vt<ULONG>(queue,   2);
    if (device)  vt<ULONG>(device,  2);
    if (warp)    vt<ULONG>(warp,    2);
    if (factory) vt<ULONG>(factory, 2);
    FreeLibrary(hD3d12);
    FreeLibrary(hDxgi);
    return ok;
}

// ---- PE helpers ----

static DWORD rva_to_offset(IMAGE_NT_HEADERS64* nt, DWORD rva) {
    IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++, s++)
        if (rva >= s->VirtualAddress && rva < s->VirtualAddress + s->Misc.VirtualSize)
            return s->PointerToRawData + (rva - s->VirtualAddress);
    return rva;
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

static bool is_loaded_in(HANDLE proc, const char* dll_name) {
    HMODULE mods[1024];
    DWORD needed = 0;
    if (!EnumProcessModules(proc, mods, sizeof(mods), &needed)) return false;
    char name[MAX_PATH];
    for (DWORD i = 0, n = needed / sizeof(HMODULE); i < n; i++)
        if (GetModuleBaseNameA(proc, mods[i], name, sizeof(name)) && !_stricmp(name, dll_name))
            return true;
    return false;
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

// ---- Manual mapper ----

static bool manual_map(HANDLE proc, const wchar_t* dll_path, const VtableHints* hints) {
    // 1. Read DLL
    HANDLE hf = CreateFileW(dll_path, GENERIC_READ, FILE_SHARE_READ,
                             nullptr, OPEN_EXISTING, 0, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        wprintf(L"[-] Cannot open DLL (err %lu): %ls\n", GetLastError(), dll_path);
        return false;
    }
    DWORD fsize = GetFileSize(hf, nullptr);
    wprintf(L"[map] DLL size: %lu bytes\n", fsize);
    if (fsize == INVALID_FILE_SIZE || fsize < sizeof(IMAGE_DOS_HEADER)) {
        wprintf(L"[-] Bad DLL size (err %lu)\n", GetLastError());
        CloseHandle(hf);
        return false;
    }
    std::vector<BYTE> buf(fsize);
    DWORD rd = 0;
    BOOL readOk = ReadFile(hf, buf.data(), fsize, &rd, nullptr);
    CloseHandle(hf);
    if (!readOk || rd != fsize) {
        wprintf(L"[-] Short read: %lu of %lu bytes (err %lu)\n", rd, fsize, GetLastError());
        return false;
    }

    // 2. Validate PE64. Every later step indexes into buf using header fields, so
    // the headers themselves have to be inside the file before we trust any of them.
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(buf.data());
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 ||
        static_cast<DWORD>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > fsize) {
        wprintf(L"[-] Not a valid PE file\n");
        return false;
    }
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(buf.data() + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE
            || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) {
        wprintf(L"[-] Not a valid x64 PE\n");
        return false;
    }
    if (nt->OptionalHeader.SizeOfHeaders > fsize || nt->OptionalHeader.SizeOfImage == 0) {
        wprintf(L"[-] PE headers are inconsistent with the file size\n");
        return false;
    }
    wprintf(L"[map] PE64 ok --%u sections  image size %lu\n",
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
        wprintf(L"[-] VirtualAllocEx (image) failed: %lu\n", GetLastError());
        return false;
    }
    wprintf(L"[map] Image allocated at %p (preferred %llx, delta %lld)\n",
            remoteBase, prefBase,
            reinterpret_cast<INT64>(remoteBase) - static_cast<INT64>(prefBase));

    // 4. Write headers
    WriteProcessMemory(proc, remoteBase, buf.data(), nt->OptionalHeader.SizeOfHeaders, nullptr);

    // 5. Write sections
    IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        if (!sec->SizeOfRawData) continue;
        char name[9]{}; memcpy(name, sec->Name, 8);
        // A truncated or hand-edited PE can point a section past the end of the
        // file; copying it would read off the end of our own buffer.
        if (static_cast<UINT64>(sec->PointerToRawData) + sec->SizeOfRawData > fsize ||
            static_cast<UINT64>(sec->VirtualAddress)   + sec->SizeOfRawData > imgSz) {
            wprintf(L"[-] Section %-8hs is out of bounds - aborting\n", name);
            VirtualFreeEx(proc, remoteBase, 0, MEM_RELEASE);
            return false;
        }
        WriteProcessMemory(proc, remoteBase + sec->VirtualAddress,
                           buf.data() + sec->PointerToRawData, sec->SizeOfRawData, nullptr);
        wprintf(L"[map] Section %-8hs  rva=%08lx  size=%lu\n",
                name, sec->VirtualAddress, sec->SizeOfRawData);
    }

    // 6. Relocations
    INT64 delta = reinterpret_cast<INT64>(remoteBase) - static_cast<INT64>(prefBase);
    if (delta) {
        auto& rd2 = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
        DWORD fixups = 0;
        if (rd2.VirtualAddress && rd2.Size) {
            auto* rb = reinterpret_cast<IMAGE_BASE_RELOCATION*>(
                buf.data() + rva_to_offset(nt, rd2.VirtualAddress));
            DWORD done = 0;
            while (done < rd2.Size && rb->VirtualAddress) {
                DWORD n = (rb->SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION)) / 2;
                auto* entries = reinterpret_cast<WORD*>(rb + 1);
                for (DWORD j = 0; j < n; j++) {
                    if ((entries[j] >> 12) != IMAGE_REL_BASED_DIR64) continue;
                    DWORD rva = rb->VirtualAddress + (entries[j] & 0xFFF);
                    DWORD64 val;
                    memcpy(&val, buf.data() + rva_to_offset(nt, rva), 8);
                    val += static_cast<DWORD64>(delta);
                    WriteProcessMemory(proc, remoteBase + rva, &val, 8, nullptr);
                    fixups++;
                }
                done += rb->SizeOfBlock;
                rb = reinterpret_cast<IMAGE_BASE_RELOCATION*>(
                    reinterpret_cast<BYTE*>(rb) + rb->SizeOfBlock);
            }
        }
        wprintf(L"[map] Applied %lu base relocations (delta=%lld)\n", fixups, delta);
    } else {
        wprintf(L"[map] No relocations needed (loaded at preferred base)\n");
    }

    // 7. Import resolution
    auto& id = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (id.VirtualAddress && id.Size) {
        auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(
            buf.data() + rva_to_offset(nt, id.VirtualAddress));
        while (desc->Name) {
            const char* dllName = reinterpret_cast<const char*>(
                buf.data() + rva_to_offset(nt, desc->Name));

            if (!is_loaded_in(proc, dllName)) {
                wprintf(L"[map] Remote-loading dependency: %hs ... ", dllName);
                bool loaded = remote_load(proc, dllName);
                wprintf(L"%ls\n", loaded ? L"ok" : L"FAILED");
            } else {
                wprintf(L"[map] Dependency already in target: %hs\n", dllName);
            }

            HMODULE hmod = LoadLibraryExA(dllName, nullptr, DONT_RESOLVE_DLL_REFERENCES);
            if (!hmod) hmod = LoadLibraryA(dllName);
            if (!hmod) {
                wprintf(L"[map] Cannot load %hs locally for resolution --skipping\n", dllName);
                desc++; continue;
            }

            DWORD intRVA = desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk;
            DWORD iatRVA = desc->FirstThunk;
            auto* thunk  = reinterpret_cast<IMAGE_THUNK_DATA64*>(
                buf.data() + rva_to_offset(nt, intRVA));

            DWORD resolved = 0, failed = 0;
            for (DWORD slot = 0; thunk->u1.AddressOfData; thunk++, slot++) {
                FARPROC fn = nullptr;
                if (thunk->u1.Ordinal & IMAGE_ORDINAL_FLAG64) {
                    fn = GetProcAddress(hmod, MAKEINTRESOURCEA(IMAGE_ORDINAL64(thunk->u1.Ordinal)));
                } else {
                    auto* ibn = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(
                        buf.data() + rva_to_offset(nt,
                            static_cast<DWORD>(thunk->u1.AddressOfData)));
                    fn = GetProcAddress(hmod, ibn->Name);
                    if (!fn) {
                        wprintf(L"  [!] Unresolved import: %hs!%hs\n", dllName, ibn->Name);
                        failed++;
                    }
                }
                DWORD64 addr = reinterpret_cast<DWORD64>(fn);
                WriteProcessMemory(proc, remoteBase + iatRVA + slot * sizeof(DWORD64),
                                   &addr, sizeof(addr), nullptr);
                if (fn) resolved++;
            }
            wprintf(L"[map] %hs: %lu resolved, %lu unresolved\n", dllName, resolved, failed);
            desc++;
        }
    }

    // 8. Write vtable hints so DllMain skips in-process device creation
    BYTE* remoteHints = nullptr;
    if (hints) {
        remoteHints = reinterpret_cast<BYTE*>(
            VirtualAllocEx(proc, nullptr, sizeof(VtableHints),
                           MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (remoteHints) {
            WriteProcessMemory(proc, remoteHints, hints, sizeof(VtableHints), nullptr);
            wprintf(L"[map] Vtable hints written at %p\n", remoteHints);
        } else {
            wprintf(L"[map] VirtualAllocEx (hints) failed: %lu --DLL will fall back\n",
                    GetLastError());
        }
    } else {
        wprintf(L"[map] No vtable hints --DLL will do in-process device creation\n");
    }

    // 9. Run DllMainCRTStartup via shellcode
    LoaderData ld;
    ld.base         = remoteBase;
    ld.dllmain      = remoteBase + nt->OptionalHeader.AddressOfEntryPoint;
    ld.vtable_hints = remoteHints;
    wprintf(L"[map] Entry point: %p  vtable hints: %p\n", ld.dllmain, ld.vtable_hints);

    SIZE_T shellSz  = sizeof(kShell);
    SIZE_T dataOff  = (shellSz + 7) & ~7u;
    SIZE_T totalSz  = dataOff + sizeof(LoaderData);
    auto* remoteMem = reinterpret_cast<BYTE*>(
        VirtualAllocEx(proc, nullptr, totalSz,
                       MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!remoteMem) {
        wprintf(L"[-] VirtualAllocEx (shellcode) failed: %lu\n", GetLastError());
        if (remoteHints) VirtualFreeEx(proc, remoteHints, 0, MEM_RELEASE);
        return false;
    }

    WriteProcessMemory(proc, remoteMem,           kShell, shellSz,    nullptr);
    WriteProcessMemory(proc, remoteMem + dataOff, &ld,    sizeof(ld), nullptr);

    HANDLE t = CreateRemoteThread(proc, nullptr, 0,
                                  reinterpret_cast<LPTHREAD_START_ROUTINE>(remoteMem),
                                  remoteMem + dataOff, 0, nullptr);
    if (!t) {
        wprintf(L"[-] CreateRemoteThread failed: %lu\n", GetLastError());
        VirtualFreeEx(proc, remoteMem,  0, MEM_RELEASE);
        if (remoteHints) VirtualFreeEx(proc, remoteHints, 0, MEM_RELEASE);
        return false;
    }
    wprintf(L"[map] Shellcode thread created, waiting up to 10 s for DllMain...\n");

    DWORD waitResult  = WaitForSingleObject(t, 10000);
    DWORD threadExit  = 0;
    GetExitCodeThread(t, &threadExit);
    CloseHandle(t);
    wprintf(L"[map] Thread finished: wait=%lu  DllMain returned %lu\n",
            waitResult, threadExit);

    VirtualFreeEx(proc, remoteMem, 0, MEM_RELEASE);
    // DllMain has returned and already copied VtableHints to its own static.
    if (remoteHints) VirtualFreeEx(proc, remoteHints, 0, MEM_RELEASE);
    // remoteBase is NOT freed --the injected DLL lives there.

    return threadExit != 0; // DllMain returns TRUE (1) on success
}

// ---- Entry point ----

int wmain(int argc, wchar_t* argv[]) {
    setvbuf(stdout, nullptr, _IONBF, 0); // disable buffering --output survives early crashes

    if (argc < 3) {
        wprintf(L"Usage: a9inject.exe <game.exe> <a9cheat.dll>\n");
        return 1;
    }

    const wchar_t* exeName = argv[1];
    const wchar_t* dllPath = argv[2];

    wchar_t fullDll[MAX_PATH];
    GetFullPathNameW(dllPath, MAX_PATH, fullDll, nullptr);
    wprintf(L"[*] Target exe : %ls\n", exeName);
    wprintf(L"[*] DLL path   : %ls\n", fullDll);

    // Check the DLL exists before wasting time waiting for the game
    if (GetFileAttributesW(fullDll) == INVALID_FILE_ATTRIBUTES) {
        wprintf(L"[-] DLL not found: %ls\n", fullDll);
        return 1;
    }

    wprintf(L"[*] Waiting for process (up to 30 s)...\n");
    DWORD pid = 0;
    for (int i = 0; i < 30 && !pid; i++) {
        pid = find_pid(exeName);
        if (!pid) { wprintf(L"    tick %d/30\r", i + 1); Sleep(1000); }
    }
    wprintf(L"\n");
    if (!pid) { wprintf(L"[-] Process not found: %ls\n", exeName); return 1; }
    wprintf(L"[+] Found PID: %lu\n", pid);

    HANDLE proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!proc) {
        DWORD err = GetLastError();
        wprintf(L"[-] OpenProcess failed: %lu", err);
        if (err == ERROR_ACCESS_DENIED)
            wprintf(L" (access denied --try running as Administrator)");
        wprintf(L"\n");
        return 1;
    }
    wprintf(L"[+] Process handle: %p\n", proc);

    wprintf(L"[*] Running vtable pre-discovery in injector process...\n");
    VtableHints hints{};
    bool hasHints = get_vtable_targets(&hints);
    wprintf(hasHints ? L"[+] Vtable hints ready\n" : L"[!] Vtable discovery failed --DLL will fall back to in-process\n");

    wprintf(L"[*] Manual-mapping DLL...\n");
    bool ok = manual_map(proc, fullDll, hasHints ? &hints : nullptr);
    CloseHandle(proc);

    if (!ok) { wprintf(L"[-] Injection failed\n"); return 1; }
    wprintf(L"[+] Done --DLL is running in %ls\n", exeName);
    return 0;
}
