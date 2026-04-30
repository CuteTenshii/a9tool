# a9tool

Internal DLL-injection security test harness for a Direct3D 12 multiplayer game running under Steam Proton. Used to validate anti-cheat coverage — specifically:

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
├── build.sh                configure + build
└── inject.sh               run injector through Proton's Wine
```

### Hook strategy

At startup the DLL creates a throwaway D3D12 device and swapchain to read vtable offsets, then uses MinHook to patch three functions in-place:

| Hook | Vtable index | Purpose |
|---|---|---|
| `IDXGISwapChain::Present` | 8 | Render ImGui overlay each frame |
| `IDXGISwapChain::ResizeBuffers` | 13 | Recreate render targets on window resize |
| `ID3D12CommandQueue::ExecuteCommandLists` | 10 | Capture the game's command queue pointer |

ImGui is rendered on the game's own back buffers using per-frame command allocators and a fence for GPU synchronisation. Window input is forwarded via a `SetWindowLongPtrW` WndProc subclass.

---

## Prerequisites

**Linux (build machine)**
```bash
sudo pacman -S mingw-w64-gcc      # Arch
# or
sudo apt install mingw-w64         # Ubuntu/Debian
```

**Vendors** — clone into `vendor/` before building:
```bash
git clone --depth 1 https://github.com/TsudaKageyu/minhook vendor/minhook

# imgui dir already contains our CMakeLists.txt — merge, don't overwrite it
git clone --depth 1 https://github.com/ocornut/imgui /tmp/imgui_src
cp -a /tmp/imgui_src/. vendor/imgui/
rm -rf /tmp/imgui_src
```

---

## Build

```bash
./build.sh
```

Output:
- `build/cheat/a9cheat.dll`
- `build/injector/a9inject.exe`

The script wipes the CMake compiler cache on every run so MinGW is always re-detected cleanly.

---

## Usage

### 1. Fill in offsets

Open `cheat/offsets.h` and set every `TODO` value. All features are gated behind a check — nothing fires while any offset is still `0x0`.

Finding offsets with the built-in scanner:

```cpp
// Locate a pointer global via AOB pattern
uintptr_t addr = mem::pattern_scan_module("game.exe",
    "48 8B 05 ? ? ? ? 48 8B 88");   // IDA-style, ?? = wildcard

// Resolve the RIP-relative operand that follows (common for pointer globals)
uintptr_t worldPtr = mem::rip_relative(addr);

// Follow a pointer chain
Vec3 pos = mem::read_chain<Vec3>(worldPtr, {0x20, 0x148, 0x80});
```

The view-projection matrix (`offsets::VIEW_PROJ_MTX`) is a `float[16]` in row-major order (standard DirectX/HLSL convention). If your engine stores it column-major, transpose it before storing the address.

### 2. Rebuild after filling offsets

```bash
./build.sh
```

### 3. Inject

**On Linux via Steam Proton:**
```bash
# Launch the game through Steam first, then:
./inject.sh MyGame.exe 1234567   # second arg is the Steam App ID
```

The script locates Proton's `wine64` binary and the game's Wine prefix automatically, then runs `a9inject.exe` inside that Wine session so `CreateRemoteThread` can reach the game process.

If the script can't find Proton (e.g. non-standard install path), override manually:
```bash
WINE_BIN=~/.steam/steam/steamapps/common/"Proton 9.0"/files/bin/wine64 \
WINEPREFIX=~/.steam/steam/steamapps/compatdata/1234567/pfx \
./inject.sh MyGame.exe 1234567
```

If that still fails (pressure-vessel container), use `protontricks`:
```bash
sudo pacman -S protontricks
protontricks 1234567 run build/injector/a9inject.exe MyGame.exe \
    "Z:$(pwd | sed 's|/|\\\\|g')\\build\\cheat\\a9cheat.dll"
```

**On Windows directly:**
```
a9inject.exe MyGame.exe a9cheat.dll
```

### 4. In-game controls

| Key | Action |
|---|---|
| `INSERT` | Toggle menu |
| `END` | Unload cheat cleanly |

---

## What each feature tests

**ESP (`features/esp`)**
Reads all player world positions from the client's memory and draws screen-space boxes. If you can see players through walls, your server is broadcasting every player's position to every client unconditionally. The fix is server-side interest management — only send data for players within line-of-sight or proximity.

**Speed hack (`features/speedhack`)**
Writes a multiplied value to the local car's speed float every frame. If the server rubber-bands you back, server-side velocity validation is working. If you stay fast, the server is trusting the client's reported speed.

---

## Notes

- All Windows SDK headers are included lowercase (`<windows.h>`, `<psapi.h>`, etc.) because MinGW-w64 on Linux stores them case-sensitively.
- `utils/comptr.h` is a minimal COM smart pointer that replaces `<wrl/client.h>`, which is unreliable in MinGW cross-compilation setups.
- The D3D12 backend requires `d3dcompiler.dll` at runtime (shipped with every DirectX installation).
