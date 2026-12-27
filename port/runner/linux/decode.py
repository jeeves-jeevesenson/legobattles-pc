"""Cache decoded instructions while checking each live memory fetch."""

from pathlib import Path

from anchors import Source


def apply(tree: Path) -> None:
    source = Source(
        tree / "runner/src/tier3.cpp",
        "d1060c145907b6c2599b5c55d3b858b782c31226933ecfee8f1548f9722ea00e",
    )
    source.replace(
        r"""        Instr in = thumb
            ? armv4t::ThumbDecoder::decode(g_bus.read16(pc & ~1u), pc & ~1u)
            : armv4t::ArmDecoder::decode(g_bus.read32(pc & ~3u), pc & ~3u);
""",
        r"""        // Reuse only a decoded instruction. Fetch and validate the live bytes
        // on every visit, including after any change to code in writable RAM.
        struct DecodeEntry { uint32_t addr, word; bool thumb, valid; Instr decoded; };
        static DecodeEntry cache[8192]{};
        const uint32_t raw = thumb ? g_bus.read16(fetch_addr) : g_bus.read32(fetch_addr);
        auto& e = cache[(fetch_addr >> (thumb ? 1 : 2)) & 8191u];
        if (!e.valid || e.addr != fetch_addr || e.thumb != thumb || e.word != raw) {
            e.decoded = thumb ? armv4t::ThumbDecoder::decode(raw,fetch_addr)
                              : armv4t::ArmDecoder::decode(raw,fetch_addr);
            e.addr = fetch_addr;
            e.word = raw;
            e.thumb = thumb;
            e.valid = true;
        }
        const Instr& in = e.decoded;
""",
    )
    source.write()
