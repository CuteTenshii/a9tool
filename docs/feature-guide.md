# Adding a Cheat Feature

This guide walks through adding a new feature from offset discovery to in-game menu toggle.

---

## 1. Understand the feature pattern

Every feature follows the same shape:

| File | Role |
|------|------|
| `cheat/offsets.h` | All game addresses and field offsets |
| `cheat/features/<name>.h` | Feature namespace declaration (`enabled`, data, function prototypes) |
| `cheat/features/<name>.cpp` | Implementation (pointer chase + memory write) |
| `cheat/features/menu/<tab>.cpp` | ImGui checkbox / slider that gates the feature |
| `cheat/features/lifecycle.cpp` | Call site — installs every feature, runs it each race step and stops it on unload |
| `cheat/CMakeLists.txt` | Add `features/<name>.cpp` to the shared library |

---

## 2. Find the offset with Binary Ninja MCP

Binary Ninja MCP is available as a set of tools inside Claude Code. Use it while the `.bndb` is open.

### Start from what you can observe

Find something the game displays or validates — a string, a JSON field name, a function that reads the value.

```
# Search for the field name in strings
mcp__binary_ninja_mcp__list_strings_filter  filter="tokens"

# Find cross-references to get all callers
mcp__binary_ninja_mcp__get_xrefs_to  address="0x..."

# Decompile a function to read the HLIL
mcp__binary_ninja_mcp__decompile_function  name="sub_1402c1120"
```

### Common patterns

**Direct static global**
The game stores `globalPtr = &myStruct` somewhere in `.data`. In the HLIL it looks like:
```c
data_146e8e4a0 = result   // after construction
```
The RVA is `address - image_base` (image base = `0x140000000` for this game).

**Pointer chain**
A multi-level dereference:
```
*(base + RVA_global)      → outer object
*(outer + field_offset)   → inner object
*(inner + field_offset)   → target int/float
```
Write it down in `offsets.h` as separate constants; `mem::read_chain` or manual pointer chasing in the feature `.cpp` then walks it at runtime.

**JSON deserializer / struct mapper**
Functions like `sub_1440a4f20` map JSON key names to struct offsets:
```c
// "tokens" → arg4+0x18
```
That `+0x18` is the field offset inside the profile struct.

### Verify sections

`mcp__binary_ninja_mcp__list_sections` shows address ranges. A global in `.data` (read-write) is what you want for a pointer to a live runtime object. `.rdata` is read-only (vtables, constants).

---

## 3. Add to `offsets.h`

Group related offsets under a comment block:

```cpp
// ---- My Feature ----
// chain: *(base + GLOBAL_RVA) → OuterObj
//        *(OuterObj + OBJ_OFF) → InnerObj
//        *(InnerObj + FIELD_OFF) = int32_t value
constexpr uintptr_t MYFEATURE_GLOBAL_RVA = 0x...;
constexpr uintptr_t MYFEATURE_OBJ_OFF    = 0x...;
constexpr uintptr_t MYFEATURE_FIELD_OFF  = 0x...;
```

---

## 4. Declare in `features/myfeature.h`

Each feature has its own header:

```cpp
#pragma once
#include <cstdint>

namespace features::myfeature {

extern bool    enabled;
extern int32_t target_value;   // only if configurable

void init(uintptr_t base);
void tick();

} // namespace features::myfeature
```

State of the game that several features need (open screens, menus, wallets) belongs in
`cheat/game/`, not in the feature that needed it first.

---

## 5. Define state in your feature .cpp

Each feature owns its own state definitions, at the top of `features/myfeature.cpp`:

```cpp
bool    features::myfeature::enabled      = false;
int32_t features::myfeature::target_value = 100;
```

---

## 6. Implement `features/myfeature.cpp`

```cpp
#include "myfeature.h"
#include "../offsets.h"
#include "../utils/memory.h"

static uintptr_t s_base = 0;

void features::myfeature::init(uintptr_t base) { s_base = base; }

void features::myfeature::tick() {
    if (!enabled) return;
    uintptr_t outer = mem::read<uintptr_t>(s_base + offsets::MYFEATURE_GLOBAL_RVA);
    if (!outer) return;

    uintptr_t inner = mem::read<uintptr_t>(outer + offsets::MYFEATURE_OBJ_OFF);
    if (!inner) return;

    mem::write<int32_t>(inner + offsets::MYFEATURE_FIELD_OFF,
                        features::myfeature::target_value);
}
```

Use `mem::read<T>` / `mem::write<T>` (direct cast — no `ReadProcessMemory` needed since we are the injected DLL).

### Logging

Include `utils/log.h` and call `logger::write("[myfeature] ptr=%p\n", p)`. It is
printf-formatted (so `%p` and `%f` work), bounds-checked, and safe to call from any
thread — output lands in `%TEMP%\a9cheat_debug.txt`. Guard chatty lines behind a
`static bool` so a per-frame path logs once instead of 60 times a second.

### Encrypted values

Some game fields use XOR-encrypted storage to detect tampering. Two helper functions in the game:
- `sub_1402a2ec0` — setter: writes `new_value XOR address_key` into 3 redundant slots
- `sub_1402b5a40` — getter: decrypts and returns via XMM0; fires tamper handler if slots diverge

If a direct write causes a crash or rollback, call the setter instead:

```cpp
using SetEncFloat_t = int32_t(*)(int32_t* dst, int32_t* src_bits);
auto set_float = reinterpret_cast<SetEncFloat_t>(base + 0x2a2ec0);
int32_t bits; float val = 1.0f; memcpy(&bits, &val, 4);
set_float(reinterpret_cast<int32_t*>(target_addr), &bits);
```

---

## 7. Call from `features/lifecycle.cpp`

Add the feature to `install()`:

```cpp
myfeature::init(base);
```

Then call it where it has to run:

- `on_race_step`: after every step of a race.
- `on_local_car`: the same, but only when the player's car was found.
- `between_messages`: in the menus too, where a screen may be opened.

```cpp
myfeature::tick();
```

A feature that replaces a vtable entry or patches code also needs a call in `restore_patches()`.

---

## 8. Add the menu control in its tab

Each tab has its own file in `features/menu/`.

Simple toggle:
```cpp
ImGui::Checkbox("My feature", &features::myfeature::enabled);
```

Toggle with configurable integer:
```cpp
ImGui::Checkbox("My feature", &features::myfeature::enabled);
if (features::myfeature::enabled) {
    ImGui::Indent();
    ImGui::InputInt("Value", &features::myfeature::target_value);
    if (features::myfeature::target_value < 0)
        features::myfeature::target_value = 0;
    ImGui::Unindent();
}
```

---

## 9. Persist the setting in `config.cpp`

One table drives both load and save, so a single line makes the setting survive a
restart:

```cpp
const Entry kEntries[] = {
    ...
    { "myfeature_enabled", Kind::Bool, &features::myfeature::enabled      },
    { "myfeature_value",   Kind::Int,  &features::myfeature::target_value },
};
```

Clamp anything range-sensitive at the bottom of `load()` — the ini is hand-editable.

---

## 10. Add to `cheat/CMakeLists.txt`

```cmake
add_library(cheat SHARED
    ...
    features/myfeature.cpp
    ...
)
```

---

## 11. Build and test

```powershell
.\scripts\build.ps1
```

Inject the DLL, open the menu (INSERT), enable the feature, and check the Debug tab to verify pointer values resolve correctly.

---

## Reactive UI limitation

The game drives its UI through a reactive observable/subscription system. Writing directly to a struct field changes the value that game logic reads, but the *displayed* number in the UI is cached by the reactive layer and only refreshes when a server sync fires an update notification. This is expected — the anti-cheat test is about what the server validates, not what the HUD shows.

If you need the UI to reflect the value immediately, you must also trigger the observable's dispatch path, which requires finding the notifier function for that specific field via Binary Ninja.

---

## Debug tab

The Debug tab in the cheat menu (`features/menu/debug_tab.cpp`) prints live pointer values. Add a block like:

```cpp
uintptr_t base = mem::module_base();
uintptr_t outer = mem::read<uintptr_t>(base + offsets::MYFEATURE_GLOBAL_RVA);
uintptr_t inner = outer ? mem::read<uintptr_t>(outer + offsets::MYFEATURE_OBJ_OFF) : 0;
ImGui::Text("myfeature outer: %p", (void*)outer);
ImGui::Text("myfeature inner: %p", (void*)inner);
if (inner)
    ImGui::Text("myfeature val:   %d",
        mem::read<int32_t>(inner + offsets::MYFEATURE_FIELD_OFF));
```

This lets you confirm the chain resolves before assuming the write is broken.
