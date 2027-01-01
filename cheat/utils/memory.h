#pragma once
#include <windows.h>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <string>

namespace mem {

    uintptr_t module_base(const char* module_name = nullptr);

    // PE identity of a loaded image, used to tell one game build from another.
    struct ImageInfo {
        uint32_t size_of_image = 0;
        uint32_t timestamp     = 0;  // IMAGE_FILE_HEADER::TimeDateStamp
    };
    bool image_info(uintptr_t base, ImageInfo& out);

    // True when addr falls inside a section of the image marked executable.
    // An RVA taken from a different build usually lands outside .text, which is
    // the cheapest way to catch a version mismatch before patching anything.
    bool is_executable_address(uintptr_t base, uintptr_t addr);

    // ReadProcessMemory on our own process: a failed read replaces the access
    // violation a raw dereference of a speculative pointer would raise. Use for
    // any game-memory hop that has not been proven mapped this frame.
    bool safe_read(uintptr_t addr, void* out, size_t len);

    // IDA-style pattern scan: pattern = "48 8B 05 ? ? ? ? 48"
    uintptr_t pattern_scan(uintptr_t base, size_t size, const char* pattern);
    uintptr_t pattern_scan_module(const char* module, const char* pattern);

    // Typed direct read/write (we are internal — no ReadProcessMemory needed)
    template<typename T>
    T read(uintptr_t addr) {
        return *reinterpret_cast<T*>(addr);
    }

    template<typename T>
    void write(uintptr_t addr, T val) {
        *reinterpret_cast<T*>(addr) = val;
    }

    // Reads a zero-terminated string of at most max_length characters, up to the first byte
    // that is not readable.
    std::string read_string(uintptr_t addr, size_t max_length);

    // Calls a virtual method by its byte offset in the object's vtable.
    template<typename R, typename... Args>
    R vcall(void* object, uintptr_t slot, Args... args) {
        void* const* vtable = *static_cast<void* const* const*>(object);
        return reinterpret_cast<R(*)(void*, Args...)>(vtable[slot / sizeof(void*)])(object, args...);
    }

    // Safe on any pointer: tells whether it points at an object of the class with this vtable.
    inline bool has_vtable(const void* object, uintptr_t vtable) {
        uintptr_t actual = 0;
        return object && safe_read(reinterpret_cast<uintptr_t>(object), &actual, sizeof(actual)) &&
               actual == vtable;
    }

    // Safe on any pointer: tells whether the object has code of the image at base behind each of
    // these vtable slots. Calling a method of a wrong object would jump to a wild address.
    bool has_methods(const void* object, uintptr_t base, std::initializer_list<uintptr_t> slots);

    template<size_t N>
    bool has_any_vtable(const void* object, uintptr_t base, const uintptr_t (&vtable_rvas)[N]) {
        for (const uintptr_t rva : vtable_rvas)
            if (has_vtable(object, base + rva)) return true;
        return false;
    }

    // Calls a getter that writes its result through its first argument.
    template<typename T>
    T vcall_out(void* object, uintptr_t slot) {
        T out{};
        vcall<void*>(object, slot, &out);
        return out;
    }

    // The memory of one of the game's vectors.
    struct Range {
        uintptr_t begin = 0;
        uintptr_t end   = 0;
    };

    // False when it is not a vector of at most max_count elements of this size. An empty vector
    // is valid and may have null pointers.
    bool read_range(uintptr_t vector, uintptr_t stride, uintptr_t max_count, Range& range);

    // Dereference a pointer chain: base → [+off0] → [+off1] → ... read<T>(+offN)
    template<typename T>
    T read_chain(uintptr_t base, std::initializer_list<uintptr_t> offsets) {
        uintptr_t cur = base;
        auto it = offsets.begin();
        for (; it != offsets.end(); ++it) {
            if (std::next(it) == offsets.end())
                return read<T>(cur + *it);
            cur = read<uintptr_t>(cur + *it);
            if (!cur) return T{};
        }
        return T{};
    }

    // Resolve a RIP-relative instruction operand (common pattern after AOB scan)
    // Reads the 4-byte offset at addr+instrOffset, then returns addr + instrLen + offset
    uintptr_t rip_relative(uintptr_t addr, int instr_offset = 3, int instr_len = 7);

} // namespace mem
