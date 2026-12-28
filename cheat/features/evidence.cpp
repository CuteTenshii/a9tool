#include "features.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/log.h"
#include "../utils/memory.h"

namespace {

using RecordEvidence_t      = int64_t(*)(void* detector, uint8_t type);
using QuarantineSerialise_t = int64_t*(*)(void* writer, int64_t* out, int64_t flag, void* stream,
                                          void* evidences, void* honeypots, void* hash);

RecordEvidence_t      o_record_evidence = nullptr;
QuarantineSerialise_t o_quarantine     = nullptr;

// A type is one byte and recorded once per race, so a larger list is not one.
constexpr size_t kMaxRecords = 256;

// Never called through, so the "evidences" list and the game's own hash over it stay as
// in a race where nothing was detected.
int64_t hk_record_evidence(void*, uint8_t type) {
    hookguard::Scope guard;
    return static_cast<int64_t>(static_cast<int8_t>(type));
}

// The fifth argument is the evidences {name, vector} pair: swapped for an empty vector for
// the call, and the count is logged first as the tripwire for any unknown recorder.
int64_t* hk_quarantine_serialise(void* writer, int64_t* out, int64_t flag, void* stream,
                                 void* evidences, void* honeypots, void* hash) {
    hookguard::Scope guard;

    const uintptr_t slot = reinterpret_cast<uintptr_t>(evidences) + 8;
    uintptr_t       vec  = 0;
    uintptr_t       range[2] = {};
    if (mem::safe_read(slot, &vec, sizeof(vec)) && vec &&
        mem::safe_read(vec, range, sizeof(range)) && range[1] >= range[0] &&
        (range[1] - range[0]) / offsets::EVIDENCE_STRIDE <= kMaxRecords)
        logger::write("[evidence] the finish request carries %u evidence(s), sending none\n",
                      static_cast<unsigned>((range[1] - range[0]) / offsets::EVIDENCE_STRIDE));

    if (!vec) return o_quarantine(writer, out, flag, stream, evidences, honeypots, hash);

    uintptr_t empty[3] = {};
    *reinterpret_cast<uintptr_t*>(slot) = reinterpret_cast<uintptr_t>(empty);
    int64_t* result = o_quarantine(writer, out, flag, stream, evidences, honeypots, hash);
    *reinterpret_cast<uintptr_t*>(slot) = vec;
    return result;
}

} // namespace

void features::evidence::install_hook(uintptr_t base) {
    if (hook::create("evidence_record", base, offsets::EVIDENCE_RECORD_RVA,
                     hk_record_evidence, &o_record_evidence))
        logger::write("[evidence] the detector's records are blocked: a race records none\n");
    if (hook::create("quarantine_serialise", base, offsets::EVIDENCE_SERIALISE_RVA,
                     hk_quarantine_serialise, &o_quarantine))
        logger::write("[evidence] every race-end request's evidences are sent empty\n");
}
