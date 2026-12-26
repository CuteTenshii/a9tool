# a9tool

DLL-injection harness for validating anti-cheat coverage in a Direct3D 12 racing game.
It injects an ImGui overlay into a running game process and exposes a set of client-side
modifications, so you can check which of them the server actually notices.

What each toggle is really asking:

| Feature | Question it answers |
|---|---|
| ESP | Are all racer positions broadcast to every client, or only the nearby ones? |
| Speed hack | Does the server validate progress and speed, or trust the client's simulation? |
| Infinite nitro | Is nitro charge server-authoritative, or reconstructed from client state? |
| Invulnerability | Is the wreck/respawn state checked server-side? |
| Token override | Is the currency balance re-derived server-side on every transaction? |

---

## Architecture

```
a9tool/
├── cheat/                    injected DLL (a9cheat.dll)
│   ├── offsets.h             every game address and struct offset, plus the build guard
│   ├── dllmain.cpp           attach → register unwind info → worker thread → hooks
│   ├── hooks/
│   │   └── d3d12_hook        Present / ResizeBuffers / ExecuteCommandLists + ImGui loop
│   ├── game/
│   │   └── race              Race::Update + Race::Setup trampolines, per-frame dispatch
│   ├── features/
│   │   ├── esp               minimap panel + world-space boxes
│   │   ├── camera            runtime search for the view-projection matrix
│   │   ├── scanner           value scanner: first/next scan, freeze list
│   │   ├── speedhack         scales the delta time Race::Update runs on
│   │   ├── nitro             holds the encrypted nitro charge at its configured max
│   │   ├── invuln            rewrites the local player isInvulnerable flag
│   │   ├── tokens            currency pointer chain resolve + write
│   │   ├── config            table-driven ini load/save, autosaved on change
│   │   └── menu              ImGui window, all toggles
│   └── utils/
│       ├── log               the one logging path: printf-formatted, append-atomic
│       ├── memory            pattern scanner, typed r/w, PE identity + section checks
│       ├── math              world_to_screen (row-major VP matrix)
│       ├── crash             VEH: exception report, stack walk, minidump
│       ├── unwind            registers .pdata for the manually-mapped image
│       ├── hookguard         refcount so unload waits for hook bodies to return
│       └── comptr            minimal COM smart pointer (no WRL dependency)
├── injector/                 standalone EXE (a9inject.exe)
│   └── main.cpp              vtable pre-discovery + manual PE mapper
├── vendor/
│   ├── imgui/                Dear ImGui with D3D12 + Win32 backends
│   └── minhook/              MinHook for inline patching
├── cmake/
│   └── mingw-w64.cmake       MinGW-w64 cross-compilation toolchain
├── docs/feature-guide.md     how to add a feature, end to end
└── scripts/
    ├── build.ps1             configure + build (Windows, MSVC)
    └── inject-proton.sh      inject under Steam Proton (Linux)
```

### Injection

`a9inject.exe` does not use `LoadLibrary`. It manually maps the DLL: allocates the image
in the target, writes the sections, applies base relocations, resolves imports (remote-
loading any dependency the target does not already have), then runs `DllMainCRTStartup`
through a small shellcode stub.

Before mapping, the injector creates a throwaway WARP D3D12 device and swapchain **in its
own process** and reads the vtable slots it needs, passing them to `DllMain` via
`lpvReserved`. That keeps the injected DLL from creating a D3D12 device inside the game,
which is what would otherwise risk a `DXGI_ERROR_DEVICE_REMOVED` on the game's own device.
If pre-discovery fails, the DLL falls back to doing it in-process.

Because a manually-mapped image is not in the loader's module list, the DLL registers its
own `.pdata` with `RtlAddFunctionTable` on attach — without that, nothing can unwind
through its frames and the crash handler cannot walk its own stack.

### Hook strategy

| Hook | Vtable index | Purpose |
|---|---|---|
| `IDXGISwapChain::Present` | 8 | Render the ImGui overlay each frame |
| `IDXGISwapChain::ResizeBuffers` | 13 | Recreate render targets on resize |
| `ID3D12CommandQueue::ExecuteCommandLists` | 10 | Capture the game's DIRECT command queue |
| `Race::Update` | RVA | Per-frame feature dispatch and racer snapshots |
| `Race::Setup` | RVA | Capture the Race object pointer |

ImGui renders onto the game's own back buffers with per-frame command allocators and a
fence for GPU sync. Input arrives through a `SetWindowLongPtrW` WndProc subclass, which
also swallows input while the menu has focus so the car does not drive itself.

---

## Prerequisites

Install Visual Studio 2022 (or the free [Build Tools](https://visualstudio.microsoft.com/downloads/#build-tools-for-visual-studio-2022))
with the **Desktop development with C++** workload, and
[CMake](https://cmake.org/download/) (or let `scripts\build.ps1` find it under
`C:\Program Files\CMake`).

**Vendors** — fetch once via submodules before building:

```powershell
git submodule update --init
```

---

## Build

```powershell
.\scripts\build.ps1
```

Output:
- `build/cheat/a9cheat.dll`
- `build/injector/a9inject.exe`

The script locates Visual Studio via `vswhere`, configures with CMake's default
Visual Studio generator (`-A x64`), and builds the Release config. It verifies the
DLL carries no CRT DLL imports (`vcruntime*`, `msvcp*`, `ucrtbase`) — the root
CMakeLists pins the static CRT (`/MT`) for exactly that reason, since the injected
DLL cannot rely on any runtime being present in the game process.

---

## Usage

```powershell
.\build\injector\Release\a9inject.exe MyGame.exe .\build\cheat\Release\a9cheat.dll
```

The injector waits up to 30 seconds for the process to appear, so it can be started first.

### In-game controls

| Key | Action |
|---|---|
| `INSERT` | Toggle menu |
| `END` | Unload cleanly |

Settings are written to `a9tool_settings.ini` next to the DLL, a few seconds after any
change and again on unload.

### Finding values with the Scan tab

Most account-side numbers (fuel, condition progress, currency) are easier to find while
the game runs than in a disassembler. Type the number the game is showing, **First scan**,
do something that changes it, then **Next: exact** with the new number — or
**Decreased** / **Changed** if you cannot read the exact value. Repeat until a handful of
addresses remain, then **freeze** one: it gets rewritten every frame.

Scanning only covers writable committed pages and reads through `ReadProcessMemory`, so a
page freed mid-scan fails that read rather than faulting the game.

### Logs

`%TEMP%\a9cheat_debug.txt` — everything the DLL does, including the `[build]` line
described below. On a fatal exception the crash handler adds a register dump and stack
trace there and writes `%TEMP%\a9cheat_crash_<pid>.dmp` for a debugger.

---

## Game version guard

Every address in `offsets.h` is a hardcoded RVA for one specific build. Against a
different build they point into unrelated code, so hooking them kills the game with no
useful clue why.

Two things guard against that:

1. Each hook target is checked to be inside an executable section of the running image
   before anything is patched.
2. On attach the DLL logs the running image's identity:

   ```
   [build] base=00007FF6...  SizeOfImage=0x0abc1234  TimeDateStamp=0x65f0a1b2
   ```

   Paste those two values into `EXPECTED_SIZE_OF_IMAGE` / `EXPECTED_TIMESTAMP` in
   `offsets.h`. From then on a mismatched build skips the race hooks entirely and the
   menu says so, instead of crashing. They are currently set to the build the offsets
   were derived from (`SizeOfImage=0x07cd3000`, `TimeDateStamp=0x6ad0ebb2`), so a game
   update will disable offset-dependent features until the offsets are re-derived.

`offsets.h` also has `RACE_UPDATE_PATTERN` / `RACE_SETUP_PATTERN`. Fill either with an
IDA-style AOB signature (`"48 89 5C 24 ? 55 56"`) and it is used in preference to the
RVA, which lets the tool survive a game patch. Empty means RVA only.

---

## Finding offsets

Full walkthrough in [docs/feature-guide.md](docs/feature-guide.md). The scanner helpers:

```cpp
// Locate a pointer global via AOB pattern
uintptr_t addr = mem::pattern_scan_module(nullptr, "48 8B 05 ? ? ? ? 48 8B 88");

// Resolve the RIP-relative operand that follows (common for pointer globals)
uintptr_t worldPtr = mem::rip_relative(addr);

// Follow a pointer chain
Vec3 pos = mem::read_chain<Vec3>(worldPtr, {0x20, 0x148, 0x80});
```

### Encrypted fields

Some values (nitro charge among them) are stored XOR-encrypted across three redundant
slots, with a tamper handler that fires if they diverge. Writing those directly trips it;
go through the game's own getter/setter instead — see `GET_ENC_FLOAT_RVA` /
`SET_ENC_FLOAT_RVA` in `offsets.h` and their use in `game/race.cpp`.

---

## The camera matrix search

World-space ESP needs a view-projection matrix, and there is no offset for one. Rather
than hardcode an address, the **ESP** tab has a *Find camera matrix* button: a background
thread walks the address space looking for a `float[16]` that projects the racer positions
(already known from the `Race::Update` snapshot) onto plausible screen coordinates.

A candidate has to keep working for several frames while the cars are moving before it is
trusted, which is what rules out coincidences; both row-major and column-major storage are
tested. Run it while actually driving, with other cars on track — it needs at least three
racers visible to judge a candidate.

---

## Locating RacerState

Position, velocity, throttle, nitro and the invulnerability flag all live in a `RacerState`
struct. Its layout is confirmed from the game's own state serialiser, which pairs each
field name with its offset — but the object the racer list hands you is a car object with
a vtable, not that struct.

So the struct is found rather than assumed: `game::racer_state` fingerprints candidates
(seventeen consecutive bools at `+0x08..+0x18`, a normalised quaternion, throttle and
steering inside `[-1,1]`) across the entity and the racer, both directly and one pointer
deep. The Debug tab shows where it landed. When nothing matches, the features that depend
on it stand down instead of writing into whatever happens to be there.

---

## Reactive UI limitation

The game drives its HUD through an observable/subscription layer. Writing a struct field
changes what game logic reads, but the *displayed* number stays cached until the next
server-pushed notification. That is expected: the question these tests ask is what the
server validates, not what the HUD shows.

---

## Notes

- Windows SDK headers are included lowercase (`<windows.h>`, `<psapi.h>`) — MinGW-w64
  stores them case-sensitively.
- `utils/comptr.h` replaces `<wrl/client.h>`, which is unreliable under MinGW.
- The D3D12 backend needs `d3dcompiler.dll` at runtime (present in every DirectX install).
- Unloading with `END` removes the hooks and waits for any in-flight hook body to return.
  When manual-mapped, `FreeLibrary` cannot actually unmap the image, so the memory stays
  resident until the game exits — the code is inert by then.
