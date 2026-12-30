"""Check that the single stop flag never hides a stop. No ROM or display needed.

1. Every line of the assembled tree that writes one of the five values is on an
   audited list.
2. The patched functions run through random clock steps, limits, requests,
   interrupts and break addresses next to the release's own question. Whenever
   the release would look, the flag has to be set.
3. The same run with any single update taken out has to fail. Updates in files
   the model can't run are looked up at their place.
"""

from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "linux"))
from assemble import assemble
import stopflag

VALUES = ("g_runtime_cycles", "g_cycle_cap", "g_yield_poll_hint", "g_runtime_break_pc",
          "g_cpu_fast_poll")
NAMES = "|".join(VALUES)
WRITE = re.compile(rf"\b({NAMES})\s*(?:(?:<<|>>|[+\-*/%|&^])?=(?!=)|\+\+|--)"
                   rf"|(?:\+\+|--|(?<!&)&)\s*({NAMES})\b(?!\s*&)")

# Every line that writes one of the values. A new writer has to update the flag
# (or request a look), then its line may be added here.
AUDITED = {
    "recompiler/armv4t/runtime_arm.cpp": [
        "g_runtime_cycles = 0;",                       # not part of the runner
    ],
    "runner/src/debug_server.cpp": [
        "g_runtime_break_pc = pc;",                    # followed by an update
        "g_runtime_break_pc = 0;",                     # leaves the flag set
    ],
    "runner/src/io.cpp": [
        "g_runtime_cycles = scheduler_cpu_cycles(slot);",   # diagnostic read
        "g_runtime_cycles = old_cycles;",              # followed by an update
        "g_runtime_cycles += uint64_t{unit} << (cpu == 0 ? 1u : 0u);",   # DMA, at its end
    ],
    "runner/src/runtime_arm.cpp": [
        'extern "C" unsigned long long g_runtime_cycles = 0;',
        'extern "C" uint32_t g_runtime_break_pc = 0;',
        'extern "C" unsigned long long g_cycle_cap = 0;',
        'extern "C" uint32_t g_yield_poll_hint = 1u;',
        'extern "C" bool g_cpu_fast_poll = true;',
        "void request_yield_poll() { g_yield_poll_hint = 1u; g_lb_stop = 1u; }",
        'extern "C" void nds_set_cycle_cap(unsigned long long cap) '
        "{ g_cycle_cap = cap; lb_stop_update(); }",
        "g_cycle_cap = cpu_deadline;",
        "g_cycle_cap = cap;",                          # nds_slice_begin requests a look
        "g_runtime_cycles = 0;",                       # reset, nds_slice_begin follows
        "g_runtime_cycles += p >> 8;",                 # only from commit and tick
        "else g_runtime_cycles += g_lb_pending;",
        "g_runtime_cycles += g_deferred_cycles;",
        "g_runtime_cycles += cycles + g_deferred_cycles + g_lb_pending;",
        "g_yield_poll_hint = 0u;",
        "g_cpu_fast_poll = configured_cpu_fast_poll();",   # requests a look
    ],
    # Between slices, or the end of one. nds_slice_begin requests a look.
    "runner/src/scheduler.cpp": [
        "g_runtime_cycles = g_slot[cpu].cycles;",
        "g_runtime_cycles = g_slot[cpu].cycles;",
        "g_runtime_cycles = enter;",
        "g_runtime_cycles = nds_event_break_hit() ? enter : cap;",
    ],
    "runner/src/tier3.cpp": [                          # updated when it returns
        "g_runtime_cycles += cyc + runtime_deferred_cycles_take();",
        "g_runtime_cycles += (g_nds_active == NDS_ARM9)",
    ],
}

# Updates outside the functions of the model, with the line they belong to.
IN_PLACE = {
    "tier3.cpp": "void tier3_run(uint32_t /*entry*/) {\n    const LbStopUpdateAtEnd stop_update;\n",
    "io.cpp": "void nds_dma_run(int cpu, unsigned long long target_cycles) {\n"
              "    const LbStopUpdateAtEnd stop_update;\n",
    "io.cpp ": "    g_runtime_cycles = old_cycles;\n    lb_stop_update();\n",
    "debug_server.cpp": "        g_runtime_break_pc = pc;\n        lb_stop_update();\n",
}


def writers(tree: Path) -> dict:
    found = {}
    for folder in ("runner/src", "recompiler/armv4t"):
        for path in sorted((tree / folder).rglob("*")):
            if path.suffix not in (".c", ".cpp", ".h", ".inc", ".hpp"):
                continue
            for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
                code = " ".join(re.sub(r"/\*.*?\*/", "", line.split("//")[0]).split())
                if WRITE.search(code) and not code.startswith("*"):
                    found.setdefault(path.relative_to(tree).as_posix(), []).append(code)
    return found


def function(text: str, start: str) -> str:
    """One function of the real source, up to the brace in the first column."""
    begin = text.index(start)
    line = text.index("\n", begin)
    if text[begin:line].rstrip().endswith("}"):
        return text[begin:line] + "\n"
    return text[begin:text.index("\n}", begin) + 2] + "\n"


def question(header: str) -> str:
    return function(header, "static inline bool lb_should_yield(void) {")


def program(core: str, new: str, old: str, state: str) -> str:
    parts = [function(core, start) for start in (
        'extern "C" void lb_stop_update(void) {',
        "void request_yield_poll() {",
        'extern "C" void nds_set_cycle_cap(',
        'extern "C" void nds_reschedule_slice(',
        'extern "C" void nds_slice_begin(',
        "static inline void lb_clock_commit(",
        'extern "C" void lb_commit_pending(void) {',
        'extern "C" void runtime_tick(uint32_t cycles) {',
        'extern "C" bool runtime_should_yield(void) {',
    )]
    at_end = state[state.index("struct LbStopUpdateAtEnd {"):]
    return (PREAMBLE + "\n".join(parts) + at_end[:at_end.index("\n};") + 4]
            + question(new).replace("lb_should_yield", "ask_flag")
            + question(old).replace("lb_should_yield", "ask_release")
                           .replace("(runtime_should_yield)()", "true")
            + MAIN)


PREAMBLE = r"""
#include <cstdint>
#include <cstdio>
#include <random>
#define CPSR_I_BIT 0x80u
enum NdsCpu { NDS_ARM9 = 0, NDS_ARM7 = 1 };
struct { uint32_t R[16]; uint32_t cpsr; } g_cpu{};
int g_nds_active = NDS_ARM9;
extern "C" {
unsigned long long g_runtime_cycles = 0, g_cycle_cap = 0, g_lb_pending = 0;
uint32_t g_runtime_break_pc = 0, g_yield_poll_hint = 1u;
unsigned g_lb_clock_q8 = 256u;
bool g_cpu_fast_poll = true, g_unwinding = false;
unsigned char g_lb_stop = 1u;
}
static unsigned long long g_lb_clock_frac = 0;
uint32_t g_deferred_cycles = 0;
bool g_nds_terminal = false, g_nds_insn_stop = false, halted = false, code_changed = false;
uint32_t g_nds_irq_pending_cache[2]{};
bool nds_event_break_hit() { return false; }
bool nds_cpu_halted(int) { return halted; }
bool nds_dma_cpu_stalled(int) { return false; }
bool active_static_code_changed() { return code_changed; }
uint32_t nds_irq_pending(int) { return 0; }
void request_yield_poll();
void nds_halt(const char*) { g_nds_terminal = true; request_yield_poll(); }
void runtime_irq(uint32_t);
"""

MAIN = r"""
static unsigned long long missed = 0, handlers = 0;
// The handler's first instruction asks before runtime_tick has returned.
void runtime_irq(uint32_t) {
    const uint32_t saved = g_cpu.cpsr;
    g_cpu.cpsr |= CPSR_I_BIT;
    g_runtime_cycles += 3;
    ++handlers;
    if (ask_release() && !g_lb_stop) ++missed;
    g_cpu.cpsr = saved;
}
// The interpreter and DMA: they move the clock and update when they return.
static void other_writer(uint32_t cycles) {
    const LbStopUpdateAtEnd stop_update;
    g_runtime_cycles += cycles;
}
int main() {
    std::mt19937 rng(20261230);
    auto below = [&](uint32_t n) { return uint32_t(rng() % n); };
    unsigned long long asked = 0, quiet = 0, stops = 0, breaks = 0;
    nds_slice_begin(500);
    for (int i = 0; i < 3000000; ++i) {
        // One instruction: its cost waits, or is committed at a jump.
        g_cpu.R[15] = 0x02000000u + 4u * below(4096);
        const uint32_t what = below(4000);
        if (what < 700) runtime_tick(1 + below(9));
        else g_lb_pending += 1 + below(4);
        if (what == 3999) lb_commit_pending();
        if (what == 3998) { g_lb_pending += below(400); lb_commit_pending(); }
        if (what == 3997) nds_reschedule_slice((g_runtime_cycles >> 1) + below(40));
        if (what == 3996) nds_reschedule_slice(g_runtime_cycles >> 2);
        if (what == 3995) { halted = true; request_yield_poll(); }
        if (what == 3994) { code_changed = true; request_yield_poll(); }
        if (what == 3993) { g_nds_irq_pending_cache[0] = below(2); }
        if (what == 3992) g_deferred_cycles = below(300);
        if (what == 3991) nds_set_cycle_cap(g_runtime_cycles + below(3));
        // Break at one of the next instructions, as the debug command does.
        if (what == 3990) { g_runtime_break_pc = 0x02000000u + 4u * below(64); lb_stop_update(); }
        if (g_runtime_break_pc) g_cpu.R[15] = 0x02000000u + 4u * below(64);
        if (what > 3000 && what < 3100) g_runtime_break_pc = 0;
        if (what == 3988) g_lb_clock_q8 = below(2) ? 256u : 200u + below(200);
        if (what == 3987) { g_cpu_fast_poll = false; request_yield_poll(); }
        if (what > 3100 && what < 3200) g_cpu_fast_poll = true;
        if (what > 3980 && what < 3986) other_writer(below(300));
        const bool release = ask_release();
        ++asked;
        if (!g_lb_stop) ++quiet;
        if (release && !g_lb_stop) { ++missed; lb_stop_update(); }
        if (ask_flag()) {   // a stop: the scheduler begins the next slice
            ++stops;
            breaks += g_nds_terminal;
            lb_commit_pending();
            halted = code_changed = g_unwinding = g_nds_terminal = false;
            nds_slice_begin(g_runtime_cycles + 50 + below(4000));
        }
    }
    std::printf("%llu questions, %llu quiet, %llu stops, %llu breaks, %llu interrupts\n",
                asked, quiet, stops, breaks, handlers);
    std::printf("%llu missed\n", missed);
    if (missed) return 1;
    if (!breaks || !handlers) { std::puts("a kind of stop never happened"); return 3; }
    // A flag that is always set would be right and useless.
    if (quiet < asked * 9 / 10) { std::puts("the flag is set too often"); return 2; }
    return 0;
}
"""


def run(source: str, folder: Path, name: str) -> subprocess.CompletedProcess:
    cpp = folder / f"{name}.cpp"
    cpp.write_text(source, encoding="utf-8")
    compiler = shlex.split(os.environ.get("CXX", "c++"))
    subprocess.run([*compiler, "-std=c++20", "-O1", "-Wall", "-Wno-unused-function",
                    str(cpp), "-o", str(folder / name)], check=True)
    return subprocess.run([str(folder / name)], capture_output=True, text=True, timeout=60)


def main() -> None:
    release = Path(sys.argv[1])
    with tempfile.TemporaryDirectory() as name:
        tmp = Path(name)
        tree = tmp / "tree"
        shutil.copytree(release, tree)
        header = tree / "recompiler/armv4t/runtime_arm.h"
        old = header.read_text(encoding="utf-8")

        # A changed header or a missing place is refused and nothing is written.
        # The place in debug_server.cpp is the last one looked for.
        debug = tree / "runner/src/debug_server.cpp"
        touched = [header] + [tree / "runner/src" / name for name in
                              ("state.h", "runtime_arm.cpp", "tier3.cpp", "io.cpp")]
        for path, text, other in ((header, old, old + "// changed upstream\n"),
                                  (debug, debug.read_text(encoding="utf-8"), "")):
            path.write_text(other or text.replace("g_runtime_break_pc = pc;", "", 1),
                            encoding="utf-8")
            before = [file.read_bytes() for file in touched]
            try:
                stopflag.apply(tree)
            except ValueError as error:
                if path.name not in str(error):   # refused for another reason
                    raise
            else:
                raise AssertionError(f"A changed {path.name} was accepted")
            if before != [file.read_bytes() for file in touched]:
                raise AssertionError("A refused change wrote files")
            path.write_text(text, encoding="utf-8")

        # The whole series in its real order.
        assemble(tree)
        found = writers(tree)
        for name in sorted(found.keys() | AUDITED.keys()):
            if sorted(found.get(name, [])) != sorted(AUDITED.get(name, [])):
                raise AssertionError(f"Writers of the stop values changed in {name}: "
                                     + "; ".join(found.get(name, [])))
        for name, text in IN_PLACE.items():
            if (tree / "runner/src" / name.strip()).read_text(encoding="utf-8").count(text) != 1:
                raise AssertionError(f"The update in {name.strip()} is not at its place")
        # The interpreter moves the clock in its loop and updates the flag when it
        # returns. Until then nothing may ask the flag: it looks at the clock itself
        # and leaves the loop before translated code runs.
        interpreter = re.sub(r"//[^\n]*|/\*.*?\*/", "", (tree / "runner/src/tier3.cpp")
                             .read_text(encoding="utf-8"), flags=re.S)
        if re.search(r"\b(?:runtime_should_yield|lb_should_yield|runtime_dispatch|runtime_irq)"
                     r"\s*\(|\bg_lb_stop\b", interpreter):
            raise AssertionError("The interpreter asks the flag before it is up to date")
        if interpreter.count("if (nds_slice_over())") != 1:
            raise AssertionError("The interpreter no longer looks at the clock itself")
        generator = (tree / "recompiler/armv4t/arm_codegen.cpp").read_text(encoding="utf-8")
        if WRITE.search(generator):
            raise AssertionError("Translated code writes one of the values itself")

        core = (tree / "runner/src/runtime_arm.cpp").read_text(encoding="utf-8")
        state = (tree / "runner/src/state.h").read_text(encoding="utf-8")
        new = header.read_text(encoding="utf-8")
        done = run(program(core, new, old, state), tmp, "all")
        if done.returncode:
            raise AssertionError(done.stdout + done.stderr)
        print(done.stdout.strip().replace("\n", ", "))

        # Take out one update after the other. Each one has to be noticed.
        cuts = {
            "request": ("g_yield_poll_hint = 1u; g_lb_stop = 1u;", "g_yield_poll_hint = 1u;"),
            "limit": ("g_cycle_cap = cap; lb_stop_update(); }", "g_cycle_cap = cap; }"),
            "deadline": ("cpu_deadline;\n    lb_stop_update();", "cpu_deadline;"),
            "commit": ("g_lb_pending = 0;\n    lb_stop_update();", "g_lb_pending = 0;"),
            "tick": ("    }\n    lb_stop_update();\n}", "    }\n}"),
            "break address": (" || g_runtime_break_pc != 0 ||", " ||"),
            "slow mode": ("g_lb_stop = !g_cpu_fast_poll || ", "g_lb_stop = "),
            "interrupt": ("        g_lb_stop = 1u;   // the handler", "        // the handler"),
        }
        programs = {cut: program(core.replace(text, without), new, old, state)
                    for cut, (text, without) in cuts.items() if core.count(text) == 1}
        if programs.keys() != cuts.keys():
            raise AssertionError(f"Expected one update each at {cuts.keys() - programs.keys()}")
        programs["end"] = program(core, new, old, state.replace(
            "~LbStopUpdateAtEnd() { lb_stop_update(); }", "~LbStopUpdateAtEnd() {}"))
        with ThreadPoolExecutor(2) as pool:
            results = pool.map(lambda cut: (cut, run(programs[cut], tmp, cut)), programs)
            for cut, done in results:
                if done.returncode != 1:
                    raise AssertionError(
                        f"Nobody notices the missing update at {cut}: {done.stdout}{done.stderr}")


if __name__ == "__main__":
    main()
