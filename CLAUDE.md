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
| `game/racer_state.cpp` | Finds the RacerState struct by fingerprint — the racer entity is not one |
| `game/connection.cpp` | Hooks the connection-state setter; `features::online` rewrites Offline → Online |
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

Two different servers exist and they are not interchangeable:

- The registered `binary_ninja_mcp` client talks to **port 9009** (the plugin's REST
  bridge). If nothing is listening there its tools all fail with `connection refused`.
- Binary Ninja's own UI MCP server listens on **`http://127.0.0.1:24642/mcp`** and speaks
  streamable-HTTP JSON-RPC with `bn_*` tool names. Reach it directly with curl:
  `initialize` → keep the `MCP-Session-Id` header → `tools/call`. Files opened in the UI
  are not active for MCP until `bn_binary_view_set_active` (pick the **PE** view, not Raw).

Useful `bn_*` tools: `bn_string_list` (`query` substring), `bn_function_il`
(`level: hlil`, paginated), `bn_function_disassembly`, `bn_function_prototype_get`,
`bn_memory_read` (64 KB max — reads the file image, so `.data` is zeroes),
`bn_data_xrefs_to`, `bn_section_list`.

RVA = Binary Ninja VA − `0x140000000` (Asphalt 9 Steam x64 image base). Watch the digit
count: RVA `0x490ab10` is VA `0x14490ab10`, not `0x1490ab10`.

`bn_memory_read` on the PE header is the quickest way to refresh the build guard —
`e_lfanew` at base+0x3c, then `TimeDateStamp` at nt+0xc and `SizeOfImage` at nt+0x50.

### Known Asphalt 9 Steam x64 addresses

RVAs below are for the **2026-07-23** build (`SizeOfImage=0x07866000`,
`TimeDateStamp=0x6a624362`). The column after it is the same symbol on the
2026-04-14 build, kept because the delta is what makes the next re-derivation easy.

| Symbol | RVA (07-23) | was (04-14) | Notes |
|--------|-------------|-------------|-------|
| `Race::Update` | `0x38bcb50` | `0x48caef0` | per-frame; `int64_t(void* race, int64_t* deltaTicks)` — arg2 is an integer tick delta, **not** a float |
| `Race::Setup` | *unresolved* | `0x48c7c80` | prologue changed in the update; only feeds the Debug readout |
| `NitroActivate` | `0x38fd730` | `0x490ab10` | `int64_t(void* pB, int32_t state, float @ xmm1)` — 1=on, 0=off, 3=depleted; third arg unidentified |
| `NitroMaxTotal` | `0x3614060` | `0x4666cb0` | `(owner, int32* out) -> out` |
| `SetEncFloat` | *unresolved* | `0x2a2ec0` | XOR-encrypts float into 3 redundant tamper-check slots |
| `GetEncFloat` | *unresolved* | `0x2b5a40` | Decrypts; fires tamper handler if slots diverge |
| `GetEncInt` | *unresolved* | `0x238e80` | second encrypted system |
| `SetEncInt` | `0x275000` | `0x23a6a0` | second encrypted system |
| AppManager global | *unresolved* | `0x6e8e4a0` | `.data` singleton — `*(base + RVA)` = AppManager* |
| `SetConnectionState` | `0xb74620` | `0x1e46310` | `(this, int32 newState)`; state kept at `this+0x7bc`, 13 call sites all funnel through it |
| RacerState serialiser | `0x37f38b0` | `0x5e2f9a0` | pairs every field name with its offset; the source of truth for `RS_*` |

### Re-deriving after a game update

The struct offsets have survived every update so far; it is the RVAs that move.
Two techniques, neither of which needs the new binary analysed in Binary Ninja:

1. **Prologue matching.** Keep the *old* build open in BN, read the first ~96
   bytes of each known function with `bn_memory_read`, and search the new exe on
   disk for that byte string. Take the longest prefix that matches exactly once.
   Works well for large or distinctive functions; fails for small
   template-generated helpers (the encrypted-value accessors have many
   near-identical siblings — one of them tied exactly), and those are worth
   leaving at 0 rather than guessing.
2. **Decoding the serialiser.** Once `RACER_STATE_SERIALISER_RVA` is located, its
   body is a run of `48 8D 05 <disp32>` (name) followed by `49 8D 4x <imm8>`
   (field) pairs. Walking those bytes recovers the whole `RS_*` layout from the
   file, and getting readable field names back out is itself proof the function
   was identified correctly.

Fill in the AOB patterns in `offsets.h` for anything re-derived this way — both
current patterns are unique in `.text` at 16 bytes, so the next patch resolves
them with no work at all.

## Key details

- **Static linking:** `-static` embeds MinGW runtimes. Injection fails if the DLL imports `libstdc++` or `libgcc`.
- **Header case:** Use lowercase includes (`<windows.h>`, `<d3d12.h>`) — MinGW on Linux is case-sensitive.
- **VP matrix:** Row-major (DirectX). `world_to_screen()` expects `float[16]` row-major.
- **No ImGui .ini:** `io.IniFilename = nullptr`.
- **Encrypted fields:** Nitro charge (and possibly others) use XOR-slot encryption. Always use `SetEncFloat`/`GetEncFloat` — direct writes trigger the tamper handler.
- **Per-frame call site:** All feature logic runs inside `hk_race_update`. `s_base` (module base) is in scope.
- **Logging:** `logger::write()` in `utils/log.h` only. It is printf-formatted (`%p`/`%f` work), bounds-checked, and lock-free — the log file is opened `FILE_APPEND_DATA` so concurrent writes cannot interleave. Never reintroduce a per-file `wvsprintfA` helper: that API silently mishandles `%p`/`%f` and has no bounds checking.
- **Speed hack = delta-time scaling:** there is no single car-speed field. `hk_race_update` scales `*(int64_t*)arg2` before calling the trampoline and restores the caller's value afterwards, so the whole simulation advances faster. The delta is an **integer tick count** (`mov rax, qword [rdx]` / `add qword [rbx+0x2c8], rax`), unit not identified — `scale_delta()` logs the first value seen, ignores anything outside `0 < dt <= 1e9`, and clamps the scaled result to the same bound.
- **Invulnerability:** the flag at `RacerState + RS_IS_INVULNERABLE` is cleared by the game when the grace period ends, so it is rewritten every frame for the local player. It writes only into a struct `game::racer_state::resolve()` located, and only when the byte already reads 0 or 1 — anything else logs once and stops.
- **`RS_*` offsets are confirmed, the base pointer was not.** `sub_145e2f9a0` is the state serialiser and pairs every field name with its offset (`lea rax, [rel "isInvulnerable"]` then `lea rax, [r8+0x14]`), so the layout is settled. But `*(racer + RACER_ENTITY)` is a polymorphic car object — Race::Update does `mov rax,[rbx]` / `call [rax+0x48]` through it, so bytes 0..7 are a vtable and cannot also be `normalizedNitroPoints` at +0x04. Applying `RS_*` to the entity, as the code used to, reads and writes the wrong object.
- **RacerState is located at runtime:** `game::racer_state::resolve()` fingerprints candidates — seventeen consecutive bools at +0x08..+0x18, a normalised quaternion at +0x34, and `[0,1]`/`[-1,1]` floats — searching the entity and the racer both directly and one pointer deep. It caches the hit, re-verifies it each frame, and re-probes if it stops matching. The Debug tab shows where it landed. If nothing matches, the snapshot and the invuln write are skipped rather than aimed at a guess.
- **Never go offline:** `features::online` does not write the state field. `game::connection` hooks the one setter every transition passes through and substitutes `CONN_ONLINE` for `CONN_OFFLINE`/`CONN_OFFLINE_MODE`, so all thirteen call sites are covered without having to find the owning object. Substituting rather than dropping the call keeps observers firing. Default off: if the network really is down, flows that wait on the server hang instead of failing over to offline mode.
- **Reactive UI:** The game's HUD reads values through an observable/subscription layer. Direct memory writes update what game logic reads but won't refresh the displayed number until the next server-pushed observable notification.
- **Game build guard:** every RVA is build-specific. On attach the DLL logs `[build] ... SizeOfImage=... TimeDateStamp=...`; paste those into `EXPECTED_*` in `offsets.h` and a wrong build skips the race hooks instead of patching random code. Hook targets are also checked to land in an executable section, and `RACE_*_PATTERN` (AOB, empty by default) takes precedence over the RVA when filled in.
- **VP matrix is searched, not hardcoded:** `features/camera.cpp` scans memory for a `float[16]` that projects the known racer positions on screen, then re-verifies it across frames before trusting it. Reads go through `ReadProcessMemory` on our own process so a page freed mid-scan fails the read instead of faulting.
- **Unload safety:** every hook body opens with `hookguard::Scope`; `hook::d3d12::shutdown()` drains that count after `MH_DisableHook`. When manual-mapped, `FreeLibrary` cannot unmap the image, so it stays resident but inert.
