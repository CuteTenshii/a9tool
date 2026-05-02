# a9tool

DLL-injection harness for validating anti-cheat coverage in a Direct3D 12 multiplayer game. Tests two server-trust assumptions:

- **ESP** — are all player positions broadcast to every client, or only nearby/visible ones?
- **Speed hack** — does the server validate movement speed, or trust the client?

---

## Architecture

```
a9tool/
├── cheat/                  injected DLL (a9cheat.dll)
│   ├── offsets.h           all game-specific addresses — fill this in first
│   ├── hooks/
│   │   └── d3d12_hook      hooks IDXGISwapChain::Present to render ImGui overlay
│   ├── features/
│   │   ├── esp             reads player positions, projects to screen, draws boxes
│   │   ├── speedhack       writes car speed float each frame
│   │   └── menu            ImGui window, toggles all features
│   └── utils/
│       ├── memory          pattern scanner, typed r/w, pointer chain helper
│       └── math            world_to_screen (row-major VP matrix)
├── injector/               standalone EXE (a9inject.exe)
│   └── main.cpp            CreateRemoteThread + LoadLibraryW injection
├── vendor/
│   ├── imgui/              Dear ImGui with D3D12 + Win32 backends
│   └── minhook/            MinHook for vtable inline patching
├── cmake/
│   └── mingw-w64.cmake     MinGW-w64 cross-compilation toolchain
└── build.ps1               configure + build
```

### Hook strategy

At startup the DLL creates a throwaway D3D12 device and swapchain to read vtable offsets, then uses MinHook to patch three functions in-place:

| Hook | Vtable index | Purpose |
|---|---|---|
| `IDXGISwapChain::Present` | 8 | Render ImGui overlay each frame |
| `IDXGISwapChain::ResizeBuffers` | 13 | Recreate render targets on window resize |
| `ID3D12CommandQueue::ExecuteCommandLists` | 10 | Capture the game's command queue pointer |

ImGui renders on the game's own back buffers using per-frame command allocators and a fence for GPU sync. Input is forwarded via a `SetWindowLongPtrW` WndProc subclass.

---

## Prerequisites

Install MinGW-w64 via [MSYS2](https://www.msys2.org/):

```powershell
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-ninja
```

Install [CMake](https://cmake.org/download/) and ensure it's on `PATH` (or let `build.ps1` find it automatically under `C:\Program Files\CMake`).

**Vendors** — clone into `vendor/` before building:

```powershell
git clone --depth 1 https://github.com/TsudaKageyu/minhook vendor/minhook
git clone --depth 1 https://github.com/ocornut/imgui vendor/imgui
```

---

## Build

```powershell
.\build.ps1
```

Output:
- `build/cheat/a9cheat.dll`
- `build/injector/a9inject.exe`

The script auto-detects MinGW and cmake, prefers Ninja over MinGW Makefiles, wipes the CMake compiler cache on every run, and verifies no MinGW runtime DLLs leaked into the final DLL.

---

## Usage

### 1. Fill in offsets

Open `cheat/offsets.h` and set every `TODO` value. All features are gated behind a zero-check — nothing fires while any offset is still `0x0`.

Finding offsets with the built-in scanner:

```cpp
// Locate a pointer global via AOB pattern
uintptr_t addr = mem::pattern_scan_module("game.exe",
    "48 8B 05 ? ? ? ? 48 8B 88");   // IDA-style, ? = wildcard byte

// Resolve the RIP-relative operand that follows (common for pointer globals)
uintptr_t worldPtr = mem::rip_relative(addr);

// Follow a pointer chain
Vec3 pos = mem::read_chain<Vec3>(worldPtr, {0x20, 0x148, 0x80});
```

The view-projection matrix (`offsets::VIEW_PROJ_MTX`) must be a `float[16]` in row-major order. If your engine stores it column-major, transpose before storing the address.

### 2. Rebuild

```powershell
.\build.ps1
```

### 3. Inject

```
a9inject.exe MyGame.exe a9cheat.dll
```

### 4. In-game controls

| Key | Action |
|---|---|
| `INSERT` | Toggle menu |
| `END` | Unload cleanly |

---

## What each feature tests

**ESP (`features/esp`)**
Reads all player world positions from client memory and draws screen-space boxes. Visible players through walls means the server broadcasts every player's position unconditionally. Fix: server-side interest management scoped to line-of-sight or proximity.

**Speed hack (`features/speedhack`)**
Writes a multiplied value to the local car's speed float every frame. Rubber-banding means server-side velocity validation is working; staying fast means the server trusts the client's reported speed.

---

## Notes

- All Windows SDK headers are included lowercase (`<windows.h>`, `<psapi.h>`) — MinGW-w64 stores them case-sensitively.
- `utils/comptr.h` is a minimal COM smart pointer replacing `<wrl/client.h>`, which is unreliable under MinGW.
- The D3D12 backend requires `d3dcompiler.dll` at runtime (present in every DirectX installation).
