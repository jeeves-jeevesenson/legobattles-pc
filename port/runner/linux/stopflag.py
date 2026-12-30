"""Ask one flag instead of five values before every translated instruction.

The translated game asks "must I stop here?" before each instruction and read
five values for the answer. They change at few places only, so those places now
keep one flag. While it is clear, nothing asks for a stop. While it is set, the
release's own check decides exactly as before. A flag that is set too often only
costs time; a flag that is clear too long would let the game run past a stop, so
every writer of the five values has to update it (tests/test_stop_flag.py).

The question itself is compiled into the translated game code. Game code from an
older header keeps working with this runner, it reads the five values as before.
"""

from pathlib import Path

if __package__:
    from .anchors import Source
else:
    from anchors import Source

_HEADER = "89d1bd2de2063e6aab0aecaf530a36bf6000cbbebcfb7544954798533226a87a"

_OLD_QUESTION = """static inline bool lb_should_yield(void) {
    if (g_cpu_fast_poll && !g_yield_poll_hint) {
        const bool bp = g_runtime_break_pc &&
            (g_cpu.R[15] & ~1u) == (g_runtime_break_pc & ~1u);
        const bool cc = g_cycle_cap != 0 &&
            g_runtime_cycles >= g_cycle_cap;
        if (!bp && !cc) return false;
    }
"""

_NEW_QUESTION = """/* 0: none of the five values above asks for a look (linux/stopflag.py) */
extern unsigned char g_lb_stop;
#ifdef LB_STOP_CHECK
void lb_stop_missed(void);
#endif
static inline bool lb_should_yield(void) {
    if (__builtin_expect(!g_lb_stop, 1)) {
#ifdef LB_STOP_CHECK   /* a test build compares every answer */
        if (!g_cpu_fast_poll || g_yield_poll_hint ||
            (g_runtime_break_pc && (g_cpu.R[15] & ~1u) == (g_runtime_break_pc & ~1u)) ||
            (g_cycle_cap != 0 && g_runtime_cycles >= g_cycle_cap))
            lb_stop_missed();
#endif
        return false;
    }
"""


def apply(tree: Path) -> None:
    """Patch the staged copies. Run after decode, runtime and the release fixes."""
    src = tree / "runner/src"
    header = Source(tree / "recompiler/armv4t/runtime_arm.h", _HEADER)
    state = Source(src / "state.h")
    core = Source(src / "runtime_arm.cpp")
    tier3 = Source(src / "tier3.cpp")
    io = Source(src / "io.cpp")
    debug = Source(src / "debug_server.cpp")

    header.replace(_OLD_QUESTION, _NEW_QUESTION)
    # No file uses this default today. It would move the clock without the flag.
    header.replace(
        "#define LB_FLUSH_PENDING() do { if (g_lb_pending) { g_runtime_cycles += g_lb_pending; "
        "g_lb_pending = 0; } } while (0)",
        "void lb_commit_pending(void);\n"
        "#define LB_FLUSH_PENDING() do { if (g_lb_pending) lb_commit_pending(); } while (0)")

    cap = 'extern "C" void nds_set_cycle_cap(unsigned long long cap);\n'
    state.replace(cap, cap + """// Call after changing the clock, its limit or the break address in mid-slice.
extern "C" void lb_stop_update(void);
struct LbStopUpdateAtEnd {
    ~LbStopUpdateAtEnd() { lb_stop_update(); }
};
""")

    # The writers inside the runtime. All of them run on the thread that runs the
    # game; an update from another thread could overwrite a request.
    poll = 'extern "C" bool g_cpu_fast_poll = true;\n'
    core.replace(poll, poll + """extern "C" unsigned char g_lb_stop = 1u;
extern "C" void lb_stop_update(void) {
    g_lb_stop = !g_cpu_fast_poll || g_yield_poll_hint || g_runtime_break_pc != 0 ||
                (g_cycle_cap != 0 && g_runtime_cycles >= g_cycle_cap);
}
extern "C" void lb_stop_missed(void) {   // only called by a LB_STOP_CHECK build
    static unsigned long long missed = 0;
    if (++missed <= 20u)
        std::fprintf(stderr, "[lb_stop] missed %llu at 0x%08X\\n", missed, g_cpu.R[15]);
}
""")
    core.replace("void request_yield_poll() { g_yield_poll_hint = 1u; }",
                 "void request_yield_poll() { g_yield_poll_hint = 1u; g_lb_stop = 1u; }")
    core.replace(
        'extern "C" void nds_set_cycle_cap(unsigned long long cap) { g_cycle_cap = cap; }',
        'extern "C" void nds_set_cycle_cap(unsigned long long cap) { g_cycle_cap = cap; '
        "lb_stop_update(); }")
    core.replace("        g_cycle_cap = cpu_deadline;\n}",
                 "        g_cycle_cap = cpu_deadline;\n    lb_stop_update();\n}")
    core.replace("    else g_runtime_cycles += g_lb_pending;\n    g_lb_pending = 0;\n}",
                 "    else g_runtime_cycles += g_lb_pending;\n    g_lb_pending = 0;\n"
                 "    lb_stop_update();\n}")
    tick = ("    if (!(g_cpu.cpsr & CPSR_I_BIT) && pending)\n"
            "        runtime_irq(g_cpu.R[15]);\n")
    core.replace(tick + "}", """    if (!(g_cpu.cpsr & CPSR_I_BIT) && pending) {
        g_lb_stop = 1u;   // the handler looks before its first instruction
        runtime_irq(g_cpu.R[15]);
    }
    lb_stop_update();
}""")
    core.replace("        if (!break_pc_hit && !cycle_cap_hit) return false;",
                 "        if (!break_pc_hit && !cycle_cap_hit) {\n"
                 "            lb_stop_update();\n"
                 "            return false;\n"
                 "        }")
    core.replace("    g_yield_poll_hint = 0u;\n    return false;\n}",
                 "    g_yield_poll_hint = 0u;\n    lb_stop_update();\n    return false;\n}")

    # The interpreter, DMA and the diagnostic read move the clock themselves.
    entry = "void tier3_run(uint32_t /*entry*/) {\n"
    tier3.replace(entry, entry + "    const LbStopUpdateAtEnd stop_update;\n")
    dma = "void nds_dma_run(int cpu, unsigned long long target_cycles) {\n"
    io.replace(dma, dma + "    const LbStopUpdateAtEnd stop_update;\n")
    io.replace("    g_runtime_cycles = old_cycles;\n",
               "    g_runtime_cycles = old_cycles;\n    lb_stop_update();\n")
    debug.replace("        g_runtime_break_pc = pc;\n",
                  "        g_runtime_break_pc = pc;\n        lb_stop_update();\n")

    # Nothing is changed until every anchor has been found.
    for source in (header, state, core, tier3, io, debug):
        source.write()
