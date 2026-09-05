# a9tool

DLL-injection harness for testing anti-cheat validation in Direct3D 12 games. `a9cheat.dll` injects into a running game process; `a9inject.exe` performs the injection.

## Working style

**If something doesn't work, try alternative approaches — never accept failure silently.** Exhaust alternatives (different API, different hook site, different offset derivation, patching strategy, fallback logic) before concluding something is impossible. State what was tried and what the next attempt is.

## Build

CMake 3.20+ · MinGW-w64 · static linking (no runtime DLL deps in the injected DLL).

```powershell
.\build.ps1        # Ninja first, falls back to MinGW Makefiles
```

Outputs: `build/cheat/a9cheat.dll`, `build/injector/a9inject.exe`

**Inject:** `a9inject.exe MyGame.exe a9cheat.dll`

## Architecture

### `cheat/` — injected DLL

| Path | Role |
|------|------|
| `dllmain.cpp` | `DLL_PROCESS_ATTACH` → background thread → `hooks::init()` |
| `offsets.h` | All game RVAs and struct field offsets |
| `hooks/d3d12_hook.cpp` | Vtable hook setup + ImGui render loop |
| `game/race.cpp` | `Race::Update` + `Race::Setup` trampolines; per-frame feature dispatch |
| `features/features.h` | All feature namespace declarations (`speedhack`, `nitro`, `invuln`, `tokens`) |
| `features/<name>.cpp` | One feature each: state definitions + implementation |
| `features/esp.cpp` | Minimap panel + world-space boxes (needs `features/camera`) |
| `features/camera.cpp` | Background search for the view-projection matrix; verified against moving racers |
| `features/tokens.cpp` | Token override — pointer chain resolve (`tokens::resolve`) + write each frame |
| `features/config.cpp` | Table-driven ini load/save next to the DLL |
| `features/menu.cpp` | ImGui window; INSERT = toggle, END = unload |
| `utils/log.cpp` | `logger::write()` — the only logging path; printf-formatted, thread-safe |
| `utils/memory.cpp` | `pattern_scan`, `rip_relative`, `read<T>`, `write<T>`, `read_chain` |
| `utils/math.cpp` | `world_to_screen()`, `distance()` |
| `utils/crash.cpp` | VEH handler: exception + register dump + stack walk + one minidump |
| `utils/unwind.cpp` | Registers `.pdata` with `RtlAddFunctionTable` for the manual-mapped image |
| `utils/hookguard.h` | Refcount of threads inside hook bodies; shutdown drains it before unload |
| `utils/comptr.h` | Minimal COM smart pointer (no WRL dependency) |

### D3D12 hook strategy

1. Throwaway device + swapchain at startup to extract vtable pointers.
2. MinHook patches three vtable slots: `Present` [8], `ResizeBuffers` [13], `ExecuteCommandLists` [10].
3. ImGui renders onto game back buffers via per-frame command allocators + CPU/GPU fence sync.
4. WndProc subclassed for keyboard input; input is swallowed while the menu has focus.

### `injector/`

`main.cpp` — manual PE mapper (sections, relocations, imports, shellcode call into
`DllMainCRTStartup`), plus injector-side D3D12 vtable pre-discovery passed to `DllMain`
through `lpvReserved`. Built with `-municode`.

### `vendor/`

`imgui/` — Dear ImGui D3D12+Win32 backends · `minhook/` — inline vtable patching

## Adding a feature

Full walkthrough: `docs/feature-guide.md`. Short version:

1. Add offset constants to `offsets.h` — no raw hex in feature or hook code.
2. Declare namespace in `features/features.h` (`enabled`, config vars, `tick(uintptr_t base)`).
3. Implement `features/<name>.cpp` — state definitions, pointer chain + `mem::write`.
4. Call `features::<name>::tick(s_base)` in `hk_race_update` (`game/race.cpp`).
5. Add ImGui control to the Race tab in `features/menu.cpp`.
6. Add a row to `kEntries` in `features/config.cpp` so the setting persists.
7. Add `features/<name>.cpp` to `cheat/CMakeLists.txt`.

## Offset discovery (Binary Ninja MCP)

MCP tools are available when the `.bndb` is open in a Claude Code session.

1. `list_strings_filter` — find field/function names.
2. `get_xrefs_to` — trace the call chain up to the singleton constructor.
3. `decompile_function` — read struct field assignments in HLIL.
4. `list_sections` — confirm the global is in `.data` (read-write), not `.rdata`.
5. RVA = Binary Ninja VA − `0x140000000` (Asphalt 9 Steam x64 image base).

### Known Asphalt 9 Steam x64 addresses

| Symbol | RVA | Notes |
|--------|-----|-------|
| `Race::Update` | `0x48caef0` | per-frame; arg1=Race*, arg2=float* deltaTime |
| `Race::Setup` | `0x48c7c80` | once post-construction; arg1 = race+0x4c0 |
| `NitroActivate` | `0x490ab10` | `(pB, state)` — 1=on, 0=off, 3=depleted |
| `SetEncFloat` | `0x2a2ec0` | XOR-encrypts float into 3 redundant tamper-check slots |
| `GetEncFloat` | `0x2b5a40` | Decrypts; fires tamper handler if slots diverge |
| AppManager global | `0x6e8e4a0` | `.data` singleton — `*(base + RVA)` = AppManager* |

## Key details

- **Static linking:** `-static` embeds MinGW runtimes. Injection fails if the DLL imports `libstdc++` or `libgcc`.
- **Header case:** Use lowercase includes (`<windows.h>`, `<d3d12.h>`) — MinGW on Linux is case-sensitive.
- **VP matrix:** Row-major (DirectX). `world_to_screen()` expects `float[16]` row-major.
- **No ImGui .ini:** `io.IniFilename = nullptr`.
- **Encrypted fields:** Nitro charge (and possibly others) use XOR-slot encryption. Always use `SetEncFloat`/`GetEncFloat` — direct writes trigger the tamper handler.
- **Per-frame call site:** All feature logic runs inside `hk_race_update`. `s_base` (module base) is in scope.
- **Logging:** `logger::write()` in `utils/log.h` only. It is printf-formatted (`%p`/`%f` work), bounds-checked, and lock-free — the log file is opened `FILE_APPEND_DATA` so concurrent writes cannot interleave. Never reintroduce a per-file `wvsprintfA` helper: that API silently mishandles `%p`/`%f` and has no bounds checking.
- **Speed hack = delta-time scaling:** there is no single car-speed field. `hk_race_update` scales `*(float*)arg2` before calling the trampoline and restores the caller's value afterwards, so the whole simulation advances faster. `scale_delta()` passes dt through untouched unless it looks like a real frame time (`0 < dt < 1`) and caps the scaled step at 0.5 s.
- **Invulnerability:** the flag at `entity + RS_IS_INVULNERABLE` is cleared by the game when the grace period ends, so it is rewritten every frame for the local player.
- **Reactive UI:** The game's HUD reads values through an observable/subscription layer. Direct memory writes update what game logic reads but won't refresh the displayed number until the next server-pushed observable notification.
- **Game build guard:** every RVA is build-specific. On attach the DLL logs `[build] ... SizeOfImage=... TimeDateStamp=...`; paste those into `EXPECTED_*` in `offsets.h` and a wrong build skips the race hooks instead of patching random code. Hook targets are also checked to land in an executable section, and `RACE_*_PATTERN` (AOB, empty by default) takes precedence over the RVA when filled in.
- **VP matrix is searched, not hardcoded:** `features/camera.cpp` scans memory for a `float[16]` that projects the known racer positions on screen, then re-verifies it across frames before trusting it. Reads go through `ReadProcessMemory` on our own process so a page freed mid-scan fails the read instead of faulting.
- **Unload safety:** every hook body opens with `hookguard::Scope`; `hook::d3d12::shutdown()` drains that count after `MH_DisableHook`. When manual-mapped, `FreeLibrary` cannot unmap the image, so it stays resident but inert.
