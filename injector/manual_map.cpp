#include "manual_map.h"
#include "log.h"
#include "process.h"
#include <psapi.h>
#include <cstring>
#include <unordered_map>
#include <vector>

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

// Turns this process's function addresses into the target's: Wine can map a
// system DLL at a different base in each process.
class ImportRebaser {
public:
    explicit ImportRebaser(HANDLE proc) : m_proc(proc), m_modules(list_modules(proc)) {}

    DWORD64 rebase(FARPROC fn, const char* imported_dll) {
        const auto addr = reinterpret_cast<DWORD64>(fn);
        HMODULE owner = local_owner_of(reinterpret_cast<const void*>(fn));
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

static bool read_file(const wchar_t* path, std::vector<BYTE>& out) {
    HANDLE hf = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ,
                             nullptr, OPEN_EXISTING, 0, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        ilog(L"[-] Cannot open DLL (err %lu): %ls\n", GetLastError(), path);
        return false;
    }
    DWORD fsize = GetFileSize(hf, nullptr);
    ilog(L"[map] DLL size: %lu bytes\n", fsize);
    if (fsize == INVALID_FILE_SIZE || fsize < sizeof(IMAGE_DOS_HEADER)) {
        ilog(L"[-] Bad DLL size (err %lu)\n", GetLastError());
        CloseHandle(hf);
        return false;
    }
    out.resize(fsize);
    DWORD rd = 0;
    BOOL readOk = ReadFile(hf, out.data(), fsize, &rd, nullptr);
    CloseHandle(hf);
    if (!readOk || rd != fsize) {
        ilog(L"[-] Short read: %lu of %lu bytes (err %lu)\n", rd, fsize, GetLastError());
        return false;
    }
    return true;
}

// Null unless it is an x64 PE whose headers are inside the file: every later step trusts them.
static IMAGE_NT_HEADERS64* checked_headers(std::vector<BYTE>& file) {
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(file.data());
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 ||
        static_cast<DWORD>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > file.size()) {
        ilog(L"[-] Not a valid PE file\n");
        return nullptr;
    }
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(file.data() + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE
            || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) {
        ilog(L"[-] Not a valid x64 PE\n");
        return nullptr;
    }
    if (nt->OptionalHeader.SizeOfHeaders > file.size() ||
        nt->OptionalHeader.SizeOfHeaders > nt->OptionalHeader.SizeOfImage) {
        ilog(L"[-] PE headers are inconsistent with the file size\n");
        return nullptr;
    }
    ilog(L"[map] PE64 ok --%u sections  image size %lu\n",
            nt->FileHeader.NumberOfSections, nt->OptionalHeader.SizeOfImage);
    return nt;
}

static BYTE* allocate_image(HANDLE proc, const IMAGE_NT_HEADERS64& nt) {
    const DWORD   size      = nt.OptionalHeader.SizeOfImage;
    const DWORD64 preferred = nt.OptionalHeader.ImageBase;
    void* base = VirtualAllocEx(proc, reinterpret_cast<void*>(preferred), size,
                                MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!base)
        base = VirtualAllocEx(proc, nullptr, size,
                              MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!base) {
        ilog(L"[-] VirtualAllocEx (image) failed: %lu\n", GetLastError());
        return nullptr;
    }
    ilog(L"[map] Image allocated at %p (preferred %llx, delta %lld)\n", base, preferred,
            reinterpret_cast<INT64>(base) - static_cast<INT64>(preferred));
    return static_cast<BYTE*>(base);
}

static bool copy_sections(const std::vector<BYTE>& file, IMAGE_NT_HEADERS64* nt,
                          std::vector<BYTE>& image) {
    memcpy(image.data(), file.data(), nt->OptionalHeader.SizeOfHeaders);

    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        if (!sec->SizeOfRawData) continue;
        char name[9]{}; memcpy(name, sec->Name, 8);
        // A truncated or hand-edited PE can point a section past the end of the
        // file; copying it would read off the end of our own buffer.
        if (static_cast<UINT64>(sec->PointerToRawData) + sec->SizeOfRawData > file.size() ||
            static_cast<UINT64>(sec->VirtualAddress)   + sec->SizeOfRawData > image.size()) {
            ilog(L"[-] Section %-8hs is out of bounds - aborting\n", name);
            return false;
        }
        memcpy(image.data() + sec->VirtualAddress,
               file.data() + sec->PointerToRawData, sec->SizeOfRawData);
        ilog(L"[map] Section %-8hs  rva=%08lx  size=%lu\n",
                name, sec->VirtualAddress, sec->SizeOfRawData);
    }
    return true;
}

// Delta is how far the image ends up from the base it was linked for.
static bool relocate(std::vector<BYTE>& image, const IMAGE_DATA_DIRECTORY& relocations,
                     INT64 delta) {
    if (!delta) {
        ilog(L"[map] No relocations needed (loaded at preferred base)\n");
        return true;
    }
    DWORD fixups = 0;
    if (relocations.VirtualAddress && relocations.Size) {
        auto* rb = reinterpret_cast<IMAGE_BASE_RELOCATION*>(image.data() +
                                                            relocations.VirtualAddress);
        DWORD done = 0;
        while (done < relocations.Size && rb->VirtualAddress) {
            DWORD n = (rb->SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION)) / 2;
            auto* entries = reinterpret_cast<WORD*>(rb + 1);
            for (DWORD j = 0; j < n; j++) {
                if ((entries[j] >> 12) != IMAGE_REL_BASED_DIR64) continue;
                DWORD rva = rb->VirtualAddress + (entries[j] & 0xFFF);
                DWORD64 val;
                if (static_cast<UINT64>(rva) + sizeof(val) > image.size()) {
                    ilog(L"[-] Relocation at %08lx is out of bounds - aborting\n", rva);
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
    return true;
}

// Null when there are none or they could not be written: the DLL then creates a device itself.
static BYTE* write_hints(HANDLE proc, const VtableHints* hints) {
    if (!hints) {
        ilog(L"[map] No vtable hints --DLL will do in-process device creation\n");
        return nullptr;
    }
    auto* remote = static_cast<BYTE*>(
        VirtualAllocEx(proc, nullptr, sizeof(VtableHints),
                       MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!remote) {
        ilog(L"[map] VirtualAllocEx (hints) failed: %lu --DLL will fall back\n",
                GetLastError());
        return nullptr;
    }
    WriteProcessMemory(proc, remote, hints, sizeof(VtableHints), nullptr);
    ilog(L"[map] Vtable hints written at %p\n", remote);
    return remote;
}

// Runs the DLL's entry point on a thread of the target. False when it could not or refused.
static bool run_entry_point(HANDLE proc, const LoaderData& ld) {
    ilog(L"[map] Entry point: %p  vtable hints: %p\n", ld.dllmain, ld.vtable_hints);

    SIZE_T shellSz  = sizeof(kShell);
    SIZE_T dataOff  = (shellSz + 7) & ~7u;
    SIZE_T totalSz  = dataOff + sizeof(LoaderData);
    auto* remoteMem = reinterpret_cast<BYTE*>(
        VirtualAllocEx(proc, nullptr, totalSz,
                       MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!remoteMem) {
        ilog(L"[-] VirtualAllocEx (shellcode) failed: %lu\n", GetLastError());
        return false;
    }

    WriteProcessMemory(proc, remoteMem,           kShell, shellSz,    nullptr);
    WriteProcessMemory(proc, remoteMem + dataOff, &ld,    sizeof(ld), nullptr);

    HANDLE t = CreateRemoteThread(proc, nullptr, 0,
                                  reinterpret_cast<LPTHREAD_START_ROUTINE>(remoteMem),
                                  remoteMem + dataOff, 0, nullptr);
    if (!t) {
        ilog(L"[-] CreateRemoteThread failed: %lu\n", GetLastError());
        VirtualFreeEx(proc, remoteMem, 0, MEM_RELEASE);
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
    return threadExit != 0; // DllMain returns TRUE (1) on success
}

bool manual_map(HANDLE proc, const wchar_t* dll_path, const VtableHints* hints) {
    std::vector<BYTE> file;
    if (!read_file(dll_path, file)) return false;
    IMAGE_NT_HEADERS64* const nt = checked_headers(file);
    if (!nt) return false;
    BYTE* const remoteBase = allocate_image(proc, *nt);
    if (!remoteBase) return false;

    // Laid out in this process, so that the target takes one write instead of one per
    // section, relocation and import.
    std::vector<BYTE> image(nt->OptionalHeader.SizeOfImage);
    const auto& directories = nt->OptionalHeader.DataDirectory;
    const INT64 delta       = reinterpret_cast<INT64>(remoteBase) -
                              static_cast<INT64>(nt->OptionalHeader.ImageBase);
    if (!copy_sections(file, nt, image) ||
        !relocate(image, directories[IMAGE_DIRECTORY_ENTRY_BASERELOC], delta)) {
        VirtualFreeEx(proc, remoteBase, 0, MEM_RELEASE);
        return false;
    }
    const IMAGE_DATA_DIRECTORY& imports = directories[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (imports.VirtualAddress && imports.Size)
        resolve_imports(proc, image.data(), imports.VirtualAddress);

    if (!WriteProcessMemory(proc, remoteBase, image.data(), image.size(), nullptr)) {
        ilog(L"[-] WriteProcessMemory (image) failed: %lu\n", GetLastError());
        VirtualFreeEx(proc, remoteBase, 0, MEM_RELEASE);
        return false;
    }

    BYTE* const remoteHints = write_hints(proc, hints);
    const LoaderData ld{ remoteBase, remoteBase + nt->OptionalHeader.AddressOfEntryPoint,
                         remoteHints };
    const bool running = run_entry_point(proc, ld);
    // DllMain has returned and already copied VtableHints to its own static.
    if (remoteHints) VirtualFreeEx(proc, remoteHints, 0, MEM_RELEASE);
    // remoteBase is never freed from here on: the DLL may be running in it.
    return running;
}
