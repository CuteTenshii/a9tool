"""Decode the RacerState serialiser out of the new exe, without Binary Ninja.

The function is a long run of pairs:

    48 8D 05 <disp32>     lea rax, [rip+X]      ; the field's name string
    49 8D 4x <imm8>       lea rax, [r8/r14+off] ; the field itself

so walking the bytes and pairing them recovers the whole struct layout. Getting
readable field names out the other end also proves the function was identified
correctly in the first place.
"""
import struct, sys

NEW_EXE = sys.argv[1] if len(sys.argv) > 1 else \
    r"/run/media/tenshii/Steam/SteamLibrary/steamapps/common/Asphalt 9 Legends/Asphalt9_Steam_x64_rtl.exe"
IMAGE_BASE = 0x140000000
FUNC_RVA = 0x463a1d0
LENGTH = 0xA96


def load(path):
    with open(path, "rb") as f:
        data = f.read()
    e = struct.unpack_from("<I", data, 0x3C)[0]
    nsec = struct.unpack_from("<H", data, e + 6)[0]
    opt = struct.unpack_from("<H", data, e + 0x14)[0]
    first = e + 0x18 + opt
    secs = []
    for i in range(nsec):
        off = first + i * 40
        name = data[off:off + 8].rstrip(b"\0").decode("latin1")
        vsize, rva, rawsize, rawptr = struct.unpack_from("<IIII", data, off + 8)
        secs.append((name, rva, vsize, rawptr, rawsize))
    return data, secs


def rva_to_off(secs, rva):
    for _, srva, vsize, rawptr, rawsize in secs:
        if srva <= rva < srva + max(vsize, rawsize):
            return rawptr + (rva - srva)
    return None


def cstr(data, off, limit=96):
    if off is None or off >= len(data):
        return None
    end = data.find(b"\0", off, off + limit)
    if end < 0:
        return None
    try:
        s = data[off:end].decode("ascii")
    except UnicodeDecodeError:
        return None
    return s if s.isprintable() and len(s) > 2 else None


def main():
    data, secs = load(NEW_EXE)
    start = rva_to_off(secs, FUNC_RVA)
    if start is None:
        print("function rva not inside any section")
        return
    body = data[start:start + LENGTH]

    pending_name = None
    pairs = []
    i = 0
    while i < len(body) - 8:
        # lea rax, [rip+disp32]
        if body[i] == 0x48 and body[i + 1] == 0x8D and body[i + 2] == 0x05:
            disp = struct.unpack_from("<i", body, i + 3)[0]
            target = FUNC_RVA + i + 7 + disp
            s = cstr(data, rva_to_off(secs, target))
            if s:
                pending_name = s
            i += 7
            continue
        # lea rax, [reg+imm8] -- REX.B (r8-r15) or plain forms; the 2026-11-20
        # build encodes the field side as `48 8D 46 <imm8>` (lea rax,[rsi+off]).
        if body[i] in (0x48, 0x49) and body[i + 1] == 0x8D and (body[i + 2] & 0xC0) == 0x40:
            off = body[i + 3]
            if pending_name:
                pairs.append((pending_name, off))
                pending_name = None
            i += 4
            continue
        i += 1

    if not pairs:
        print("no name/offset pairs decoded - the match at 0x%x is probably wrong" % FUNC_RVA)
        return

    print("decoded %d field/offset pairs from 0x%x:\n" % (len(pairs), FUNC_RVA))
    for name, off in pairs:
        print("  +0x%02x  %s" % (off, name))

    want = {
        "normalizedNitroPoints": 0x04,
        "isInvulnerable":        0x14,
        "position":              0x28,
        "rotation":              0x34,
        "inputThrottle":         0x44,
        "inputSteering":         0x48,
        "optLinearVelocity":     0x64,
        "optAngularVelocity":    0x74,
    }
    print("\ncompared with the offsets currently in offsets.h:")
    got = dict(pairs)
    for name, old in sorted(want.items(), key=lambda kv: kv[1]):
        new = got.get(name)
        if new is None:
            print("  %-22s +0x%02x -> NOT FOUND in this build" % (name, old))
        elif new == old:
            print("  %-22s +0x%02x -> unchanged" % (name, old))
        else:
            print("  %-22s +0x%02x -> CHANGED to +0x%02x" % (name, old, new))


if __name__ == "__main__":
    main()
