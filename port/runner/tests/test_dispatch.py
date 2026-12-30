"""Verify fast ARM9 dispatch, code-change guards, tail jumps, and CRS.

Compiles the real pre-patch and patched runner/src/runtime_arm.cpp side by side
into isolated shared libraries (-Wl,-Bsymbolic, dlopen RTLD_LOCAL), then runs
both in lockstep across:
  1. Anchor refusal when an expected runtime_arm.cpp snippet is missing.
  2. Targeted edge cases (slice boundaries, 1/2-page Main RAM/ITCM/WRAM/straddle
     code writes, nested writes to caller's page 0/1, already-invalidated guard
     restoration, immutable pc=0/BIOS, >2-page rejection, multi-variant overlay
     and union-cache eviction, 20,000-deep tail fallthrough with O(1) host
     stack, fallthrough from ARM7/outside/nested/Tier-3, trace & discovery
     modes, absent ITCM stats, g_busf_main.gen=nullptr fallback, CRS top/deep/
     wrong-mode/miss/cancel/overflow, and 2-way conflict resistance).
  3. 2,000,000+ randomized calls, returns, tail jumps, slice stops, mode
     toggles, and code writes, comparing every entry, CPU/unwind/halt/stop
     state, call-return stack, trace ring, and dispatch counters.
  4. Single-check mutation tests: removing any individual guard or check from
     the patched runtime_arm.cpp must fail the test.

Usage:
  python3 test_dispatch.py <unpacked v0.4.32 runner source> [--without-patch]
"""

from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "linux"))
from assemble import assemble
import dispatch
import stopflag


STUBS_CPP = r"""
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "dispatch_stats.h"
#include "runtime_arm.h"
#include "state.h"

// External globals expected by runtime_arm.cpp.
uint64_t g_coverage_write_epoch = 0;
uint32_t g_lb_tier3_entry_skip = 0xFFFFFFFFu;
bool g_nds_insn_stop = false;
uint32_t g_nds_irq_pending_cache[2]{};

extern "C" {
NdsBusFastWin g_busf_main = {};
NdsBusFastWin g_busf_wram_lo[2] = {};
NdsBusFastWin g_busf_wram_hi[2] = {};
NdsBusFastWin g_busf_itcm = {};
NdsBusFastWin g_busf_dtcm = {};
uint32_t g_busf_itcm_limit = 0x02000000u;
uint32_t g_busf_dtcm_base = 0;
uint32_t g_busf_dtcm_limit = 0;
int nds_has_bank(uint32_t pc, int thumb);
extern unsigned long long g_cycle_cap;
extern uint32_t g_yield_poll_hint;
extern unsigned char g_lb_stop;
}

namespace {

constexpr uint32_t kMainSize = 4u << 20;
constexpr uint32_t kMainMask = kMainSize - 1u;
constexpr uint32_t kItcmBase = 0x01FF8000u;
constexpr uint32_t kItcmSize = 0x00008000u;
constexpr uint32_t kWramBase = 0x03000000u;
constexpr uint32_t kWramSize = 0x00010000u;

std::vector<uint8_t> g_main_ram(kMainSize, 0u);
std::vector<uint8_t> g_main_prov(kMainSize, 0u);
std::vector<uint32_t> g_main_gen(kMainSize >> 12u, 1u);

std::vector<uint8_t> g_itcm_ram(kItcmSize, 0u);
std::vector<uint8_t> g_itcm_prov(kItcmSize, 0u);
std::vector<uint32_t> g_itcm_gen(kItcmSize >> 12u, 1u);

std::vector<uint8_t> g_wram_ram(kWramSize, 0u);
std::vector<uint8_t> g_wram_prov(kWramSize, 0u);
std::vector<uint32_t> g_wram_gen(kWramSize >> 12u, 1u);

bool is_main(uint32_t a) { return a >= 0x02000000u && a < 0x03000000u; }
bool is_itcm(uint32_t a) { return a >= kItcmBase && a < kItcmBase + kItcmSize; }
bool is_wram(uint32_t a) { return a >= kWramBase && a < kWramBase + kWramSize; }

bool read_byte(uint32_t a, uint8_t& out) {
    if (is_main(a)) { out = g_main_ram[a & kMainMask]; return true; }
    if (is_itcm(a)) { out = g_itcm_ram[a - kItcmBase]; return true; }
    if (is_wram(a)) { out = g_wram_ram[a - kWramBase]; return true; }
    return false;
}

void write_byte_raw(uint32_t a, uint8_t v, bool set_prov) {
    if (is_main(a)) {
        g_main_ram[a & kMainMask] = v;
        if (set_prov) g_main_prov[a & kMainMask] = 1u;
    } else if (is_itcm(a)) {
        g_itcm_ram[a - kItcmBase] = v;
        if (set_prov) g_itcm_prov[a - kItcmBase] = 1u;
    } else if (is_wram(a)) {
        g_wram_ram[a - kWramBase] = v;
        if (set_prov) g_wram_prov[a - kWramBase] = 1u;
    }
}

void bump_gen(uint32_t page) {
    if (is_main(page)) ++g_main_gen[(page & kMainMask) >> 12u];
    else if (is_itcm(page)) ++g_itcm_gen[(page - kItcmBase) >> 12u];
    else if (is_wram(page)) ++g_wram_gen[(page - kWramBase) >> 12u];
}

void set_prov_range(uint32_t addr, uint32_t size, uint8_t val) {
    for (uint32_t i = 0; i < size; ++i) {
        uint32_t a = addr + i;
        if (is_main(a)) g_main_prov[a & kMainMask] = val;
        else if (is_itcm(a)) g_itcm_prov[a - kItcmBase] = val;
        else if (is_wram(a)) g_wram_prov[a - kWramBase] = val;
    }
}

}  // namespace

// Shared ABI between libold.so / libnew.so and driver.
struct HarnessEvent {
    uint8_t kind;   // 1=static, 2=tier3, 3=clean_reject, 4=should_yield, 5=crs_ret
    uint8_t cpu;
    uint8_t thumb;
    uint8_t aux;
    uint32_t id;
    uint32_t pc;
};

struct FuncSpec {
    uint32_t id;
    uint32_t pc;
    uint8_t thumb;
    uint8_t cpu;
    uint8_t bank;
    uint8_t has_val;
    uint32_t val_addr;
    uint32_t val_size;
    uint8_t fill_byte;
};

struct HarnessApi;
using StaticCb = void (*)(HarnessApi* api, const FuncSpec* spec, uintptr_t sp);
using Tier3Cb = void (*)(HarnessApi* api, uint32_t pc);

struct HarnessApi {
    // Event buffer + hard invariant counters.
    std::vector<HarnessEvent>* events;
    uint64_t stale_exec_count;
    StaticCb on_static;
    Tier3Cb on_tier3;
    void* user;

    // Catalog of registered functions.
    const FuncSpec* funcs;
    uint32_t func_count;
    uint32_t old_collide[2];
    uint32_t new_same_set[3];
    uint32_t evict_set[3];  // [0]=overlay with >2-page 2nd bank, [1]=Q, [2]=R

    // Control and memory helpers.
    void (*reset_all)(bool with_fast_main_gen);
    void (*write_code)(uint32_t addr, uint32_t size, uint8_t val, bool call_note, bool set_prov);
    void (*restore_func)(uint32_t id, bool clear_prov, bool call_note);
    void (*set_prov)(uint32_t addr, uint32_t size, uint8_t val);
    void (*set_fast_gen)(bool enabled);
    void (*re_register_banks)(void);

    // Direct runtime_arm.cpp entry points.
    void (*dispatch)(uint32_t target_pc);
    void (*dispatch_exchange)(uint32_t target_pc);
    void (*dispatch_branch)(uint32_t target_pc);
    void (*dispatch_call)(uint32_t target_pc);
    void (*dispatch_fallthrough)(uint32_t target_pc);
    void (*call_push)(uint32_t ret_pc);
    int (*call_should_return)(uint32_t target_pc);
    void (*call_cancel)(uint32_t ret_pc);
    uint32_t (*call_depth)(void);
    const uint32_t* (*call_data)(void);
    void (*call_restore)(const uint32_t* e, uint32_t d);
    void (*note_code_write)(void);
    bool (*should_yield_fn)(void);
    bool (*should_yield_fast)(void);
    bool (*slice_yield)(void);
    bool (*unwinding)(void);
    void (*clear_unwinding)(void);
    void (*slice_begin)(unsigned long long cap);
    void (*set_cycle_cap)(unsigned long long cap);
    void (*set_deep_trace)(uint32_t on);
    void (*trace_reset)(void);
    uint32_t (*trace_copy)(RuntimeTraceEntry* out, uint32_t max_entries);
    int (*has_bank)(uint32_t pc, int thumb);

    // Observable state pointers.
    ArmCpuState* cpu;
    NdsCpu* nds_active;
    bool* nds_terminal;
    const char** nds_halt_reason;
    bool* discover_misses;
    unsigned long long* runtime_cycles;
    unsigned long long* cycle_cap;
    uint32_t* yield_poll_hint;
    unsigned char* lb_stop;
    NdsDispatchStats* stats;
};

namespace {

constexpr uint32_t kMaxFuncs = 64u;
std::vector<HarnessEvent> g_events;
std::vector<FuncSpec> g_specs;
std::vector<std::vector<uint8_t>> g_expected;
std::vector<NdsStaticValidation> g_vals;
std::vector<DispatchEntry> g_bank9_0;
std::vector<DispatchEntry> g_bank9_1;
std::vector<DispatchEntry> g_bank7_0;
HarnessApi g_api{};

inline void record(uint8_t kind, uint8_t aux, uint32_t id, uint32_t pc) {
    g_events.push_back({kind, uint8_t(g_nds_active),
                        uint8_t((g_cpu.cpsr & CPSR_T_BIT) ? 1u : 0u),
                        aux, id, pc});
}

void thunk_common(uint32_t id) {
    volatile uint8_t stack_anchor = 0;
    const FuncSpec& sp = g_specs[id];
    if (sp.has_val) {
        if (!bus_live_bytes_equal(sp.val_addr, g_expected[id].data(), sp.val_size)) {
            ++g_api.stale_exec_count;
        }
    }
    record(1u, 0u, id, g_cpu.R[15]);
    if (g_api.on_static) {
        g_api.on_static(&g_api, &sp, reinterpret_cast<uintptr_t>(&stack_anchor));
    }
}

template <uint32_t N>
void thunk_fn() { thunk_common(N); }

template <uint32_t... Is>
constexpr auto make_thunks(std::integer_sequence<uint32_t, Is...>) {
    return std::array<void (*)(void), sizeof...(Is)>{&thunk_fn<Is>...};
}

constexpr auto kThunks = make_thunks(std::make_integer_sequence<uint32_t, kMaxFuncs>{});

uint32_t new_set_idx(uint32_t pc) {
    return ((pc >> 1u) * 2654435761u) >> (32u - 13u);
}

uint32_t add_func(uint8_t cpu, uint8_t bank, uint32_t pc, uint8_t thumb,
                  bool has_val, uint32_t val_addr, uint32_t val_size, uint8_t fill) {
    const uint32_t id = static_cast<uint32_t>(g_specs.size());
    g_specs.push_back({id, pc, thumb, cpu, bank, uint8_t(has_val ? 1u : 0u),
                       val_addr, val_size, fill});
    g_expected.emplace_back(has_val ? val_size : 0u, fill);
    if (has_val) {
        for (uint32_t i = 0; i < val_size; ++i)
            g_expected[id][i] = static_cast<uint8_t>(fill ^ (i & 0xFFu));
    }
    return id;
}

void build_catalog() {
    if (!g_specs.empty()) return;

    // 0..1: OLD 1-way colliding pair (both hash to 0x3002 in old 1-way cache).
    g_api.old_collide[0] = add_func(0, 0, 0x02004000u, 0, true, 0x02004000u, 64u, 0x11u);
    g_api.old_collide[1] = add_func(0, 0, 0x02024020u, 0, true, 0x02024020u, 64u, 0x12u);

    // 2..3: Same PC, ARM (0) and Thumb (1) in Main RAM (share live bytes).
    add_func(0, 0, 0x02005000u, 0, true, 0x02005000u, 64u, 0x13u);
    add_func(0, 0, 0x02005000u, 1, true, 0x02005000u, 64u, 0x13u);

    // 4..5: 2-page Main RAM straddlers (ARM and Thumb).
    add_func(0, 0, 0x02006F80u, 0, true, 0x02006F80u, 256u, 0x15u);
    add_func(0, 0, 0x02008FA0u, 1, true, 0x02008FA0u, 256u, 0x16u);

    // 6..8: 3 functions hashing to the EXACT same set in NEW's 2-way cache.
    const uint32_t target_set = new_set_idx(0x02100000u);
    uint32_t found = 0;
    for (uint32_t pc = 0x02100000u; found < 3u && pc < 0x021F0000u; pc += 0x40u) {
        if (new_set_idx(pc) == target_set) {
            g_api.new_same_set[found] = add_func(0, 0, pc, 0, true, pc, 64u, uint8_t(0x20u + found));
            ++found;
        }
    }

    // 9..10: 1-page and 2-page ITCM (kCacheSlowPages).
    add_func(0, 0, 0x01FF8100u, 0, true, 0x01FF8100u, 64u, 0x31u);
    add_func(0, 0, 0x01FFAF80u, 0, true, 0x01FFAF80u, 256u, 0x32u);

    // 11..12: 1-page and 2-page WRAM (kCacheSlowPages).
    add_func(0, 0, 0x03001100u, 0, true, 0x03001100u, 64u, 0x33u);
    add_func(0, 0, 0x03002F80u, 0, true, 0x03002F80u, 256u, 0x34u);

    // 13: Boundary-straddling Main RAM -> WRAM (m0=true, m1=false -> kCacheSlowPages).
    add_func(0, 0, 0x02FFFF80u, 0, true, 0x02FFFF80u, 256u, 0x35u);

    // 14..17: Immutable entries (validation==nullptr): BIOS ARM/Thumb and pc=0 ARM/Thumb.
    add_func(0, 0, 0xFFFF0100u, 0, false, 0u, 0u, 0u);
    add_func(0, 0, 0xFFFF0100u, 1, false, 0u, 0u, 0u);
    add_func(0, 0, 0x00000000u, 0, false, 0u, 0u, 0u);
    add_func(0, 0, 0x00000000u, 1, false, 0u, 0u, 0u);

    // 18: >2-page Main RAM entry (3 pages -> rejected by both old and new).
    add_func(0, 0, 0x02010F00u, 0, true, 0x02010F00u, 0x1300u, 0x41u);

    // 19..20: Multi-variant overlay PC in Main RAM (Bank 0 vs Bank 1, 1-page union).
    add_func(0, 0, 0x02014100u, 0, true, 0x02014100u, 64u, 0x51u);
    add_func(0, 1, 0x02014100u, 0, true, 0x02014100u, 64u, 0x52u);

    // 21..24: Eviction-test set: [0]=overlay with Bank 0 (1-page) + Bank 1 (3-page union -> !lb_u),
    // plus two distinct functions Q, R in the EXACT same NEW set.
    const uint32_t ev_pc = 0x02018000u;
    const uint32_t ev_set = new_set_idx(ev_pc);
    g_api.evict_set[0] = add_func(0, 0, ev_pc, 0, true, ev_pc, 64u, 0x61u);
    add_func(0, 1, ev_pc, 0, true, ev_pc, 0x2200u, 0x62u);  // 3 pages -> union > 2 pages
    uint32_t ev_found = 1;
    for (uint32_t pc = 0x02200000u; ev_found < 3u && pc < 0x023F0000u; pc += 0x40u) {
        if (new_set_idx(pc) == ev_set) {
            g_api.evict_set[ev_found] = add_func(0, 0, pc, 0, true, pc, 64u, uint8_t(0x63u + ev_found));
            ++ev_found;
        }
    }

    // 25..36: Extra Main RAM ARM/Thumb functions for randomized fuzzing.
    for (uint32_t i = 0; i < 12u; ++i) {
        const bool thumb = (i % 3u) == 0u;
        const bool two_page = (i % 4u) == 0u;
        const uint32_t pc = two_page ? (0x02060F80u + i * 0x2000u)
                                     : (0x020A0100u + i * 0x1200u + (thumb ? 2u : 0u));
        add_func(0, 0, pc, uint8_t(thumb ? 1u : 0u), true, pc, two_page ? 256u : 64u,
                 uint8_t(0x70u + i));
    }

    // 37..42: ARM7 functions (Main RAM 1-page, 2-page, WRAM 1-page, WRAM 2-page, immutable, Thumb).
    add_func(1, 0, 0x020C0100u, 0, true, 0x020C0100u, 64u, 0x81u);
    add_func(1, 0, 0x020C2F80u, 0, true, 0x020C2F80u, 256u, 0x82u);
    add_func(1, 0, 0x03005100u, 0, true, 0x03005100u, 64u, 0x83u);
    add_func(1, 0, 0x03006F80u, 0, true, 0x03006F80u, 256u, 0x84u);
    add_func(1, 0, 0x00001000u, 0, false, 0u, 0u, 0u);
    add_func(1, 0, 0x020C4102u, 1, true, 0x020C4102u, 64u, 0x86u);

    g_vals.resize(g_specs.size());
    for (uint32_t i = 0; i < g_specs.size(); ++i) {
        const FuncSpec& sp = g_specs[i];
        const NdsStaticValidation* vp = nullptr;
        if (sp.has_val) {
            g_vals[i] = {sp.val_addr, sp.val_size, g_expected[i].data()};
            vp = &g_vals[i];
        }
        DispatchEntry de{sp.pc, sp.thumb, kThunks[i], vp};
        if (sp.cpu == 0 && sp.bank == 0) g_bank9_0.push_back(de);
        else if (sp.cpu == 0 && sp.bank == 1) g_bank9_1.push_back(de);
        else g_bank7_0.push_back(de);
    }
    auto by_addr = [](const DispatchEntry& a, const DispatchEntry& b) {
        return a.addr < b.addr;
    };
    std::stable_sort(g_bank9_0.begin(), g_bank9_0.end(), by_addr);
    std::stable_sort(g_bank9_1.begin(), g_bank9_1.end(), by_addr);
    std::stable_sort(g_bank7_0.begin(), g_bank7_0.end(), by_addr);

    g_api.funcs = g_specs.data();
    g_api.func_count = static_cast<uint32_t>(g_specs.size());
}

void write_code_impl(uint32_t addr, uint32_t size, uint8_t val, bool call_note, bool set_prov) {
    uint32_t last_page = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < size; ++i) {
        const uint32_t a = addr + i;
        write_byte_raw(a, val, set_prov);
        const uint32_t p = a & ~0xFFFu;
        if (p != last_page) { bump_gen(p); last_page = p; }
    }
    if (call_note) runtime_note_code_write();
}

void restore_func_impl(uint32_t id, bool clear_prov, bool call_note) {
    const FuncSpec& sp = g_specs[id];
    if (!sp.has_val) return;
    uint32_t last_page = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < sp.val_size; ++i) {
        const uint32_t a = sp.val_addr + i;
        write_byte_raw(a, g_expected[id][i], !clear_prov);
        if (clear_prov) set_prov_range(a, 1u, 0u);
        const uint32_t p = a & ~0xFFFu;
        if (p != last_page) { bump_gen(p); last_page = p; }
    }
    if (call_note) runtime_note_code_write();
}

void set_fast_gen_impl(bool enabled) {
    g_busf_main = {g_main_ram.data(), g_main_prov.data(),
                   enabled ? g_main_gen.data() : nullptr, kMainMask};
}

void re_register_banks_impl() {
    nds_register_dispatch(NDS_ARM9, g_bank9_0.data(), unsigned(g_bank9_0.size()), 0xFFFF0000u);
    nds_register_dispatch(NDS_ARM9, g_bank9_1.data(), unsigned(g_bank9_1.size()), 0xFFFF0000u);
    nds_register_dispatch(NDS_ARM7, g_bank7_0.data(), unsigned(g_bank7_0.size()), 0x00000000u);
}

void flush_banks_impl() {
    runtime_init(nullptr);
    re_register_banks_impl();
}

void reset_all_impl(bool with_fast_main_gen) {
    build_catalog();
    std::fill(g_main_ram.begin(), g_main_ram.end(), 0u);
    std::fill(g_main_prov.begin(), g_main_prov.end(), 0u);
    std::fill(g_main_gen.begin(), g_main_gen.end(), 1u);
    std::fill(g_itcm_ram.begin(), g_itcm_ram.end(), 0u);
    std::fill(g_itcm_prov.begin(), g_itcm_prov.end(), 0u);
    std::fill(g_itcm_gen.begin(), g_itcm_gen.end(), 1u);
    std::fill(g_wram_ram.begin(), g_wram_ram.end(), 0u);
    std::fill(g_wram_prov.begin(), g_wram_prov.end(), 0u);
    std::fill(g_wram_gen.begin(), g_wram_gen.end(), 1u);

    // Populate initial live RAM (with write provenance, as required by lookup_in)
    // for bank 0 functions so bank 0 starts live on overlays.
    for (uint32_t i = 0; i < g_specs.size(); ++i) {
        if (g_specs[i].has_val && g_specs[i].bank == 0) {
            for (uint32_t j = 0; j < g_specs[i].val_size; ++j)
                write_byte_raw(g_specs[i].val_addr + j, g_expected[i][j], true);
        }
    }
    // Absent dirty ITCM (0x01FF9000) and absent dirty Main RAM (0x02081000) have write provenance.
    set_prov_range(0x01FF9000u, 64u, 1u);
    set_prov_range(0x02081000u, 64u, 1u);

    set_fast_gen_impl(with_fast_main_gen);
    g_busf_itcm = {g_itcm_ram.data(), g_itcm_prov.data(), g_itcm_gen.data(), kItcmSize - 1u};
    g_busf_wram_lo[0] = g_busf_wram_lo[1] = {g_wram_ram.data(), g_wram_prov.data(),
                                             g_wram_gen.data(), kWramSize - 1u};
    g_events.clear();
    g_api.stale_exec_count = 0;
    std::memset(g_nds_dispatch_stats, 0, sizeof g_nds_dispatch_stats);

    runtime_init(nullptr);
    runtime_set_deep_trace(0u);
    runtime_trace_reset();
    g_discover_static_misses = false;
    g_nds_active = NDS_ARM9;
    g_cpu.cpsr = 0x1Fu;
    nds_slice_begin(1000000000ull);
    g_runtime_cycles = 0;
    re_register_banks_impl();
}

bool should_yield_raw() { return (runtime_should_yield)(); }
bool should_yield_macro() { return runtime_should_yield(); }

}  // namespace

// Bus / scheduler / Tier-3 stubs expected by runtime_arm.cpp.
void tier3_reset() {}
void tier3_run(uint32_t pc) {
    record(2u, 0u, 0u, pc);
    if (g_api.on_tier3) g_api.on_tier3(&g_api, pc);
}
void tier3_note_clean_ram_reject() { record(3u, 0u, 0u, g_cpu.R[15]); }
bool nds_cpu_halted(int) { return false; }
bool nds_dma_cpu_stalled(int) { return false; }
bool nds_event_break_hit() { return false; }
uint32_t nds_irq_pending(int) { return 0u; }
void nds_note_irq_accept(int, uint32_t) {}
void nds_note_insn_retired(int) {}
void nds_insn_hook_recompute() {}
uint8_t bus_debug_read8(int, uint32_t addr) {
    uint8_t b = 0; (void)read_byte(addr, b); return b;
}
extern "C" uint32_t bus_read_u32_slow(uint32_t addr) {
    uint32_t v = 0;
    for (uint32_t i = 0; i < 4u; ++i) {
        uint8_t b = 0; (void)read_byte(addr + i, b);
        v |= uint32_t{b} << (i * 8u);
    }
    return v;
}
extern "C" uint32_t arm7_refill_cycles(uint32_t) { return 2u; }
extern "C" uint32_t arm9_refill_cycles(uint32_t) { return 4u; }
bool bus_addr_is_writable_ram(uint32_t a) { return is_main(a) || is_itcm(a) || is_wram(a); }
bool bus_addr_has_write_provenance(uint32_t a) {
    if (is_main(a)) return g_main_prov[a & kMainMask] != 0u;
    if (is_itcm(a)) return g_itcm_prov[a - kItcmBase] != 0u;
    if (is_wram(a)) return g_wram_prov[a - kWramBase] != 0u;
    return false;
}
bool bus_range_has_write_provenance(uint32_t addr, uint32_t size) {
    if (!size) return false;
    if (is_main(addr) && is_main(addr + size - 1u)) {
        const uint32_t off = addr & kMainMask;
        if (off + size <= kMainSize) {
            const uint8_t* p = g_main_prov.data() + off;
            for (uint32_t i = 0; i < size; ++i) if (p[i]) return true;
            return false;
        }
    }
    for (uint32_t i = 0; i < size; ++i)
        if (bus_addr_has_write_provenance(addr + i)) return true;
    return false;
}
uint32_t bus_exec_page_generation(uint32_t addr) {
    if (is_main(addr)) return g_main_gen[(addr & kMainMask) >> 12u];
    if (is_itcm(addr)) return g_itcm_gen[(addr - kItcmBase) >> 12u];
    if (is_wram(addr)) return g_wram_gen[(addr - kWramBase) >> 12u];
    return 0u;
}
bool bus_live_bytes_equal(uint32_t addr, const uint8_t* expected, uint32_t size) {
    if (!expected || !size) return false;
    if (is_main(addr) && is_main(addr + size - 1u)) {
        const uint32_t off = addr & kMainMask;
        if (off + size <= kMainSize)
            return std::memcmp(g_main_ram.data() + off, expected, size) == 0;
    }
    for (uint32_t i = 0; i < size; ++i) {
        uint8_t b = 0;
        if (!read_byte(addr + i, b) || b != expected[i]) return false;
    }
    return true;
}

extern "C" HarnessApi* harness_api() {
    build_catalog();
    g_api.events = &g_events;
    g_api.reset_all = reset_all_impl;
    g_api.write_code = write_code_impl;
    g_api.restore_func = restore_func_impl;
    g_api.set_prov = set_prov_range;
    g_api.set_fast_gen = set_fast_gen_impl;
    g_api.re_register_banks = flush_banks_impl;
    g_api.dispatch = runtime_dispatch;
    g_api.dispatch_exchange = runtime_dispatch_with_exchange;
    g_api.dispatch_branch = runtime_dispatch_literal_branch;
    g_api.dispatch_call = runtime_dispatch_literal_call;
    g_api.dispatch_fallthrough = runtime_dispatch_literal_fallthrough;
    g_api.call_push = runtime_call_push_return;
    g_api.call_should_return = runtime_call_should_return;
    g_api.call_cancel = runtime_call_cancel_return;
    g_api.call_depth = runtime_call_stack_depth;
    g_api.call_data = runtime_call_stack_data;
    g_api.call_restore = runtime_call_stack_restore;
    g_api.note_code_write = runtime_note_code_write;
    g_api.should_yield_fn = should_yield_raw;
    g_api.should_yield_fast = should_yield_macro;
    g_api.slice_yield = runtime_slice_yield;
    g_api.unwinding = runtime_unwinding;
    g_api.clear_unwinding = nds_clear_unwinding;
    g_api.slice_begin = nds_slice_begin;
    g_api.set_cycle_cap = nds_set_cycle_cap;
    g_api.set_deep_trace = runtime_set_deep_trace;
    g_api.trace_reset = runtime_trace_reset;
    g_api.trace_copy = runtime_trace_copy_recent;
    g_api.has_bank = nds_has_bank;
    g_api.cpu = &g_cpu;
    g_api.nds_active = &g_nds_active;
    g_api.nds_terminal = &g_nds_terminal;
    g_api.nds_halt_reason = &g_nds_halt_reason;
    g_api.discover_misses = &g_discover_static_misses;
    g_api.runtime_cycles = &g_runtime_cycles;
    g_api.cycle_cap = &g_cycle_cap;
    g_api.yield_poll_hint = &g_yield_poll_hint;
    g_api.lb_stop = &g_lb_stop;
    g_api.stats = g_nds_dispatch_stats;
    return &g_api;
}
"""


DRIVER_CPP = r"""
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <string>
#include <unistd.h>
#include <vector>

#include "dispatch_stats.h"
#include "runtime_arm.h"
#include "state.h"

struct HarnessEvent {
    uint8_t kind;
    uint8_t cpu;
    uint8_t thumb;
    uint8_t aux;
    uint32_t id;
    uint32_t pc;
};

struct FuncSpec {
    uint32_t id;
    uint32_t pc;
    uint8_t thumb;
    uint8_t cpu;
    uint8_t bank;
    uint8_t has_val;
    uint32_t val_addr;
    uint32_t val_size;
    uint8_t fill_byte;
};

struct HarnessApi;
using StaticCb = void (*)(HarnessApi* api, const FuncSpec* spec, uintptr_t sp);
using Tier3Cb = void (*)(HarnessApi* api, uint32_t pc);

struct HarnessApi {
    std::vector<HarnessEvent>* events;
    uint64_t stale_exec_count;
    StaticCb on_static;
    Tier3Cb on_tier3;
    void* user;
    const FuncSpec* funcs;
    uint32_t func_count;
    uint32_t old_collide[2];
    uint32_t new_same_set[3];
    uint32_t evict_set[3];
    void (*reset_all)(bool with_fast_main_gen);
    void (*write_code)(uint32_t addr, uint32_t size, uint8_t val, bool call_note, bool set_prov);
    void (*restore_func)(uint32_t id, bool clear_prov, bool call_note);
    void (*set_prov)(uint32_t addr, uint32_t size, uint8_t val);
    void (*set_fast_gen)(bool enabled);
    void (*re_register_banks)(void);
    void (*dispatch)(uint32_t target_pc);
    void (*dispatch_exchange)(uint32_t target_pc);
    void (*dispatch_branch)(uint32_t target_pc);
    void (*dispatch_call)(uint32_t target_pc);
    void (*dispatch_fallthrough)(uint32_t target_pc);
    void (*call_push)(uint32_t ret_pc);
    int (*call_should_return)(uint32_t target_pc);
    void (*call_cancel)(uint32_t ret_pc);
    uint32_t (*call_depth)(void);
    const uint32_t* (*call_data)(void);
    void (*call_restore)(const uint32_t* e, uint32_t d);
    void (*note_code_write)(void);
    bool (*should_yield_fn)(void);
    bool (*should_yield_fast)(void);
    bool (*slice_yield)(void);
    bool (*unwinding)(void);
    void (*clear_unwinding)(void);
    void (*slice_begin)(unsigned long long cap);
    void (*set_cycle_cap)(unsigned long long cap);
    void (*set_deep_trace)(uint32_t on);
    void (*trace_reset)(void);
    uint32_t (*trace_copy)(RuntimeTraceEntry* out, uint32_t max_entries);
    int (*has_bank)(uint32_t pc, int thumb);
    ArmCpuState* cpu;
    NdsCpu* nds_active;
    bool* nds_terminal;
    const char** nds_halt_reason;
    bool* discover_misses;
    unsigned long long* runtime_cycles;
    unsigned long long* cycle_cap;
    uint32_t* yield_poll_hint;
    unsigned char* lb_stop;
    NdsDispatchStats* stats;
};

namespace {

static FILE* g_out = nullptr;

[[noreturn]] void fail(const std::string& msg) {
    std::fprintf(g_out ? g_out : stdout, "FAIL: %s\n", msg.c_str());
    std::fflush(g_out ? g_out : stdout);
    std::exit(1);
}

void check(bool cond, const std::string& msg) {
    if (!cond) fail(msg);
}

void set_thumb(HarnessApi* h, uint8_t t) {
    if (t) h->cpu->cpsr |= CPSR_T_BIT;
    else   h->cpu->cpsr &= ~CPSR_T_BIT;
}

void compare_state(HarnessApi* a, HarnessApi* b, const char* where, bool exact_cache = false) {
    if (a->stale_exec_count || b->stale_exec_count)
        fail(std::string(where) + ": stale translation executed! old=" +
             std::to_string(a->stale_exec_count) + " new=" + std::to_string(b->stale_exec_count));

    if (a->events->size() != b->events->size())
        fail(std::string(where) + ": event count mismatch old=" +
             std::to_string(a->events->size()) + " new=" + std::to_string(b->events->size()));
    for (size_t i = 0; i < a->events->size(); ++i) {
        const auto& ea = (*a->events)[i];
        const auto& eb = (*b->events)[i];
        if (std::memcmp(&ea, &eb, sizeof ea) != 0)
            fail(std::string(where) + ": event[" + std::to_string(i) +
                 "] mismatch old=(k=" + std::to_string(ea.kind) + ",id=" + std::to_string(ea.id) +
                 ",pc=" + std::to_string(ea.pc) + ",aux=" + std::to_string(ea.aux) +
                 ") new=(k=" + std::to_string(eb.kind) + ",id=" + std::to_string(eb.id) +
                 ",pc=" + std::to_string(eb.pc) + ",aux=" + std::to_string(eb.aux) + ")");
    }

    if (std::memcmp(a->cpu, b->cpu, sizeof(ArmCpuState)) != 0)
        fail(std::string(where) + ": g_cpu mismatch (R15 old=" +
             std::to_string(a->cpu->R[15]) + " new=" + std::to_string(b->cpu->R[15]) +
             " cpsr old=" + std::to_string(a->cpu->cpsr) + " new=" + std::to_string(b->cpu->cpsr) + ")");
    if (*a->nds_active != *b->nds_active) fail(std::string(where) + ": g_nds_active mismatch");
    if (a->unwinding() != b->unwinding()) fail(std::string(where) + ": g_unwinding mismatch");
    if (*a->nds_terminal != *b->nds_terminal) fail(std::string(where) + ": g_nds_terminal mismatch");
    const char* ha = *a->nds_halt_reason;
    const char* hb = *b->nds_halt_reason;
    if ((ha == nullptr) != (hb == nullptr) || (ha && std::strcmp(ha, hb) != 0))
        fail(std::string(where) + ": g_nds_halt_reason mismatch");
    if (*a->yield_poll_hint != *b->yield_poll_hint)
        fail(std::string(where) + ": g_yield_poll_hint mismatch old=" +
             std::to_string(*a->yield_poll_hint) + " new=" + std::to_string(*b->yield_poll_hint));
    if (*a->lb_stop != *b->lb_stop)
        fail(std::string(where) + ": g_lb_stop mismatch old=" +
             std::to_string(*a->lb_stop) + " new=" + std::to_string(*b->lb_stop));

    const uint32_t da = a->call_depth(), db = b->call_depth();
    if (da != db || (da && std::memcmp(a->call_data(), b->call_data(), da * sizeof(uint32_t)) != 0))
        fail(std::string(where) + ": CRS mismatch old_d=" + std::to_string(da) +
             " new_d=" + std::to_string(db));

    // Trace ring exact comparison.
    RuntimeTraceEntry ta[64], tb[64];
    const uint32_t na = a->trace_copy(ta, 64), nb = b->trace_copy(tb, 64);
    if (na != nb || (na && std::memcmp(ta, tb, na * sizeof(RuntimeTraceEntry)) != 0))
        fail(std::string(where) + ": trace ring mismatch old_n=" + std::to_string(na) +
             " new_n=" + std::to_string(nb));

    // Dispatch statistics comparison for both CPUs.
    for (int cpu = 0; cpu < 2; ++cpu) {
        const auto& sa = a->stats[cpu];
        const auto& sb = b->stats[cpu];
        #define CMP_STAT(field) if (sa.field != sb.field) \
            fail(std::string(where) + ": stats[" + std::to_string(cpu) + "]." #field \
                 " old=" + std::to_string(sa.field) + " new=" + std::to_string(sb.field))
        CMP_STAT(resume_dispatch);
        CMP_STAT(dispatch_total);
        CMP_STAT(dispatch_slice_yield);
        CMP_STAT(dispatch_exchange);
        CMP_STAT(literal_branch);
        CMP_STAT(literal_call);
        CMP_STAT(literal_fallthrough);
        CMP_STAT(exception_dispatch);
        CMP_STAT(crs_push);
        CMP_STAT(crs_hit);
        CMP_STAT(crs_miss);
        CMP_STAT(crs_scan_iters);
        CMP_STAT(cache_absent_itcm_pc);
        if (exact_cache) {
            CMP_STAT(cache_hit);
            CMP_STAT(cache_hit_absent);
            CMP_STAT(cache_slow_lookup);
            CMP_STAT(cache_absent_itcm);
        }
        #undef CMP_STAT
        const uint64_t tot_a = sa.cache_hit + sa.cache_hit_absent + sa.cache_slow_lookup;
        const uint64_t tot_b = sb.cache_hit + sb.cache_hit_absent + sb.cache_slow_lookup;
        if (tot_a != tot_b)
            fail(std::string(where) + ": cache conservation mismatch cpu=" + std::to_string(cpu) +
                 " old=" + std::to_string(tot_a) + " new=" + std::to_string(tot_b));
    }
}

void both_reset(HarnessApi* a, HarnessApi* b, bool fast_gen = true) {
    a->on_static = b->on_static = nullptr;
    a->on_tier3 = b->on_tier3 = nullptr;
    a->reset_all(fast_gen);
    b->reset_all(fast_gen);
}

// ── Targeted edge-case suite ──────────────────────────────────────────

struct TailState {
    uint32_t remaining;
    uint32_t target_a;
    uint32_t target_b;
    uintptr_t first_sp;
    uintptr_t last_sp;
    bool toggle_trace_at_half;
    bool yield_at_end;
};

void tail_cb(HarnessApi* h, const FuncSpec* sp, uintptr_t host_sp) {
    auto* st = static_cast<TailState*>(h->user);
    if (!st->first_sp) st->first_sp = host_sp;
    st->last_sp = host_sp;
    if (st->remaining == 0u) return;
    --st->remaining;
    if (st->toggle_trace_at_half && st->remaining == 5u) h->set_deep_trace(1u);
    if (st->yield_at_end && st->remaining == 1u) *h->runtime_cycles = *h->cycle_cap;
    const uint32_t next_id = (sp->id == st->target_a) ? st->target_b : st->target_a;
    h->dispatch_fallthrough(h->funcs[next_id].pc);
}

struct NestedWriteState {
    uint32_t caller_id;
    uint32_t callee_id;
    uint32_t write_offset;
    bool clear_hint_in_callee;
    bool self_invalidate_before_call;
    int stage;
};

void nested_write_cb(HarnessApi* h, const FuncSpec* sp, uintptr_t) {
    auto* st = static_cast<NestedWriteState*>(h->user);
    if (st->stage == 0 && sp->id == st->caller_id) {
        st->stage = 1;
        if (st->self_invalidate_before_call) {
            h->write_code(sp->val_addr + st->write_offset, 4u, 0xEEu, true, true);
        }
        const FuncSpec& c = h->funcs[st->callee_id];
        set_thumb(h, c.thumb);
        h->dispatch_call(c.pc);
        // Back in caller: observe active_static_code_changed() via runtime_should_yield()!
        const bool y = h->should_yield_fast();
        h->events->push_back({4u, uint8_t(*h->nds_active), 0u, uint8_t(y ? 1u : 0u), sp->id, sp->pc});
    } else if (st->stage == 1 && sp->id == st->callee_id) {
        st->stage = 2;
        if (st->clear_hint_in_callee) {
            // Clear g_yield_poll_hint while callee's own guard is valid!
            (void)h->should_yield_fn();
        } else {
            const FuncSpec& caller = h->funcs[st->caller_id];
            h->write_code(caller.val_addr + st->write_offset, 4u, 0xDDu, true, true);
        }
    }
}

void nested_tail_pending_cb(HarnessApi* h, const FuncSpec* sp, uintptr_t) {
    int* st = static_cast<int*>(h->user);
    if (*st == 0) {
        *st = 1;
        // Schedule tail to func 2, then make a nested call to func 1 BEFORE returning!
        h->dispatch_fallthrough(h->funcs[2].pc);
        h->dispatch_call(h->funcs[0].pc);
    }
}

void tier3_fallthrough_cb(HarnessApi* h, uint32_t) {
    // Calling literal_fallthrough from inside tier3_run must NOT trigger after tier3 returns.
    h->dispatch_fallthrough(h->funcs[0].pc);
}

void run_targeted_suite(HarnessApi* old_h, HarnessApi* new_h) {
    // 1. Slice boundary tests: cap=0 (never yield), cycles=cap-1, cycles=cap, cycles>cap.
    both_reset(old_h, new_h);
    auto run_both = [&](auto fn, const char* tag, bool exact_cache = false) {
        fn(old_h);
        fn(new_h);
        compare_state(old_h, new_h, tag, exact_cache);
    };
    run_both([](HarnessApi* h) {
        h->set_cycle_cap(0ull);
        *h->runtime_cycles = ~0ull;
        h->dispatch(h->funcs[0].pc);
    }, "slice_cap_zero");
    run_both([](HarnessApi* h) {
        h->set_cycle_cap(500ull);
        *h->runtime_cycles = 499ull;
        h->dispatch(h->funcs[0].pc);
        *h->runtime_cycles = 500ull;
        h->dispatch(h->funcs[0].pc);
        h->clear_unwinding();
        *h->runtime_cycles = 501ull;
        h->dispatch(h->funcs[0].pc);
    }, "slice_boundaries");

    // 2. 2-way conflict check: OLD's 1-way colliding pair MUST NOT thrash in NEW!
    both_reset(old_h, new_h);
    {
        const uint32_t pc_a = old_h->funcs[old_h->old_collide[0]].pc;
        const uint32_t pc_b = old_h->funcs[old_h->old_collide[1]].pc;
        for (int i = 0; i < 500; ++i) {
            old_h->dispatch(pc_a); old_h->dispatch(pc_b);
            new_h->dispatch(pc_a); new_h->dispatch(pc_b);
        }
        compare_state(old_h, new_h, "old_1way_collide");
        check(new_h->stats[0].cache_slow_lookup == 2u,
              "2-way cache should not thrash on old 1-way colliding pair (got slow=" +
              std::to_string(new_h->stats[0].cache_slow_lookup) + ")");
        check(new_h->stats[0].cache_hit == 998u,
              "expected 998 hits on old colliding pair (got hit=" +
              std::to_string(new_h->stats[0].cache_hit) + " absent=" +
              std::to_string(new_h->stats[0].cache_hit_absent) + " slow=" +
              std::to_string(new_h->stats[0].cache_slow_lookup) + " total=" +
              std::to_string(new_h->stats[0].dispatch_total) + " old_hit=" +
              std::to_string(old_h->stats[0].cache_hit) + " old_slow=" +
              std::to_string(old_h->stats[0].cache_slow_lookup) + ")");
    }

    // 3. 2-way same-set check in NEW: 2 PCs in the EXACT same NEW set must hit with 0 thrashing,
    //    both taking the inline fast path (identical host stack depth) and hitting under trace!
    both_reset(old_h, new_h);
    {
        const uint32_t pc0 = new_h->funcs[new_h->new_same_set[0]].pc;
        const uint32_t pc1 = new_h->funcs[new_h->new_same_set[1]].pc;
        const uint32_t pc2 = new_h->funcs[new_h->new_same_set[2]].pc;
        for (int i = 0; i < 200; ++i) {
            old_h->dispatch(pc0); old_h->dispatch(pc1);
            new_h->dispatch(pc0); new_h->dispatch(pc1);
        }
        compare_state(old_h, new_h, "new_2way_same_set");
        check(new_h->stats[0].cache_slow_lookup == 2u,
              "2-way same-set lookup failed (got slow=" +
              std::to_string(new_h->stats[0].cache_slow_lookup) + ")");
        // Verify way 0 and way 1 BOTH take the inline fast path (same host SP, no slow frame).
        struct SpRec { uintptr_t sp[2]; int n; };
        SpRec rec{{0, 0}, 0};
        new_h->on_static = [](HarnessApi* h, const FuncSpec*, uintptr_t sp) {
            auto* r = static_cast<SpRec*>(h->user);
            if (r->n < 2) r->sp[r->n++] = sp;
        };
        new_h->user = &rec;
        new_h->dispatch(pc0);  // ways[1]
        new_h->dispatch(pc1);  // ways[0]
        new_h->on_static = nullptr;
        check(rec.n == 2 && rec.sp[0] == rec.sp[1],
              "way 1 did not take the inline fast path (sp0=" + std::to_string(rec.sp[0]) +
              " sp1=" + std::to_string(rec.sp[1]) + ")");
        // Also verify lookup_static_cached's way 1 check (deep trace bypasses inline fast path).
        old_h->dispatch(pc0); old_h->dispatch(pc1);  // keep old_h synced with above 2 calls
        const uint64_t slow_before_tr = new_h->stats[0].cache_slow_lookup;
        run_both([&](HarnessApi* h) {
            h->set_deep_trace(1u);
            h->dispatch(pc0); h->dispatch(pc1);
            h->dispatch(pc0); h->dispatch(pc1);
            h->set_deep_trace(0u);
        }, "new_2way_same_set_trace");
        check(new_h->stats[0].cache_slow_lookup == slow_before_tr,
              "lookup_static_cached way 1 missed under deep trace");
        // 3rd PC in same set tests replacement.
        for (int i = 0; i < 20; ++i) {
            old_h->dispatch(pc0); old_h->dispatch(pc1); old_h->dispatch(pc2);
            new_h->dispatch(pc0); new_h->dispatch(pc1); new_h->dispatch(pc2);
        }
        compare_state(old_h, new_h, "new_3way_evict");
    }

    // 4. Eviction cleanliness on !lb_u (evict_cache_way(set, 0)):
    // Put Q in ways[1], P (evict_set[0]) in ways[0], invalidate P so !lb_u evicts ways[0],
    // then fill R -> Q must remain cached in ways[1]!
    both_reset(old_h, new_h);
    {
        const uint32_t id_p = new_h->evict_set[0];
        const uint32_t pc_p = new_h->funcs[id_p].pc;
        const uint32_t pc_q = new_h->funcs[new_h->evict_set[1]].pc;
        const uint32_t pc_r = new_h->funcs[new_h->evict_set[2]].pc;
        run_both([&](HarnessApi* h) {
            h->dispatch(pc_q);  // ways[0]=Q
            h->dispatch(pc_p);  // ways[0]=P, ways[1]=Q
            // Modify P's RAM so neither Bank 0 nor Bank 1 matches -> union spans 3 pages -> !lb_u -> evict way 0.
            h->write_code(pc_p, 8u, 0xCCu, true, true);
            h->dispatch(pc_p);  // Tier-3 + evicts ways[0], shifting Q -> ways[0], ways[1]=empty
            h->dispatch(pc_r);  // ways[0]=R, ways[1]=Q
        }, "evict_prep");
        const uint64_t slow_before = new_h->stats[0].cache_slow_lookup;
        run_both([&](HarnessApi* h) {
            h->dispatch(pc_q);  // MUST HIT ways[1]!
        }, "evict_way0_keeps_q");
        check(new_h->stats[0].cache_slow_lookup == slow_before,
              "evict_cache_way(0) failed to keep live way 1 entry cached");
    }

    // 5. Same-PC ARM vs Thumb discrimination + immutable pc=0 ARM/Thumb + BIOS ARM/Thumb.
    both_reset(old_h, new_h);
    run_both([](HarnessApi* h) {
        // Warm pc=0 while empty, then with another entry in ways[0], both ARM and Thumb.
        for (int rep = 0; rep < 3; ++rep) {
            set_thumb(h, 0); h->dispatch(0x00000000u);
            set_thumb(h, 1); h->dispatch(0x00000000u);
            set_thumb(h, 0); h->dispatch(0x02005000u);
            set_thumb(h, 1); h->dispatch(0x02005000u);
            h->dispatch_exchange(0x02005001u);
            h->dispatch_exchange(0x02005000u);
            h->dispatch_exchange(0xFFFF0101u);
            h->dispatch_exchange(0xFFFF0100u);
        }
    }, "arm_thumb_and_pc0", true);

    // 6. Code writes to page 0 AND page 1 of:
    //    - 1-page Main RAM (0)
    //    - 2-page Main RAM (4)
    //    - 1-page ITCM (9)
    //    - 2-page ITCM (10)
    //    - 1-page WRAM (11)
    //    - 2-page WRAM (12)
    //    - MainRAM->WRAM straddler (13)
    const uint32_t code_ids[] = {0u, 4u, 9u, 10u, 11u, 12u, 13u};
    for (uint32_t id : code_ids) {
        both_reset(old_h, new_h);
        const FuncSpec sp = old_h->funcs[id];
        const bool two_page = sp.val_size > 128u;
        // Write page 0 while cached -> must NEVER run old translation!
        run_both([&](HarnessApi* h) {
            set_thumb(h, sp.thumb);
            h->dispatch(sp.pc);  // fill
            h->dispatch(sp.pc);  // hit
            h->write_code(sp.val_addr, 4u, 0xFEu, true, true);
            h->dispatch(sp.pc);  // MUST go to Tier-3, never run old thunk!
            h->restore_func(id, false, true);
            h->dispatch(sp.pc);  // back to static!
        }, "code_write_page0");
        if (two_page) {
            run_both([&](HarnessApi* h) {
                set_thumb(h, sp.thumb);
                h->dispatch(sp.pc);  // hit
                h->write_code(sp.val_addr + sp.val_size - 4u, 4u, 0xFDu, true, true);
                h->dispatch(sp.pc);  // page 1 modified -> MUST go to Tier-3!
                h->restore_func(id, false, true);
                h->dispatch(sp.pc);  // back to static!
            }, "code_write_page1");
        }
    }

    // 7. Nested call writing to caller's page 0 and page 1 (Main RAM caller, ITCM caller,
    //    WRAM caller; callee = Main RAM, Immutable, SlowPages), PLUS already-invalidated caller
    //    re-arming g_yield_poll_hint after callee clears it!
    struct NestedCase { uint32_t caller; uint32_t callee; uint32_t off; bool already_inv; const char* name; };
    const NestedCase ncases[] = {
        {4u, 0u, 0u, false, "nested_main_p0_via_main"},
        {4u, 0u, 240u, false, "nested_main_p1_via_main"},
        {4u, 14u, 240u, false, "nested_main_p1_via_imm"},
        {10u, 0u, 0u, false, "nested_itcm_p0_via_main"},
        {10u, 0u, 240u, false, "nested_itcm_p1_via_main"},
        {12u, 11u, 240u, false, "nested_wram_p1_via_wram"},
        {4u, 0u, 0u, true, "nested_already_invalid_rearm"},
        {10u, 0u, 0u, true, "nested_slow_already_invalid_rearm"},
    };
    for (const auto& nc : ncases) {
        both_reset(old_h, new_h);
        NestedWriteState s_old{nc.caller, nc.callee, nc.off, nc.already_inv, nc.already_inv, 0};
        NestedWriteState s_new = s_old;
        old_h->on_static = new_h->on_static = nested_write_cb;
        old_h->user = &s_old;
        new_h->user = &s_new;
        run_both([&](HarnessApi* h) {
            // Warm both caller and callee first so fast path is taken!
            s_old.stage = s_new.stage = 99;
            set_thumb(h, h->funcs[nc.caller].thumb); h->dispatch(h->funcs[nc.caller].pc);
            set_thumb(h, h->funcs[nc.callee].thumb); h->dispatch(h->funcs[nc.callee].pc);
            static_cast<NestedWriteState*>(h->user)->stage = 0;
            // Clear yield hint before entering caller so fast-poll path really tests request_yield_poll!
            (void)h->should_yield_fn();
            set_thumb(h, h->funcs[nc.caller].thumb);
            h->dispatch(h->funcs[nc.caller].pc);
        }, nc.name);
        // Verify caller actually observed yield=1!
        check(!new_h->events->empty() && new_h->events->back().kind == 4u &&
              new_h->events->back().aux == 1u,
              std::string(nc.name) + ": caller did not observe active_static_code_changed!");
    }

    // 8. Self-modifying code inside active function (direct runtime_note_code_write test).
    both_reset(old_h, new_h);
    {
        auto self_mod = [](HarnessApi* h, const FuncSpec* sp, uintptr_t) {
            (void)h->should_yield_fn();  // clear hint
            h->write_code(sp->val_addr, 4u, 0xABu, true, true);
            const bool y = h->should_yield_fast();
            h->events->push_back({4u, 0u, 0u, uint8_t(y ? 1u : 0u), sp->id, sp->pc});
        };
        old_h->on_static = new_h->on_static = self_mod;
        run_both([](HarnessApi* h) {
            h->dispatch(h->funcs[0].pc);  // fill & self-modify
        }, "self_modify_direct");
        check(new_h->events->back().aux == 1u, "self_modify_direct failed to flag yield");
    }

    // 9. Tail fallthrough chain of 20,000 steps -> O(1) host stack delta + trace mid-chain + yield mid-chain.
    both_reset(old_h, new_h);
    {
        TailState t_old{20000u, 0u, 2u, 0u, 0u, false, false};
        TailState t_new = t_old;
        old_h->on_static = new_h->on_static = tail_cb;
        old_h->user = &t_old;
        new_h->user = &t_new;
        run_both([](HarnessApi* h) { h->dispatch(h->funcs[0].pc); }, "tail_chain_20000");
        const uintptr_t diff = (t_new.first_sp > t_new.last_sp)
                                   ? (t_new.first_sp - t_new.last_sp)
                                   : (t_new.last_sp - t_new.first_sp);
        check(diff < 4096u, "tail chain grew host stack! delta=" + std::to_string(diff));
    }
    // Tail chain with trace toggled ON mid-chain and slice yield at end.
    both_reset(old_h, new_h);
    {
        TailState t_old{12u, 0u, 2u, 0u, 0u, true, true};
        TailState t_new = t_old;
        old_h->on_static = new_h->on_static = tail_cb;
        old_h->user = &t_old;
        new_h->user = &t_new;
        run_both([](HarnessApi* h) { h->dispatch(h->funcs[0].pc); }, "tail_chain_trace_and_yield");
    }

    // 10. Fallthrough from outside dispatch, from ARM7, nested call with pending tail, and from Tier-3.
    both_reset(old_h, new_h);
    run_both([](HarnessApi* h) {
        h->dispatch_fallthrough(h->funcs[0].pc);  // outside dispatch
        *h->nds_active = NDS_ARM7;
        h->dispatch_fallthrough(h->funcs[37].pc); // ARM7 outside
        *h->nds_active = NDS_ARM9;
    }, "fallthrough_outside_and_arm7");
    both_reset(old_h, new_h);
    {
        int s_old = 0, s_new = 0;
        old_h->on_static = new_h->on_static = nested_tail_pending_cb;
        old_h->user = &s_old; new_h->user = &s_new;
        run_both([](HarnessApi* h) {
            // Warm func 0 & 2 first.
            *static_cast<int*>(h->user) = 99;
            h->dispatch(h->funcs[0].pc);
            h->dispatch(h->funcs[2].pc);
            *static_cast<int*>(h->user) = 0;
            h->dispatch(h->funcs[0].pc);
        }, "nested_call_while_tail_pending");
    }
    both_reset(old_h, new_h);
    {
        old_h->on_tier3 = new_h->on_tier3 = tier3_fallthrough_cb;
        run_both([](HarnessApi* h) {
            // Call dirty absent RAM -> Tier-3 -> calls literal_fallthrough -> must NOT run func 0 after return!
            h->dispatch(0x02081000u);
        }, "tier3_fallthrough_discard");
    }

    // 11. Multi-variant overlay switching (Bank 0 -> Bank 1 -> Tier-3 -> Bank 0) & >2-page entry.
    both_reset(old_h, new_h);
    run_both([](HarnessApi* h) {
        const uint32_t pc = h->funcs[19].pc;
        h->dispatch(pc);  // Bank 0
        h->dispatch(pc);  // Bank 0 hit
        h->restore_func(20u, false, true);  // switch RAM to Bank 1
        h->dispatch(pc);  // Bank 1
        h->dispatch(pc);  // Bank 1 hit
        h->write_code(pc, 8u, 0x99u, true, true);  // neither bank matches
        h->dispatch(pc);  // Tier-3 (caches union absent)
        h->dispatch(pc);  // Tier-3 (hits union absent)
        h->restore_func(19u, false, true);  // back to Bank 0
        h->dispatch(pc);  // Bank 0 again!
        // >2-page entry (func 18): rejected by both old and new.
        h->set_prov(h->funcs[18].val_addr, 64u, 1u);
        h->dispatch(h->funcs[18].pc);
    }, "overlays_and_3page");

    // 12. Absent ITCM stats, clean RAM reject + dispatch miss, discovery mode on absent BIOS,
    //     and g_busf_main.gen == nullptr fallback.
    both_reset(old_h, new_h);
    run_both([](HarnessApi* h) {
        h->dispatch(0x01FF9000u);  // absent dirty ITCM (slow fill)
        h->dispatch(0x01FF9000u);  // absent dirty ITCM (cache_hit_absent + cache_absent_itcm!)
        h->dispatch(0x01FF9000u);
        // Discovery mode on absent static BIOS PC.
        *h->discover_misses = true;
        h->dispatch(0xFFFF0800u);
        h->dispatch(0xFFFF0800u);
        *h->discover_misses = false;
        // Clean absent Main RAM -> clean_ram_reject + runtime_dispatch_miss (sets g_nds_terminal).
        h->dispatch(0x02080000u);
    }, "absent_itcm_discovery_miss", true);

    both_reset(old_h, new_h, /*with_fast_main_gen=*/false);
    run_both([](HarnessApi* h) {
        h->dispatch(h->funcs[0].pc);
        h->dispatch(h->funcs[0].pc);
        h->write_code(h->funcs[0].val_addr, 4u, 0x77u, true, true);
        h->dispatch(h->funcs[0].pc);
    }, "null_main_gen_fallback", true);

    // 13. Call-return stack: push, top-of-stack hit (trace=0 and trace=1), deep hit,
    //     wrong thumb bit, miss, cancel, restore, overflow.
    both_reset(old_h, new_h);
    run_both([](HarnessApi* h) {
        for (uint32_t tr = 0; tr < 2u; ++tr) {
            h->set_deep_trace(tr);
            set_thumb(h, 0);
            h->call_push(0x02001000u);
            h->call_push(0x02002000u);
            set_thumb(h, 1);
            h->call_push(0x02003002u);
            // Wrong thumb bit on top -> miss!
            set_thumb(h, 0);
            int r0 = h->call_should_return(0x02003002u);
            h->events->push_back({5u, 0u, 0u, uint8_t(r0), 0u, 0x02003002u});
            // Correct top hit!
            set_thumb(h, 1);
            int r1 = h->call_should_return(0x02003002u);
            h->events->push_back({5u, 0u, 1u, uint8_t(r1), 1u, 0x02003002u});
            // Deep hit (skips 0x02002000 to match 0x02001000)!
            set_thumb(h, 0);
            int r2 = h->call_should_return(0x02001000u);
            h->events->push_back({5u, 0u, 0u, uint8_t(r2), 2u, 0x02001000u});
            // Empty stack miss.
            int r3 = h->call_should_return(0x02001000u);
            h->events->push_back({5u, 0u, 0u, uint8_t(r3), 3u, 0x02001000u});
            // Cancel return.
            h->call_push(0x02004000u);
            h->call_cancel(0x02004000u);
            int r4 = h->call_should_return(0x02004000u);
            h->events->push_back({5u, 0u, 0u, uint8_t(r4), 4u, 0x02004000u});
        }
    }, "crs_all_cases", true);

    // 14. ARM7 deep trace + normal dispatch + ARM7 fallthrough inside dispatch.
    both_reset(old_h, new_h);
    {
        auto arm7_fall_cb = [](HarnessApi* h, const FuncSpec* sp, uintptr_t) {
            int* cnt = static_cast<int*>(h->user);
            if (*cnt > 0) {
                --(*cnt);
                h->dispatch_fallthrough(h->funcs[38].pc);
            }
            (void)sp;
        };
        int c_old = 2, c_new = 2;
        old_h->on_static = new_h->on_static = arm7_fall_cb;
        old_h->user = &c_old; new_h->user = &c_new;
        run_both([](HarnessApi* h) {
            *h->nds_active = NDS_ARM7;
            h->set_deep_trace(1u);
            h->dispatch(h->funcs[37].pc);
            h->set_deep_trace(0u);
            h->dispatch(h->funcs[37].pc);
            h->dispatch(h->funcs[39].pc);
            h->dispatch(h->funcs[41].pc);
            h->dispatch_exchange(h->funcs[42].pc | 1u);
        }, "arm7_all_modes", true);
    }

    // 15. Nested deep-trace toggle and nested CPU switch while g_tail_state == 0 (inside ARM9).
    both_reset(old_h, new_h);
    {
        auto nested_gate_cb = [](HarnessApi* h, const FuncSpec* sp, uintptr_t) {
            int* stage = static_cast<int*>(h->user);
            if (*stage == 0 && sp->id == 0u) {
                *stage = 1;
                // Trace turned ON mid-ARM9 (g_tail_state == 0): nested dispatch MUST record trace!
                h->set_deep_trace(1u);
                h->dispatch_call(h->funcs[2].pc);
                h->set_deep_trace(0u);
                // CPU switched to ARM7 mid-ARM9 (g_tail_state == 0): MUST dispatch on ARM7!
                *h->nds_active = NDS_ARM7;
                h->dispatch(h->funcs[37].pc);
                *h->nds_active = NDS_ARM9;
            }
        };
        int s_old = 0, s_new = 0;
        old_h->on_static = new_h->on_static = nested_gate_cb;
        old_h->user = &s_old; new_h->user = &s_new;
        run_both([](HarnessApi* h) {
            // Warm func 0 & 2 first, then run with g_tail_state == 0 inside func 0.
            *static_cast<int*>(h->user) = 99;
            h->dispatch(h->funcs[0].pc);
            h->dispatch(h->funcs[2].pc);
            *static_cast<int*>(h->user) = 0;
            h->dispatch(h->funcs[0].pc);
        }, "nested_trace_and_cpu_gates", true);
    }
}

// ── Randomized lockstep fuzzer ────────────────────────────────────────

struct FuzzCtx {
    uint64_t rng;
    int depth;
    int tail_budget;
    uint32_t stack_ids[8];
    uint64_t ops_done;
};

inline uint32_t next_u32(uint64_t& s) {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return static_cast<uint32_t>(s);
}

uint32_t pick_target(HarnessApi* h, uint64_t& rng, uint8_t& out_thumb) {
    const uint32_t r = next_u32(rng);
    const int cpu = *h->nds_active;
    if (cpu == NDS_ARM7) {
        const uint32_t id = 37u + (r % 6u);
        out_thumb = h->funcs[id].thumb;
        return h->funcs[id].pc;
    }
    const uint32_t bucket = r & 31u;
    if (bucket < 27u) {
        const uint32_t id = (r >> 5u) % 37u;
        out_thumb = h->funcs[id].thumb;
        return h->funcs[id].pc;
    }
    if (bucket == 27u) { out_thumb = 0; return 0x01FF9000u; }  // absent dirty ITCM
    if (bucket == 28u) { out_thumb = 0; return 0x02081000u; }  // absent dirty Main RAM
    if ((r & 4095u) == 29u) { out_thumb = 0; return 0x02080000u; }  // rare clean-RAM miss
    if ((r & 4095u) == 30u) { out_thumb = 0; return 0xFFFF0800u; }  // rare BIOS discovery/miss
    // Wrong-mode lookup on an existing ARM9 PC (dirty RAM -> Tier-3).
    const uint32_t id = (r >> 5u) % 13u;
    out_thumb = h->funcs[id].thumb ^ 1u;
    return h->funcs[id].pc;
}

void fuzz_static_cb(HarnessApi* h, const FuncSpec* sp, uintptr_t) {
    auto* f = static_cast<FuzzCtx*>(h->user);
    ++f->ops_done;
    if (f->depth < 8) f->stack_ids[f->depth] = sp->id;
    const uint32_t r = next_u32(f->rng);

    // Advance guest cycles occasionally to exercise mid-tree slice stops.
    if ((r & 7u) == 0u) *h->runtime_cycles += 10u;

    // Occasional code write to self, caller, or overlay.
    if ((r & 63u) == 1u) {
        const uint32_t who = (f->depth > 0 && ((r >> 6u) & 1u))
                                 ? f->stack_ids[f->depth - 1]
                                 : sp->id;
        const FuncSpec& w = h->funcs[who];
        if (w.has_val) {
            const uint32_t off = ((r >> 7u) & 1u) ? (w.val_size - 4u) : 0u;
            if ((r >> 8u) & 1u) {
                h->write_code(w.val_addr + off, 4u, uint8_t(0xA0u + (r & 0xFu)), true, true);
            } else {
                h->restore_func(who, false, true);
            }
        }
    }

    // Check yield flag occasionally (observes active_static_code_changed()).
    if ((r & 15u) == 2u) {
        const bool y = h->should_yield_fast();
        h->events->push_back({4u, uint8_t(*h->nds_active), 0u, uint8_t(y ? 1u : 0u), sp->id, sp->pc});
        if (y) return;
    }

    // Choose nested action: call, tail fallthrough, branch, or return.
    if (f->depth < 5 && !*h->nds_terminal && !h->unwinding()) {
        const uint32_t act = (r >> 12u) & 15u;
        if (act < 6u) {
            // Regular call with CRS push + return check.
            uint8_t nt = 0;
            const uint32_t target = pick_target(h, f->rng, nt);
            const uint32_t saved_cpsr = h->cpu->cpsr;
            const uint32_t cur_t = (saved_cpsr & CPSR_T_BIT) ? 1u : 0u;
            const uint32_t ret_pc = sp->pc + (cur_t ? 2u : 4u);
            h->call_push(ret_pc);
            ++f->depth;
            if ((act & 1u) || nt != cur_t) {
                h->dispatch_exchange(target | nt);
            } else {
                h->dispatch_call(target);
            }
            --f->depth;
            h->cpu->cpsr = saved_cpsr;
            if (!*h->nds_terminal && !h->unwinding()) {
                // Usually return to top, occasionally test wrong PC/mode or cancel.
                const uint32_t rm = (r >> 16u) & 15u;
                if (rm < 12u) {
                    int ret = h->call_should_return(ret_pc);
                    h->events->push_back({5u, uint8_t(*h->nds_active), uint8_t(cur_t),
                                          uint8_t(ret), sp->id, ret_pc});
                } else if (rm == 12u) {
                    h->call_cancel(ret_pc);
                } else {
                    int ret = h->call_should_return(ret_pc + 4u);
                    h->events->push_back({5u, uint8_t(*h->nds_active), uint8_t(cur_t),
                                          uint8_t(ret), sp->id, ret_pc + 4u});
                }
            }
        } else if (act < 9u && f->tail_budget > 0) {
            // Tail fallthrough!
            --f->tail_budget;
            uint8_t nt = 0;
            const uint32_t target = pick_target(h, f->rng, nt);
            set_thumb(h, nt);
            h->dispatch_fallthrough(target);
            return;
        } else if (act == 9u) {
            // Literal branch.
            uint8_t nt = 0;
            const uint32_t target = pick_target(h, f->rng, nt);
            set_thumb(h, nt);
            ++f->depth;
            h->dispatch_branch(target);
            --f->depth;
        }
    }
}

void fuzz_tier3_cb(HarnessApi* h, uint32_t) {
    auto* f = static_cast<FuzzCtx*>(h->user);
    ++f->ops_done;
    const uint32_t r = next_u32(f->rng);
    // Occasionally restore a modified overlay or fire a fallthrough inside Tier-3.
    if ((r & 31u) == 0u) h->restore_func(19u + (r & 1u), false, true);
    else if ((r & 63u) == 1u) h->dispatch_fallthrough(h->funcs[0].pc);
}

uint64_t run_fuzz(HarnessApi* old_h, HarnessApi* new_h, uint64_t target_ops) {
    both_reset(old_h, new_h);
    FuzzCtx fa{}, fb{};
    old_h->on_static = new_h->on_static = fuzz_static_cb;
    old_h->on_tier3 = new_h->on_tier3 = fuzz_tier3_cb;
    old_h->user = &fa;
    new_h->user = &fb;

    uint64_t master = 0x5EED20261230ULL;
    uint64_t total_ops = 0;
    uint64_t steps = 0;

    while (total_ops < target_ops) {
        ++steps;
        const uint32_t r = next_u32(master);

        // Occasional mode / slice / trace / discovery / CPU / bank switches.
        const NdsCpu next_cpu = ((r & 7u) == 0u) ? NDS_ARM7 : NDS_ARM9;
        const uint32_t trace_on = ((r & 31u) == 0u) ? 1u : 0u;
        const bool disc_on = ((r & 63u) == 0u);
        const uint64_t cap = ((r & 15u) == 0u) ? 0ull
                           : (((r & 7u) == 1u) ? 20ull : 200ull);
        const bool restore_some = ((r & 15u) == 3u);
        const uint32_t restore_id = (r >> 8u) % 37u;
        const bool flush_banks = ((r & 16383u) == 77u);

        const uint64_t step_seed = (uint64_t(next_u32(master)) << 32u) | next_u32(master);
        uint64_t target_seed = step_seed ^ 0x9E3779B97F4A7C15ULL;

        auto setup_and_run = [&](HarnessApi* h, FuzzCtx* fc) {
            h->events->clear();
            if (*h->nds_terminal) {
                // Clear terminal halt via slice_begin (real scheduler reset path).
                h->slice_begin(cap);
            } else {
                h->clear_unwinding();
                h->set_cycle_cap(cap);
            }
            *h->runtime_cycles = 0;
            *h->nds_active = next_cpu;
            h->set_deep_trace(trace_on);
            *h->discover_misses = disc_on;
            if (restore_some) h->restore_func(restore_id, false, false);
            if (flush_banks) h->re_register_banks();
            if (h->call_depth() > 64u) h->call_restore(nullptr, 0u);

            uint64_t ts = target_seed;
            uint8_t nt = 0;
            const uint32_t target = pick_target(h, ts, nt);
            set_thumb(h, nt);
            fc->rng = step_seed;
            fc->depth = 0;
            fc->tail_budget = 6;
            fc->ops_done = 0;

            const uint32_t entry_kind = (r >> 20u) & 3u;
            if (entry_kind == 0u) h->dispatch(target);
            else if (entry_kind == 1u) h->dispatch_exchange(target | nt);
            else if (entry_kind == 2u) h->dispatch_call(target);
            else h->dispatch_fallthrough(target);
            ++fc->ops_done;
        };

        setup_and_run(old_h, &fa);
        setup_and_run(new_h, &fb);
        if (fa.ops_done != fb.ops_done)
            fail("fuzz step " + std::to_string(steps) + ": ops_done mismatch");
        total_ops += fa.ops_done;
        compare_state(old_h, new_h, "fuzz");
    }
    return total_ops;
}

HarnessApi* load_lib(const char* path) {
    void* h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) fail(std::string("dlopen failed for ") + path + ": " + dlerror());
    auto fn = reinterpret_cast<HarnessApi* (*)()>(dlsym(h, "harness_api"));
    if (!fn) fail(std::string("dlsym(harness_api) failed for ") + path);
    return fn();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "Usage: %s <libold.so> <libnew.so> <fuzz_ops>\n", argv[0]);
        return 2;
    }
    // Keep our own output fd and silence [dispatch-miss] / [static-discovery] spam on stderr.
    const int saved_out = dup(STDOUT_FILENO);
    g_out = fdopen(saved_out, "w");
    const int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) { dup2(devnull, STDERR_FILENO); close(devnull); }

    HarnessApi* old_h = load_lib(argv[1]);
    HarnessApi* new_h = load_lib(argv[2]);
    const uint64_t fuzz_ops = std::strtoull(argv[3], nullptr, 10);

    run_targeted_suite(old_h, new_h);
    const uint64_t done = run_fuzz(old_h, new_h, fuzz_ops);

    std::fprintf(g_out,
        "OK: targeted=15 fuzz_ops=%llu arm9_dispatch=%llu arm9_hit=%llu arm9_slow=%llu "
        "arm7_dispatch=%llu crs_hit=%llu crs_miss=%llu\n",
        (unsigned long long)done,
        (unsigned long long)new_h->stats[0].dispatch_total,
        (unsigned long long)new_h->stats[0].cache_hit,
        (unsigned long long)new_h->stats[0].cache_slow_lookup,
        (unsigned long long)new_h->stats[1].dispatch_total,
        (unsigned long long)(new_h->stats[0].crs_hit + new_h->stats[1].crs_hit),
        (unsigned long long)(new_h->stats[0].crs_miss + new_h->stats[1].crs_miss));
    std::fflush(g_out);
    return 0;
}
"""


# Single-check mutations on the patched runner/src/runtime_arm.cpp.
# Removing any single check must turn the lockstep test red.
MUTATIONS = {
    "nds_active_gate": (
        "static_cast<uint32_t>(g_nds_active) |\n                          g_runtime_deep_trace | g_tail_state",
        "0u |\n                          g_runtime_deep_trace | g_tail_state",
    ),
    "tail_loop_trace_gate": (
        "(static_cast<uint32_t>(g_nds_active) | g_runtime_deep_trace) == 0u",
        "(static_cast<uint32_t>(g_nds_active) | 0u) == 0u",
    ),
    "trace_gate": (
        "g_runtime_deep_trace | g_tail_state",
        "0u | g_tail_state",
    ),
    "tail_state_gate": (
        "g_runtime_deep_trace | g_tail_state",
        "g_runtime_deep_trace | 0u",
    ),
    "slice_yield": (
        "if (__builtin_expect(g_cycle_cap - 1ull < g_runtime_cycles, 0))",
        "if (false)",
    ),
    "key_thumb_bit": (
        "    g_cpu.R[15] = pc;\n    const uint32_t key = pc | ((g_cpu.cpsr >> 5u) & 1u);",
        "    g_cpu.R[15] = pc;\n    const uint32_t key = pc;",
    ),
    "key_match": (
        "if (__builtin_expect(s->key == key && s->fn != nullptr, 1))",
        "if (__builtin_expect(s->fn != nullptr, 1))",
    ),
    "fn_nonnull": (
        "if (__builtin_expect(s->key == key && s->fn != nullptr, 1))",
        "if (__builtin_expect(s->key == key, 1))",
    ),
    "kind_mainram": (
        "if (__builtin_expect(s->kind == kCacheMainRam, 1))",
        "if (true)",
    ),
    "main_gen0": (
        "return ((mg[i0] ^ g0) | (mg[i1] ^ g1)) != 0u;",
        "return (mg[i1] ^ g1) != 0u;",
    ),
    "main_gen1": (
        "return ((mg[i0] ^ g0) | (mg[i1] ^ g1)) != 0u;",
        "return (mg[i0] ^ g0) != 0u;",
    ),
    "slow_gen0": (
        "return bus_exec_page_generation(first_page) != g0 ||",
        "return false ||",
    ),
    "slow_gen1": (
        "(pages > 1u && bus_exec_page_generation(first_page + 0x1000u) != g1);",
        "false;",
    ),
    "restore_guard_fast": (
        "        fn();\n        g_static_guard = saved; check_guard(saved, true);",
        "        fn();\n        g_static_guard = saved;",
    ),
    "restore_guard_slow": (
        "        hit->fn();\n        g_static_guard = saved; check_guard(saved, true);",
        "        hit->fn();\n        g_static_guard = saved;",
    ),
    "restore_already_invalid": (
        "(on_restore && g->state == kGuardInvalidated)",
        "false",
    ),
    "note_code_write_guard": (
        "    check_guard(g_static_guard, false);",
        "    (void)0;",
    ),
    "tail_loop_trigger": (
        "if (dispatch_arm9_once(target_pc) && __builtin_expect(g_tail_state == 1u, 0))",
        "if (dispatch_arm9_once(target_pc) && false)",
    ),
    "fallthrough_gate": (
        "if (__builtin_expect((cpu | (g_tail_state >> 1u)) == 0u, 1))",
        "if (true)",
    ),
    "tail_clear_on_miss": (
        "    if (g_tail_state == 1u) g_tail_state = 0u;",
        "    (void)0;",
    ),
    "crs_key_check": (
        "if (__builtin_expect(d != 0u && g_crs[d - 1u] == key && !g_runtime_deep_trace, 1))",
        "if (__builtin_expect(d != 0u && !g_runtime_deep_trace, 1))",
    ),
    "crs_trace_check": (
        "if (__builtin_expect(d != 0u && g_crs[d - 1u] == key && !g_runtime_deep_trace, 1))",
        "if (__builtin_expect(d != 0u && g_crs[d - 1u] == key, 1))",
    ),
    "way1_lookup": (
        "if (__builtin_expect(s->key != key, 0)) s = &set.ways[1];",
        "(void)0;",
    ),
    "slow_way1_lookup": (
        "else if (set.ways[1].kind != kCacheEmpty && set.ways[1].key == key) way = 1;",
        "",
    ),
    "evict_way0": (
        "if (way == 0) { set.ways[0] = set.ways[1]; set.ways[1] = {}; }",
        "if (false) { set.ways[0] = set.ways[1]; set.ways[1] = {}; }",
    ),
}


def _cxx() -> list[str]:
    return shlex.split(os.environ.get("CXX", "clang++"))


def _inc_flags(tree: Path) -> list[str]:
    return [
        f"-I{tree / 'runner/src'}",
        f"-I{tree / 'recompiler/armv4t'}",
        f"-I{tree / 'recompiler/support'}",
    ]


def _compile(cmd: list[str]) -> None:
    done = subprocess.run(cmd, capture_output=True, text=True)
    if done.returncode:
        raise RuntimeError(f"Compile failed ({' '.join(cmd)}):\n{done.stdout}{done.stderr}")


def _check_anchor_refusal(release: Path, tmp: Path) -> None:
    bad = tmp / "bad_anchor"
    shutil.copytree(release, bad)
    stopflag.apply(bad)
    rt = bad / "runner/src/runtime_arm.cpp"
    text = rt.read_text(encoding="utf-8")
    broken = text.replace("struct TailDispatchState {", "struct MissingAnchor {", 1)
    assert broken != text
    rt.write_text(broken, encoding="utf-8")
    try:
        dispatch.apply(bad)
    except ValueError:
        pass
    else:
        raise AssertionError("dispatch.apply accepted a broken anchor")
    if rt.read_text(encoding="utf-8") != broken:
        raise AssertionError("dispatch.apply modified runtime_arm.cpp after failing an anchor")


def main() -> None:
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    flags = {a for a in sys.argv[1:] if a.startswith("--")}
    if len(args) != 1:
        sys.exit("Usage: test_dispatch.py <unpacked v0.4.32 runner source> [--without-patch]")
    release = Path(args[0])
    without_patch = "--without-patch" in flags

    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        _check_anchor_refusal(release, tmp)

        old_tree = tmp / "old"
        new_tree = tmp / "new"
        # Match build-linux.sh: fix_release.py replaces the 8 MiB stack-temp
        # zero-assignment in runtime_init with std::memset so Linux's 8 MiB
        # default thread stack does not overflow when calling runtime_init().
        for tree in (old_tree, new_tree):
            shutil.copytree(release, tree)
            rt = tree / "runner/src/runtime_arm.cpp"
            rt.write_text(
                rt.read_text(encoding="utf-8").replace(
                    "    g_dispatch_cache = {};\n",
                    "    std::memset(&g_dispatch_cache, 0, sizeof g_dispatch_cache);  /* LB_LINUX_FIX */\n",
                    1,
                ),
                encoding="utf-8",
            )
        stopflag.apply(old_tree)
        if without_patch:
            stopflag.apply(new_tree)
        else:
            assemble(new_tree)

        stubs_cpp = tmp / "stubs.cpp"
        driver_cpp = tmp / "driver.cpp"
        stubs_cpp.write_text(STUBS_CPP, encoding="utf-8")
        driver_cpp.write_text(DRIVER_CPP, encoding="utf-8")

        cxx = _cxx()
        stubs_o = tmp / "stubs.o"
        driver_bin = tmp / "driver"
        libold = tmp / "libold.so"
        libnew = tmp / "libnew.so"

        # Compile stubs.o and driver in parallel first.
        with ThreadPoolExecutor(2) as pool:
            f_stubs = pool.submit(_compile, cxx + [
                "-std=c++20", "-O2", "-fPIC", "-Wall", "-Wextra",
                *_inc_flags(new_tree), "-c", str(stubs_cpp), "-o", str(stubs_o),
            ])
            f_drv = pool.submit(_compile, cxx + [
                "-std=c++20", "-O2", "-Wall", "-Wextra",
                *_inc_flags(new_tree), str(driver_cpp), "-ldl", "-o", str(driver_bin),
            ])
            f_stubs.result()
            f_drv.result()

        def build_so(rt_cpp: Path, inc_tree: Path, out_so: Path, opt: str) -> None:
            _compile(cxx + [
                "-std=c++20", opt, "-fPIC", "-shared", "-Wl,-Bsymbolic",
                *_inc_flags(inc_tree), str(rt_cpp), str(stubs_o), "-o", str(out_so),
            ])

        with ThreadPoolExecutor(2) as pool:
            f_old = pool.submit(build_so, old_tree / "runner/src/runtime_arm.cpp",
                                old_tree, libold, "-O2")
            f_new = pool.submit(build_so, new_tree / "runner/src/runtime_arm.cpp",
                                new_tree, libnew, "-O2")
            f_old.result()
            f_new.result()

        # Run full lockstep test (targeted + 2,000,000 randomized operations).
        done = subprocess.run([str(driver_bin), str(libold), str(libnew), "2000000"],
                              cwd=tmp, capture_output=True, text=True)
        if done.returncode != 0:
            raise AssertionError(f"Lockstep test failed (rc={done.returncode}):\n"
                                 f"{done.stdout}{done.stderr}")
        print(done.stdout.strip(), flush=True)

        # Single-check mutation tests: taking out ANY single check must turn the test red.
        core_text = (new_tree / "runner/src/runtime_arm.cpp").read_text(encoding="utf-8")
        for name, (old_s, _) in MUTATIONS.items():
            cnt = core_text.count(old_s)
            if cnt != 1:
                raise AssertionError(f"Mutation anchor {name!r} matched {cnt} times (expected 1)")

        def run_mutation(item: tuple[str, tuple[str, str]]) -> tuple[str, int, str]:
            name, (old_s, new_s) = item
            mut_cpp = tmp / f"mut_{name}.cpp"
            mut_so = tmp / f"libmut_{name}.so"
            mut_cpp.write_text(core_text.replace(old_s, new_s, 1), encoding="utf-8")
            build_so(mut_cpp, new_tree, mut_so, "-O1")
            try:
                res = subprocess.run([str(driver_bin), str(libold), str(mut_so), "100000"],
                                     cwd=tmp, capture_output=True, text=True, timeout=30)
                return name, res.returncode, (res.stdout + res.stderr).strip()
            except subprocess.TimeoutExpired:
                return name, -1, "TIMEOUT"

        workers = min(len(MUTATIONS), max(2, os.cpu_count() or 2))
        with ThreadPoolExecutor(workers) as pool:
            results = list(pool.map(run_mutation, MUTATIONS.items()))

        survivors = [(n, out) for n, rc, out in results if rc == 0]
        if survivors:
            detail = "; ".join(f"{n} ({out})" for n, out in survivors)
            raise AssertionError(f"Mutation(s) survived undetected: {detail}")
        print(f"Mutations: {len(results)}/{len(results)} caught", flush=True)


if __name__ == "__main__":
    main()
