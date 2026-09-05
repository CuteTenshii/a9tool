"""Re-derive function RVAs after a game update.

The old build is still loaded in Binary Ninja, so its bytes are readable through
the MCP server. Take the first bytes of each known function from the old image
and find them in the new exe on disk: a function's prologue is usually stable
across a patch even when everything around it moves.

For each target it reports the new RVA and the shortest prefix that was unique,
which doubles as the AOB signature to paste into offsets.h.
"""
import json, os, struct, subprocess, sys

SP = os.path.dirname(os.path.abspath(__file__))
NEW_EXE = r"C:\Program Files (x86)\Steam\steamapps\common\Asphalt 9 Legends\Asphalt9_Steam_x64_rtl.exe"
OLD_BASE = 0x140000000

TARGETS = [
    ("Race::Update",        0x48caef0),
    ("Race::Setup",         0x48c7c80),
    ("SetConnectionState",  0x1e46310),
    ("SetEncFloat",         0x2a2ec0),
    ("GetEncFloat",         0x2b5a40),
    ("GetEncInt",           0x238e80),
    ("SetEncInt",           0x23a6a0),
    ("NitroMaxTotal",       0x4666cb0),
    ("NitroActivate",       0x490ab10),
    ("RacerStateSerialise", 0x5e2f9a0),
]


def bn_read(va, length):
    out = subprocess.run(
        ["bash", os.path.join(SP, "bn.sh"), "tools/call",
         json.dumps({"name": "bn_memory_read",
                     "arguments": {"address": hex(va), "length": length}})],
        capture_output=True, text=True).stdout
    try:
        payload = json.loads(json.loads(out)["result"]["content"][0]["text"])
        return bytes.fromhex(payload["hex"])
    except Exception:
        return b""


def load_sections(path):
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
        chars = struct.unpack_from("<I", data, off + 36)[0]
        secs.append((name, rva, vsize, rawptr, rawsize, chars))
    return data, secs


def find_unique(hay, needle_full):
    """Longest prefix (down to 12 bytes) matching exactly once."""
    for n in (96, 80, 64, 56, 48, 40, 32, 28, 24, 20, 16, 12):
        if n > len(needle_full):
            continue
        pat = needle_full[:n]
        hits, start = [], 0
        while True:
            i = hay.find(pat, start)
            if i < 0:
                break
            hits.append(i)
            start = i + 1
            if len(hits) > 4:
                break
        if len(hits) == 1:
            return hits[0], n
    return None, 0


def main():
    data, secs = load_sections(NEW_EXE)
    text = [s for s in secs if s[0] == ".text"]
    if not text:
        print("no .text section")
        return
    _, trva, tvsize, trawptr, trawsize, _ = text[0]
    blob = data[trawptr:trawptr + trawsize]
    print("new .text: rva 0x%x  raw 0x%x  size 0x%x\n" % (trva, trawptr, trawsize))

    for name, old_rva in TARGETS:
        old = bn_read(OLD_BASE + old_rva, 96)
        if not old:
            print("%-22s OLD READ FAILED" % name)
            continue
        pos, used = find_unique(blob, old)
        if pos is None:
            print("%-22s no unique match (prologue changed)" % name)
            continue
        new_rva = trva + pos
        sig = " ".join("%02X" % c for c in old[:used])
        print("%-22s old 0x%-9x -> new 0x%-9x  (unique at %d bytes)" % (name, old_rva, new_rva, used))
        print("    %s\n" % sig)


if __name__ == "__main__":
    main()
