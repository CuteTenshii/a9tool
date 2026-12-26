#define WIN32_LEAN_AND_MEAN
#include "camera.h"
#include "../game/race.h"
#include "../utils/log.h"
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

namespace features::camera {

State     state            = State::Idle;
uintptr_t address          = 0;
bool      transposed       = false;
uint64_t  scanned_mb       = 0;
uint32_t  candidates_found = 0;

} // namespace features::camera

namespace {

constexpr size_t   kChunk        = 64 * 1024;
constexpr size_t   kMatrixBytes  = 16 * sizeof(float);
constexpr uintptr_t kMinAddress  = 0x10000;
constexpr uintptr_t kMaxAddress  = 0x7FFFFFFEFFFFULL;
constexpr int      kConfirmHits  = 4;      // frames a candidate must survive
constexpr int      kLostLimit    = 120;    // frames of failure before dropping it
constexpr DWORD    kYieldEveryMb = 8;      // pause briefly so the game keeps the CPU

HANDLE        g_thread   = nullptr;
volatile LONG g_stop     = 0;

// Written by the scan thread, consumed by the render thread.
volatile LONG g_pending_ready = 0;
uintptr_t     g_pending_addr  = 0;
bool          g_pending_transposed = false;

int g_confirm_hits = 0;
int g_lost_frames  = 0;
char g_status[128] = "idle";

// The scan thread and the render thread both write this and the menu reads it
// without a lock, so never touch the final byte: a torn read then still finds a
// terminator inside the buffer.
void set_status(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(g_status, sizeof(g_status) - 1, fmt, ap);
    va_end(ap);
}

// Rejects NaN, infinity, denormals and absurd magnitudes without a libm call.
bool sane_float(float f) {
    uint32_t b; memcpy(&b, &f, 4);
    uint32_t e = (b >> 23) & 0xFF;
    if (e == 0xFF) return false;                 // inf / nan
    if (e == 0)    return (b & 0x7FFFFFFF) == 0; // denormal unless exactly zero
    return e < 127 + 24;                         // |f| < ~1.6e7
}

bool sane_matrix(const float* m) {
    int nonzero = 0;
    for (int i = 0; i < 16; i++) {
        if (!sane_float(m[i])) return false;
        if (m[i] != 0.0f) ++nonzero;
        // Zeroed pages are most of what a scan walks through; bail as soon as
        // the eight non-zero entries a real matrix needs are out of reach.
        else if (i - nonzero >= 8) return false;
    }
    return nonzero >= 8;
}

struct Projected { float x, y, w; };

// Row-major projection: clip = worldPos * M. `t` reads the matrix transposed,
// which covers a game that stores its matrices column-major.
Projected project(const float* m, const Vec3& p, bool t) {
    auto at = [&](int row, int col) { return t ? m[col * 4 + row] : m[row * 4 + col]; };
    Projected out;
    out.x = at(0,0)*p.x + at(1,0)*p.y + at(2,0)*p.z + at(3,0);
    out.y = at(0,1)*p.x + at(1,1)*p.y + at(2,1)*p.z + at(3,1);
    out.w = at(0,3)*p.x + at(1,3)*p.y + at(2,3)*p.z + at(3,3);
    return out;
}

struct Sample { Vec3 pos; bool local; };

// Snapshot the racers once so every candidate in a chunk is judged against the
// same positions — they are being rewritten by the race thread as we scan.
int collect(Sample* out, int max_out) {
    int n = 0;
    for (int i = 0; i < game::MAX_RACERS && n < max_out; i++) {
        const game::RacerSnapshot& r = game::g_racers[i];
        if (!r.valid) continue;
        // A racer sitting exactly at the origin is almost always an uninitialised
        // slot, and it makes degenerate matrices look like matches.
        if (r.pos.x == 0.0f && r.pos.y == 0.0f && r.pos.z == 0.0f) continue;
        out[n].pos   = r.pos;
        out[n].local = r.isLocal;
        ++n;
    }
    return n;
}

// A plausible VP matrix puts the local player on screen, keeps most of the field
// in front of the camera, and spreads the cars out instead of collapsing them.
bool plausible(const float* m, bool t, const Sample* s, int count) {
    if (count < 3) return false;

    int   in_front = 0, on_screen = 0, local_ok = 0;
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;

    for (int i = 0; i < count; i++) {
        Projected p = project(m, s[i].pos, t);
        if (!sane_float(p.x) || !sane_float(p.y) || !sane_float(p.w)) return false;
        if (p.w < 0.5f || p.w > 5000.0f) continue;
        ++in_front;

        float ndcX = p.x / p.w, ndcY = p.y / p.w;
        if (ndcX < -1.5f || ndcX > 1.5f || ndcY < -1.5f || ndcY > 1.5f) continue;
        ++on_screen;
        if (s[i].local && ndcX >= -1.0f && ndcX <= 1.0f && ndcY >= -1.0f && ndcY <= 1.0f)
            ++local_ok;

        if (ndcX < minX) minX = ndcX;
        if (ndcX > maxX) maxX = ndcX;
        if (ndcY < minY) minY = ndcY;
        if (ndcY > maxY) maxY = ndcY;
    }

    if (!local_ok || in_front < 3 || on_screen < 3) return false;
    // Degenerate matrices map every position to the same point.
    return (maxX - minX) > 0.01f || (maxY - minY) > 0.01f;
}

bool readable(const MEMORY_BASIC_INFORMATION& mbi) {
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    DWORD p = mbi.Protect & 0xFF;
    return p == PAGE_READONLY || p == PAGE_READWRITE || p == PAGE_WRITECOPY ||
           p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE ||
           p == PAGE_EXECUTE_WRITECOPY;
}

DWORD WINAPI scan_thread(LPVOID) {
    logger::write("[camera] scan started\n");

    std::vector<uint8_t> buf(kChunk);
    HANDLE self = GetCurrentProcess();
    uint64_t scanned = 0;
    uint64_t since_yield = 0;

    for (uintptr_t addr = kMinAddress;
         addr < kMaxAddress && !InterlockedCompareExchange(&g_stop, 0, 0); ) {

        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<void*>(addr), &mbi, sizeof(mbi))) break;

        uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= addr) break;              // paranoia: never loop forever
        if (!readable(mbi)) { addr = next; continue; }

        for (uintptr_t p = addr; p < next && !InterlockedCompareExchange(&g_stop, 0, 0); ) {
            size_t want = static_cast<size_t>(next - p);
            if (want > kChunk) want = kChunk;
            if (want < kMatrixBytes) break;

            SIZE_T got = 0;
            // ReadProcessMemory on ourselves: a page freed by another thread mid
            // scan returns FALSE instead of taking down the game with an AV.
            if (!ReadProcessMemory(self, reinterpret_cast<void*>(p), buf.data(), want, &got) ||
                got < kMatrixBytes) {
                p += want ? want : kChunk;
                continue;
            }

            Sample samples[game::MAX_RACERS];
            int    count = collect(samples, game::MAX_RACERS);
            if (count >= 3) {
                size_t limit = got - kMatrixBytes;
                for (size_t off = 0; off <= limit; off += 4) {
                    const float* m = reinterpret_cast<const float*>(buf.data() + off);
                    if (!sane_matrix(m)) continue;

                    bool t = false;
                    if (!plausible(m, false, samples, count)) {
                        if (!plausible(m, true, samples, count)) continue;
                        t = true;
                    }

                    // Hand it to the render thread to verify against fresh
                    // positions; keep scanning until it confirms one.
                    ++features::camera::candidates_found;
                    if (!InterlockedCompareExchange(&g_pending_ready, 0, 0)) {
                        g_pending_addr       = p + off;
                        g_pending_transposed = t;
                        InterlockedExchange(&g_pending_ready, 1);
                        logger::write("[camera] candidate at %p (transposed=%d)\n",
                                      reinterpret_cast<void*>(p + off), (int)t);
                    }
                }
            }

            // Overlap so a matrix straddling a chunk boundary is not missed.
            p += got - kMatrixBytes + 4;
            scanned += got;
            since_yield += got;
            features::camera::scanned_mb = scanned / (1024 * 1024);

            if (since_yield >= kYieldEveryMb * 1024 * 1024) {
                since_yield = 0;
                Sleep(1);   // leave the game some CPU
            }
        }
        addr = next;
    }

    if (features::camera::state == features::camera::State::Scanning) {
        features::camera::state = features::camera::State::NotFound;
        set_status("no matrix found after %llu MB", (unsigned long long)features::camera::scanned_mb);
    }
    logger::write("[camera] scan finished: %llu MB, %u candidates\n",
                  (unsigned long long)features::camera::scanned_mb,
                  features::camera::candidates_found);
    return 0;
}

bool read_matrix(uintptr_t addr, float out[16]) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(addr),
                             out, kMatrixBytes, &got) && got == kMatrixBytes;
}

} // namespace

void features::camera::start_scan() {
    stop_scan();

    address          = 0;
    candidates_found = 0;
    scanned_mb       = 0;
    g_confirm_hits   = 0;
    g_lost_frames    = 0;
    InterlockedExchange(&g_pending_ready, 0);
    InterlockedExchange(&g_stop, 0);

    state = State::Scanning;
    set_status("scanning...");
    g_thread = CreateThread(nullptr, 0, scan_thread, nullptr, 0, nullptr);
    if (!g_thread) {
        state = State::Idle;
        set_status("CreateThread failed (%lu)", GetLastError());
    }
}

void features::camera::stop_scan() {
    // Single-owner pop, same reason as scanner::cancel: shutdown can race a
    // render-thread start_scan().
    HANDLE t = InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(&g_thread), nullptr);
    if (!t) return;
    InterlockedExchange(&g_stop, 1);
    if (WaitForSingleObject(t, 5000) == WAIT_TIMEOUT)
        logger::write("[camera] WARNING: scan thread did not stop in time\n");
    CloseHandle(t);
    if (state == State::Scanning) { state = State::Idle; set_status("scan stopped"); }
}

void features::camera::tick(int, int) {
    Sample samples[game::MAX_RACERS];
    int    count = collect(samples, game::MAX_RACERS);

    // Promote a candidate only after it keeps working while the cars move.
    if (state == State::Scanning && InterlockedCompareExchange(&g_pending_ready, 0, 0)) {
        state          = State::Verifying;
        address        = g_pending_addr;
        transposed     = g_pending_transposed;
        g_confirm_hits = 0;
        set_status("verifying candidate...");
    }

    if (state == State::Verifying) {
        float m[16];
        if (count >= 3 && read_matrix(address, m) && plausible(m, transposed, samples, count)) {
            if (++g_confirm_hits >= kConfirmHits) {
                state = State::Found;
                g_lost_frames = 0;
                set_status("matrix at %p%s", reinterpret_cast<void*>(address),
                           transposed ? " (transposed)" : "");
                logger::write("[camera] confirmed matrix at %p\n", reinterpret_cast<void*>(address));
                InterlockedExchange(&g_stop, 1);   // let the worker wind down
            }
        } else if (count >= 3) {
            // False positive: drop it and let the scan keep running.
            logger::write("[camera] candidate at %p rejected\n", reinterpret_cast<void*>(address));
            address = 0;
            state   = g_thread ? State::Scanning : State::Idle;
            set_status("candidate rejected, still scanning");
            InterlockedExchange(&g_pending_ready, 0);
        }
        return;
    }

    if (state == State::Found) {
        float m[16];
        if (count >= 3 && (!read_matrix(address, m) || !plausible(m, transposed, samples, count))) {
            // Between races the matrix can legitimately look wrong for a while,
            // so only give up after it has been bad for a sustained stretch.
            if (++g_lost_frames > kLostLimit) {
                logger::write("[camera] matrix at %p went stale, forgetting it\n",
                              reinterpret_cast<void*>(address));
                address = 0;
                state   = State::Idle;
                set_status("matrix went stale - rescan needed");
            }
        } else {
            g_lost_frames = 0;
        }
    }
}

bool features::camera::get(float out[16]) {
    if (state != State::Found || !address) return false;

    float raw[16];
    if (!read_matrix(address, raw)) return false;

    if (!transposed) {
        memcpy(out, raw, sizeof(raw));
    } else {
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++)
                out[r * 4 + c] = raw[c * 4 + r];
    }
    return true;
}

const char* features::camera::status_text() {
    return g_status;
}
