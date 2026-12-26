#define WIN32_LEAN_AND_MEAN
#include "scanner.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <windows.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

extern HINSTANCE g_hInst;   // defined in dllmain.cpp

namespace features::scanner {

ValueType type         = ValueType::Int32;
bool      scanning     = false;
uint64_t  scanned_mb   = 0;
size_t    result_count = 0;
bool      truncated    = false;
char      status[128]  = "no scan yet";
float     tolerance    = 1.0f;

} // namespace features::scanner

namespace {

// A first scan for a small integer matches a lot of memory. The cap keeps the
// result set bounded; narrowing happens on the next scan anyway.
constexpr size_t    kMaxResults = 2 * 1000 * 1000;
constexpr size_t    kChunk      = 256 * 1024;
constexpr uintptr_t kMinAddress = 0x10000;
constexpr uintptr_t kMaxAddress = 0x7FFFFFFEFFFFULL;

CRITICAL_SECTION g_lock;
bool             g_lock_ready = false;

std::vector<uintptr_t> g_addrs;   // current result set
std::vector<int32_t>   g_last;    // value each address held at the last scan

struct Frozen { uintptr_t addr; int32_t raw; };
std::vector<Frozen> g_frozen;

HANDLE        g_thread = nullptr;
volatile LONG g_stop   = 0;

struct Request {
    bool             first;
    features::scanner::Compare cmp;
    int32_t          raw;
};
Request g_request{};

struct Guard {
    Guard()  { if (g_lock_ready) EnterCriticalSection(&g_lock); }
    ~Guard() { if (g_lock_ready) LeaveCriticalSection(&g_lock); }
};

void set_status(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(features::scanner::status, sizeof(features::scanner::status) - 1, fmt, ap);
    va_end(ap);
}

bool safe_read(uintptr_t addr, void* out, size_t len) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(addr),
                             out, len, &got) && got == len;
}

bool safe_write(uintptr_t addr, const void* in, size_t len) {
    SIZE_T put = 0;
    return WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(addr),
                              in, len, &put) && put == len;
}

// Our own image, so the scanner does not find the number the user just typed
// into its own input box sitting in our .bss and report it as a result.
uintptr_t g_self_lo = 0, g_self_hi = 0;

void init_self_range() {
    if (g_self_hi) return;
    uintptr_t base = reinterpret_cast<uintptr_t>(g_hInst);
    if (!base) return;
    mem::ImageInfo info{};
    if (!mem::image_info(base, info)) return;
    g_self_lo = base;
    g_self_hi = base + info.size_of_image;
    logger::write("[scan] excluding our own image %p-%p from scans\n",
                  reinterpret_cast<void*>(g_self_lo), reinterpret_cast<void*>(g_self_hi));
}

bool is_self(uintptr_t addr) {
    return g_self_hi && addr >= g_self_lo && addr < g_self_hi;
}

bool readable(const MEMORY_BASIC_INFORMATION& mbi) {
    if (is_self(reinterpret_cast<uintptr_t>(mbi.BaseAddress))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    DWORD p = mbi.Protect & 0xFF;
    // Writable pages only: a value the game updates is not in a read-only page,
    // and skipping the rest cuts the search space a long way.
    return p == PAGE_READWRITE || p == PAGE_WRITECOPY ||
           p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
}

bool matches(features::scanner::Compare cmp, int32_t cur, int32_t prev, int32_t want) {
    using C = features::scanner::Compare;
    if (features::scanner::type == features::scanner::ValueType::Float) {
        float c, p, w;
        memcpy(&c, &cur, 4); memcpy(&p, &prev, 4); memcpy(&w, &want, 4);
        switch (cmp) {
        // Never compare floats for equality here. The number on the HUD is
        // rounded - it reads 235 while the field holds 235.4218 - so an exact
        // test eliminates every candidate on the first narrowing pass, which is
        // precisely what it did.
        case C::Exact: {
            float d = c - w;
            if (d < 0) d = -d;
            return d <= features::scanner::tolerance;
        }
        case C::Changed:   return c != p;
        case C::Unchanged: return c == p;
        case C::Increased: return c > p;
        case C::Decreased: return c < p;
        }
        return false;
    }
    switch (cmp) {
    case C::Exact:     return cur == want;
    case C::Changed:   return cur != prev;
    case C::Unchanged: return cur == prev;
    case C::Increased: return cur > prev;
    case C::Decreased: return cur < prev;
    }
    return false;
}

void do_first_scan(int32_t want) {
    init_self_range();
    std::vector<uint8_t> buf(kChunk);
    std::vector<uintptr_t> hits;
    std::vector<int32_t>   vals;
    uint64_t scanned = 0;
    bool     capped  = false;

    // Thread stacks are full of copies of exactly the value being hunted - it gets
    // passed through a call every frame - and they are useless as results because
    // nothing owns them. Every stack allocation begins with a guard page, and
    // VirtualQuery walks upward, so seeing one marks the rest of that allocation.
    uintptr_t stack_alloc = 0;
    uint64_t  skipped_stack = 0;

    for (uintptr_t addr = kMinAddress;
         addr < kMaxAddress && !InterlockedCompareExchange(&g_stop, 0, 0) && !capped; ) {

        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<void*>(addr), &mbi, sizeof(mbi))) break;
        uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= addr) break;

        if (mbi.Protect & PAGE_GUARD) {
            stack_alloc = reinterpret_cast<uintptr_t>(mbi.AllocationBase);
            addr = next;
            continue;
        }
        if (stack_alloc &&
            reinterpret_cast<uintptr_t>(mbi.AllocationBase) == stack_alloc) {
            skipped_stack += mbi.RegionSize;
            addr = next;
            continue;
        }

        if (!readable(mbi)) { addr = next; continue; }

        for (uintptr_t p = addr; p < next && !InterlockedCompareExchange(&g_stop, 0, 0); ) {
            size_t want_len = static_cast<size_t>(next - p);
            if (want_len > kChunk) want_len = kChunk;
            if (want_len < 4) break;

            if (!safe_read(p, buf.data(), want_len)) { p += want_len; continue; }

            for (size_t off = 0; off + 4 <= want_len; off += 4) {
                int32_t v;
                memcpy(&v, buf.data() + off, 4);
                if (!matches(features::scanner::Compare::Exact, v, v, want)) continue;
                hits.push_back(p + off);
                vals.push_back(v);
                if (hits.size() >= kMaxResults) { capped = true; break; }
            }

            scanned += want_len;
            features::scanner::scanned_mb = scanned / (1024 * 1024);
            p += want_len;
            if (capped) break;
        }
        addr = next;
    }

    logger::write("[scan] first scan skipped %llu MB of thread stacks\n",
                  (unsigned long long)(skipped_stack / (1024 * 1024)));

    Guard g;
    g_addrs.swap(hits);
    g_last.swap(vals);
    features::scanner::result_count = g_addrs.size();
    features::scanner::truncated    = capped;
}

void do_next_scan(features::scanner::Compare cmp, int32_t want) {
    std::vector<uintptr_t> addrs;
    std::vector<int32_t>   last;
    {
        Guard g;
        addrs = g_addrs;
        last  = g_last;
    }

    std::vector<uintptr_t> hits;
    std::vector<int32_t>   vals;
    hits.reserve(addrs.size() / 4 + 8);
    vals.reserve(addrs.size() / 4 + 8);

    // Group by page so a run of nearby addresses costs one read rather than one
    // read each - after a first scan the results are usually heavily clustered.
    size_t i = 0;
    uint8_t page[0x1000];
    while (i < addrs.size() && !InterlockedCompareExchange(&g_stop, 0, 0)) {
        uintptr_t base = addrs[i] & ~static_cast<uintptr_t>(0xFFF);
        bool have_page = safe_read(base, page, sizeof(page));

        while (i < addrs.size() && (addrs[i] & ~static_cast<uintptr_t>(0xFFF)) == base) {
            int32_t cur;
            bool ok;
            size_t off = addrs[i] - base;
            if (have_page && off + 4 <= sizeof(page)) {
                memcpy(&cur, page + off, 4);
                ok = true;
            } else {
                ok = safe_read(addrs[i], &cur, 4);   // straddles a page boundary
            }
            if (ok && matches(cmp, cur, last[i], want)) {
                hits.push_back(addrs[i]);
                vals.push_back(cur);
            }
            ++i;
        }
        features::scanner::scanned_mb = (i * 4) / (1024 * 1024);
    }

    Guard g;
    g_addrs.swap(hits);
    g_last.swap(vals);
    features::scanner::result_count = g_addrs.size();
    features::scanner::truncated    = false;
}

DWORD WINAPI scan_thread(LPVOID) {
    Request req = g_request;
    features::scanner::scanned_mb = 0;

    if (req.first) do_first_scan(req.raw);
    else           do_next_scan(req.cmp, req.raw);

    features::scanner::scanning = false;
    // %zu is not portable through this CRT's vsnprintf, hence the cast.
    unsigned long long count = features::scanner::result_count;
    if (features::scanner::truncated)
        set_status("%llu matches (capped) - narrow it with another scan", count);
    else
        set_status("%llu matches", count);
    logger::write("[scan] %s%s -> %llu results\n",
                  req.first ? "first scan " : "next scan ",
                  features::scanner::truncated ? "(capped)" : "",
                  count);

    // Once the set is small, write the addresses out. Otherwise they live only in
    // the UI, and the log - the thing that actually gets read afterwards - records
    // that four things were found without saying what they were.
    if (count > 0 && count <= 32) {
        Guard g;
        for (size_t i = 0; i < g_addrs.size(); i++) {
            float f; memcpy(&f, &g_last[i], 4);
            logger::write("[scan]   %016llx  int=%d  float=%g\n",
                          (unsigned long long)g_addrs[i], g_last[i], (double)f);
        }
    }
    return 0;
}

void start(bool first, features::scanner::Compare cmp, int32_t raw) {
    features::scanner::cancel();
    if (!g_lock_ready) { InitializeCriticalSection(&g_lock); g_lock_ready = true; }

    g_request = { first, cmp, raw };
    InterlockedExchange(&g_stop, 0);
    features::scanner::scanning = true;
    set_status("scanning...");
    g_thread = CreateThread(nullptr, 0, scan_thread, nullptr, 0, nullptr);
    if (!g_thread) {
        features::scanner::scanning = false;
        set_status("CreateThread failed (%lu)", GetLastError());
    }
}

} // namespace

void features::scanner::first_scan(int32_t raw)                { start(true,  Compare::Exact, raw); }
void features::scanner::next_scan(Compare cmp, int32_t raw)    { start(false, cmp,            raw); }

void features::scanner::reset() {
    cancel();
    Guard g;
    g_addrs.clear();
    g_last.clear();
    result_count = 0;
    truncated    = false;
    scanned_mb   = 0;
    set_status("no scan yet");
}

void features::scanner::cancel() {
    // Pop the handle atomically so exactly one caller owns the join and the
    // close: shutdown can run this while the render thread is still inside
    // start(), and a plain check-then-close could double-close the handle.
    HANDLE t = InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(&g_thread), nullptr);
    if (!t) return;
    InterlockedExchange(&g_stop, 1);
    if (WaitForSingleObject(t, 10000) == WAIT_TIMEOUT)
        logger::write("[scan] WARNING: scan thread did not stop in time\n");
    CloseHandle(t);
    scanning = false;
}

size_t features::scanner::copy_results(Hit* out, size_t max) {
    Guard g;
    size_t n = g_addrs.size() < max ? g_addrs.size() : max;
    for (size_t i = 0; i < n; i++) out[i] = { g_addrs[i], g_last[i] };
    return n;
}

void features::scanner::freeze(uintptr_t addr, int32_t raw) {
    if (!g_lock_ready) { InitializeCriticalSection(&g_lock); g_lock_ready = true; }
    Guard g;
    for (auto& f : g_frozen) if (f.addr == addr) { f.raw = raw; return; }
    g_frozen.push_back({ addr, raw });
    logger::write("[scan] freezing %p at %d\n", reinterpret_cast<void*>(addr), raw);
}

void features::scanner::unfreeze(uintptr_t addr) {
    Guard g;
    for (size_t i = 0; i < g_frozen.size(); i++) {
        if (g_frozen[i].addr != addr) continue;
        g_frozen.erase(g_frozen.begin() + static_cast<ptrdiff_t>(i));
        return;
    }
}

bool features::scanner::is_frozen(uintptr_t addr) {
    Guard g;
    for (auto& f : g_frozen) if (f.addr == addr) return true;
    return false;
}

size_t features::scanner::copy_frozen(Hit* out, size_t max) {
    Guard g;
    size_t n = g_frozen.size() < max ? g_frozen.size() : max;
    for (size_t i = 0; i < n; i++) out[i] = { g_frozen[i].addr, g_frozen[i].raw };
    return n;
}

void features::scanner::set_frozen_value(uintptr_t addr, int32_t raw) {
    Guard g;
    for (auto& f : g_frozen) if (f.addr == addr) { f.raw = raw; return; }
}

bool features::scanner::peek(uintptr_t addr, int32_t& out) {
    return safe_read(addr, &out, 4);
}

bool features::scanner::read_block(uintptr_t addr, void* out, size_t len) {
    return safe_read(addr, out, len);
}

void features::scanner::dump_to_log(uintptr_t addr, size_t len) {
    std::vector<uint8_t> b(len);
    if (!safe_read(addr, b.data(), len)) {
        logger::write("[scan] dump %p: unreadable\n", reinterpret_cast<void*>(addr));
        return;
    }
    logger::write("[scan] dump of %p (%llu bytes)\n",
                  reinterpret_cast<void*>(addr), (unsigned long long)len);
    for (size_t off = 0; off + 4 <= len; off += 4) {
        int32_t i; float f;
        memcpy(&i, b.data() + off, 4);
        memcpy(&f, b.data() + off, 4);
        // Floats outside a sane range are almost always integers or pointer
        // halves, so only print the float reading when it could plausibly be one.
        bool showf = (f > -1.0e7f && f < 1.0e7f) && (f == 0.0f || f > 1e-6f || f < -1e-6f);
        if (showf)
            logger::write("[scan]   +%03x  %08x  %11d  %g\n",
                          (unsigned)off, (unsigned)i, i, (double)f);
        else
            logger::write("[scan]   +%03x  %08x  %11d\n", (unsigned)off, (unsigned)i, i);
    }
}

void features::scanner::tick() {
    if (!g_lock_ready) return;
    Frozen local[64];
    size_t n = 0;
    {
        Guard g;
        n = g_frozen.size() < 64 ? g_frozen.size() : 64;
        for (size_t i = 0; i < n; i++) local[i] = g_frozen[i];
    }
    // Written outside the lock: a failed write means the page went away, which is
    // expected as the game frees objects, and is not worth reporting every frame.
    for (size_t i = 0; i < n; i++)
        safe_write(local[i].addr, &local[i].raw, 4);
}
