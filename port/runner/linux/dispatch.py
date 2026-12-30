"""Fast path for ARM9 static dispatch, code-change guard, and call-return stack.

The release's runtime_dispatch goes through an out-of-line lookup_static_cached
with a 4 MiB 1-way cache, chases validation->addr in .rodata on every hit, and
sets up two stack scopes plus inlined trace code on every call. Keep the exact
same behaviour with a 512 KiB 2-way cache (one 64 B line per set), a compact
Main-RAM guard check, a flat tail-dispatch state, out-of-line trace recording,
and a top-of-stack fast path in runtime_call_should_return.
"""

from pathlib import Path

if __package__:
    from .anchors import Source
else:
    from anchors import Source


def _replace_span(src: Source, start: str, end: str, new: str) -> None:
    """Replace the unique span from start through end (inclusive)."""
    src.check(start)
    src.check(end)
    i = src.text.index(start)
    j = src.text.index(end, i)
    src.text = src.text[:i] + new + src.text[j + len(end):]


_GUARD = """enum GuardState : uint8_t {
    kGuardMain = 0u, kGuardSlow = 1u, kGuardImmutable = 2u, kGuardInvalidated = 3u,
};
struct StaticExecutionGuard {
    uint32_t gen0, gen1;
    uint16_t idx0, idx1;
    uint8_t state, page_count;
    uint32_t first_page;
#if defined(NDS_PROFILE_HLE_HEAT)
    const NdsStaticValidation* validation;
#endif
};
StaticExecutionGuard* g_static_guard = nullptr;"""

_CACHE = """enum CacheKind : uint8_t {
    kCacheEmpty = 0u, kCacheImmutable = 1u, kCacheMainRam = 2u, kCacheSlowPages = 3u,
};
constexpr uint32_t kDispatchCacheShift = 13u;   // 8192 sets x 2 ways = 512 KiB / CPU
constexpr uint32_t kDispatchCacheSets = 1u << kDispatchCacheShift;
struct CachedStaticLookup {
    uint32_t key = 0u;
    uint16_t idx0 = 0u, idx1 = 0u;
    void (*fn)(void) = nullptr;
    uint32_t gen0 = 0u, gen1 = 0u, first_page = 0u;
    uint8_t kind = kCacheEmpty, page_count = 0u;
#if defined(NDS_PROFILE_HLE_HEAT)
    const NdsStaticValidation* validation = nullptr;
#endif
};
#if !defined(NDS_PROFILE_HLE_HEAT)
static_assert(sizeof(CachedStaticLookup) == 32u);
#endif
struct alignas(64) DispatchCacheSet { CachedStaticLookup ways[2]; };
std::array<std::array<DispatchCacheSet, kDispatchCacheSets>, 2> g_dispatch_cache{};
inline uint32_t dispatch_cache_index(uint32_t pc) {
    return ((pc >> 1u) * 2654435761u) >> (32u - kDispatchCacheShift);
}"""

# 0 = ARM9 active, 1 = ARM9 pending tail, 2 = outside dispatch, 3 = ARM7 active.
_TAIL = "uint32_t g_tail_state = 2u;\nuint32_t g_tail_target_pc = 0u;"

_LIVE = """inline bool main_pages_changed(uint16_t i0, uint16_t i1, uint32_t g0, uint32_t g1) {
    const uint32_t* const mg = g_busf_main.gen;
    return ((mg[i0] ^ g0) | (mg[i1] ^ g1)) != 0u;
}
inline bool slow_pages_changed(uint32_t first_page, uint8_t pages, uint32_t g0, uint32_t g1) {
    return bus_exec_page_generation(first_page) != g0 ||
           (pages > 1u && bus_exec_page_generation(first_page + 0x1000u) != g1);
}
bool cached_lookup_live(const CachedStaticLookup& c) {
    if (c.kind == kCacheMainRam) return !main_pages_changed(c.idx0, c.idx1, c.gen0, c.gen1);
    if (c.kind == kCacheImmutable) return true;
    return c.kind == kCacheSlowPages && !slow_pages_changed(c.first_page, c.page_count, c.gen0, c.gen1);
}
void evict_cache_way(DispatchCacheSet& set, int way) {
    if (way == 0) { set.ways[0] = set.ways[1]; set.ways[1] = {}; }
    else if (way == 1) { set.ways[1] = {}; }
}"""

_LOOKUP_HEAD = """[[gnu::noinline]] const CachedStaticLookup* lookup_static_cached(
        const CpuCtx& c, uint32_t pc, bool thumb) {
    const uint32_t key = pc | uint32_t{thumb};
    DispatchCacheSet& set = g_dispatch_cache[g_nds_active][dispatch_cache_index(pc)];
    int way = -1;
    if (set.ways[0].kind != kCacheEmpty && set.ways[0].key == key) way = 0;
    else if (set.ways[1].kind != kCacheEmpty && set.ways[1].key == key) way = 1;
    if (way >= 0 && cached_lookup_live(set.ways[way])) {
        auto& stats = g_nds_dispatch_stats[g_nds_active];
        if (set.ways[way].fn) { ++stats.cache_hit; return &set.ways[way]; }
        ++stats.cache_hit_absent;
        if (pc >= 0x01FF8000u && pc < 0x02000000u) {
            ++stats.cache_absent_itcm;
            if (!stats.cache_absent_itcm_pc) stats.cache_absent_itcm_pc = pc;
        }
        return nullptr;
    }"""

_LOOKUP_TAIL_AND_GUARD = """    const DispatchEntry* const cand = hit ? hit : inactive_candidate;
    const NdsStaticValidation* const val = cand ? cand->validation : nullptr;
    CachedStaticLookup e{};
    e.key = key; e.fn = hit ? hit->fn : nullptr;
#if defined(NDS_PROFILE_HLE_HEAT)
    e.validation = val;
#endif
    if (!val) {
        e.kind = kCacheImmutable;
    } else {
        const uint64_t end = uint64_t{val->addr} + val->size;
        if (val->size == 0u || end > 0x1'0000'0000ull) { evict_cache_way(set, way); return nullptr; }
        const uint32_t p0 = val->addr & ~0xFFFu;
        const uint32_t pages = (((static_cast<uint32_t>(end - 1u) & ~0xFFFu) - p0) >> 12u) + 1u;
        if (pages > 2u) { evict_cache_way(set, way); return nullptr; }
        e.page_count = static_cast<uint8_t>(pages); e.first_page = p0;
        const bool m0 = (p0 - 0x02000000u) < 0x01000000u;
        const bool m1 = pages == 1u || ((p0 + 0x1000u) - 0x02000000u) < 0x01000000u;
        if (g_busf_main.gen && m0 && m1) {
            e.kind = kCacheMainRam;
            e.idx0 = static_cast<uint16_t>((p0 & g_busf_main.mask) >> 12u);
            e.idx1 = pages > 1u ? static_cast<uint16_t>(((p0 + 0x1000u) & g_busf_main.mask) >> 12u) : e.idx0;
            e.gen0 = g_busf_main.gen[e.idx0]; e.gen1 = g_busf_main.gen[e.idx1];
        } else {
            e.kind = kCacheSlowPages;
            e.gen0 = bus_exec_page_generation(p0);
            if (pages > 1u) e.gen1 = bus_exec_page_generation(p0 + 0x1000u);
        }
    }
    if (way < 0) { set.ways[1] = set.ways[0]; way = 0; }
    set.ways[way] = e;
    return hit ? &set.ways[way] : nullptr;
}
[[gnu::noinline]] void revalidate_guard_slow(StaticExecutionGuard* g) {
    if (g->state == kGuardSlow && slow_pages_changed(g->first_page, g->page_count, g->gen0, g->gen1))
        g->state = kGuardInvalidated;
    if (g->state == kGuardInvalidated) request_yield_poll();
}
inline void check_guard(StaticExecutionGuard* g, bool on_restore) {
    if (__builtin_expect(g != nullptr, 1)) {
        if (__builtin_expect(g->state == kGuardMain, 1)) {
            if (__builtin_expect(main_pages_changed(g->idx0, g->idx1, g->gen0, g->gen1), 0)) {
                g->state = kGuardInvalidated; request_yield_poll();
            }
        } else if (g->state == kGuardSlow || (on_restore && g->state == kGuardInvalidated)) {
            revalidate_guard_slow(g);
        }
    }
}
bool active_static_code_changed() {
    return g_static_guard && g_static_guard->state == kGuardInvalidated;
}"""

_DISPATCH = """namespace {
[[gnu::noinline]] bool dispatch_resolve_slow(uint32_t target_pc, uint32_t pc, bool thumb) {
    StaticExecutionGuard* const saved = g_static_guard;
    g_static_guard = nullptr;
    const CachedStaticLookup* const hit = lookup_static_cached(g_ctx[g_nds_active], pc, thumb);
    if (hit && hit->fn && hit->kind != kCacheEmpty) {
        StaticExecutionGuard active;
#if defined(NDS_PROFILE_HLE_HEAT)
        active.validation = hit->validation;
#endif
        if (hit->kind == kCacheMainRam) {
            active.gen0 = hit->gen0; active.gen1 = hit->gen1;
            active.idx0 = hit->idx0; active.idx1 = hit->idx1; active.state = kGuardMain;
            g_static_guard = &active;
        } else if (hit->kind == kCacheSlowPages) {
            active.gen0 = hit->gen0; active.gen1 = hit->gen1;
            active.first_page = hit->first_page; active.page_count = hit->page_count;
            active.state = kGuardSlow; g_static_guard = &active;
        } else {
            active.state = kGuardImmutable;
#if defined(NDS_PROFILE_HLE_HEAT)
            g_static_guard = &active;
#endif
        }
        hit->fn();
        g_static_guard = saved; check_guard(saved, true);
        return true;
    }
    if (g_discover_static_misses && static_bios_pc(pc)) {
        runtime_discovery_note_static(pc, thumb ? 1u : 0u); tier3_run(pc);
    } else if (bus_range_has_write_provenance(pc, thumb ? 2u : 4u)) {
        tier3_run(pc);
    } else {
        if (bus_addr_is_writable_ram(pc)) tier3_note_clean_ram_reject();
        runtime_dispatch_miss(target_pc);
    }
    g_static_guard = saved; check_guard(saved, true);
    if (g_tail_state == 1u) g_tail_state = 0u;
    return false;
}
[[gnu::always_inline]] inline bool dispatch_arm9_once(uint32_t target_pc) {
    const uint32_t pc = target_pc & ~1u;
    ++g_nds_dispatch_stats[0].dispatch_total;
    if (__builtin_expect(g_cycle_cap - 1ull < g_runtime_cycles, 0)) {
        g_unwinding = true; ++g_nds_dispatch_stats[0].dispatch_slice_yield;
        g_cpu.R[15] = pc; return false;
    }
    g_cpu.R[15] = pc;
    const uint32_t key = pc | ((g_cpu.cpsr >> 5u) & 1u);
    const DispatchCacheSet& set = g_dispatch_cache[0][dispatch_cache_index(target_pc)];
    const CachedStaticLookup* s = &set.ways[0];
    if (__builtin_expect(s->key != key, 0)) s = &set.ways[1];
    if (__builtin_expect(s->key == key && s->fn != nullptr, 1)) {
        StaticExecutionGuard active;
        StaticExecutionGuard* next_guard = nullptr;
        if (__builtin_expect(s->kind == kCacheMainRam, 1)) {
            if (__builtin_expect(main_pages_changed(s->idx0, s->idx1, s->gen0, s->gen1), 0))
                return dispatch_resolve_slow(target_pc, pc, (key & 1u) != 0u);
            active.gen0 = s->gen0; active.gen1 = s->gen1;
            active.idx0 = s->idx0; active.idx1 = s->idx1; active.state = kGuardMain;
#if defined(NDS_PROFILE_HLE_HEAT)
            active.validation = s->validation;
#endif
            next_guard = &active;
        } else if (s->kind == kCacheImmutable) {
#if defined(NDS_PROFILE_HLE_HEAT)
            active.state = kGuardImmutable; active.validation = nullptr; next_guard = &active;
#endif
        } else {
            return dispatch_resolve_slow(target_pc, pc, (key & 1u) != 0u);
        }
        void (*const fn)(void) = s->fn;
        ++g_nds_dispatch_stats[0].cache_hit;
        StaticExecutionGuard* const saved = g_static_guard;
        g_static_guard = next_guard;
        fn();
        g_static_guard = saved; check_guard(saved, true);
        return true;
    }
    return dispatch_resolve_slow(target_pc, pc, (key & 1u) != 0u);
}
[[gnu::noinline]] void dispatch_tail_loop(uint32_t target_pc) {
    for (;;) {
        if (__builtin_expect((static_cast<uint32_t>(g_nds_active) | g_runtime_deep_trace) == 0u, 1)) {
            if (!dispatch_arm9_once(target_pc)) return;
        } else {
            const uint32_t pc = target_pc & ~1u;
            ++g_nds_dispatch_stats[g_nds_active].dispatch_total;
            if (runtime_slice_yield()) {
                ++g_nds_dispatch_stats[g_nds_active].dispatch_slice_yield;
                g_cpu.R[15] = pc; return;
            }
            g_cpu.R[15] = pc;
            runtime_trace_event(RUNTIME_TRACE_DISPATCH, pc, target_pc, 0, 0);
            if (!dispatch_resolve_slow(target_pc, pc, (g_cpu.cpsr & CPSR_T_BIT) != 0)) return;
        }
        if (g_tail_state != 1u) return;
        g_tail_state = 0u; target_pc = g_tail_target_pc;
    }
}
[[gnu::noinline]] void runtime_dispatch_slow(uint32_t target_pc) {
    const uint32_t saved_tail = g_tail_state, saved_pc = g_tail_target_pc;
    if (g_nds_active == NDS_ARM9 && !g_runtime_deep_trace) {
        g_tail_state = 0u; runtime_dispatch(target_pc);
    } else {
        g_tail_state = (g_nds_active == NDS_ARM9) ? 0u : 3u;
        dispatch_tail_loop(target_pc);
    }
    g_tail_target_pc = saved_pc; g_tail_state = saved_tail;
}
}  // namespace
extern "C" void runtime_dispatch(uint32_t target_pc) {
    if (__builtin_expect((static_cast<uint32_t>(g_nds_active) |
                          g_runtime_deep_trace | g_tail_state) != 0u, 0)) {
        runtime_dispatch_slow(target_pc); return;
    }
    if (dispatch_arm9_once(target_pc) && __builtin_expect(g_tail_state == 1u, 0)) {
        g_tail_state = 0u; dispatch_tail_loop(g_tail_target_pc);
    }
}"""

_FALLTHROUGH = """extern "C" void runtime_dispatch_literal_fallthrough(uint32_t target_pc) {
    const uint32_t cpu = static_cast<uint32_t>(g_nds_active);
    ++g_nds_dispatch_stats[cpu].literal_fallthrough;
    if (__builtin_expect((cpu | (g_tail_state >> 1u)) == 0u, 1)) {
        g_tail_target_pc = target_pc; g_tail_state = 1u; return;
    }
    runtime_dispatch(target_pc);
}"""

_CRS_FAST = """extern "C" int runtime_call_should_return(uint32_t target_pc) {
    const uint32_t pc = target_pc & ~1u;
    const uint32_t key = pc | ((g_cpu.cpsr >> 5u) & 1u);
    const uint32_t d = g_crs_depth;
    if (__builtin_expect(d != 0u && g_crs[d - 1u] == key && !g_runtime_deep_trace, 1)) {
        g_crs_depth = d - 1u;
        auto& stats = g_nds_dispatch_stats[g_nds_active];
        ++stats.crs_scan_iters; ++stats.crs_hit;
        return 1;
    }
    return call_should_return_slow(pc, key);
}"""


def apply(tree: Path) -> None:
    """Patch the staged runner copy. Run after stopflag."""
    core = Source(tree / "runner/src/runtime_arm.cpp")
    _replace_span(core, "struct StaticExecutionGuard {",
                  "StaticExecutionGuard* g_static_guard = nullptr;", _GUARD)
    _replace_span(core, "constexpr uint32_t kDispatchCacheSize = 65536u;",
                  "    g_dispatch_cache{};", _CACHE)
    _replace_span(core, "struct TailDispatchState {",
                  "    ~TailDispatchScope() { g_tail_dispatch = state.saved; }\n};", _TAIL)
    _replace_span(core, "bool cached_lookup_live(const CachedStaticLookup& cached) {",
                  "        if (live_generation != cached.generation[i])\n            return false;\n    }\n    return true;\n}",
                  _LIVE)
    _replace_span(core, "const CachedStaticLookup* lookup_static_cached(const CpuCtx& c, uint32_t pc,",
                  "            if (!stats.cache_absent_itcm_pc)\n                stats.cache_absent_itcm_pc = pc;\n        }\n        return nullptr;\n    }",
                  _LOOKUP_HEAD)
    core.replace("        if (!lb_u) return nullptr;\n",
                 "        if (!lb_u) { evict_cache_way(set, way); return nullptr; }\n")
    _replace_span(core, "    slot = {};\n    slot.pc = pc;",
                  "        hit->fn();\n        return true;\n    }\n};", _LOOKUP_TAIL_AND_GUARD)
    _replace_span(core, "    if (g_static_guard && !g_static_guard->invalidated &&",
                  "        g_static_guard->invalidated = true;\n        request_yield_poll();\n    }",
                  "    check_guard(g_static_guard, false);")
    _replace_span(core, 'extern "C" void runtime_trace_event(uint32_t kind, uint32_t pc, uint32_t addr,',
                  "    if (!g_runtime_deep_trace) return;",
                  "namespace {\n[[gnu::noinline]] void record_trace_event_slow(\n"
                  "        uint32_t kind, uint32_t pc, uint32_t addr, uint32_t value, uint32_t aux) {")
    core.replace(
        "    if (g_trace_count < kTraceSize) ++g_trace_count;\n}\n",
        "    if (g_trace_count < kTraceSize) ++g_trace_count;\n}\n}  // namespace\n"
        'extern "C" void runtime_trace_event(uint32_t kind, uint32_t pc, uint32_t addr,\n'
        "                                    uint32_t value, uint32_t aux) {\n"
        "    if (__builtin_expect(!g_runtime_deep_trace, 1)) return;\n"
        "    record_trace_event_slow(kind, pc, addr, value, aux);\n}\n",
    )
    _replace_span(core, 'extern "C" void runtime_dispatch(uint32_t target_pc) {',
                  "        runtime_dispatch_miss(target_pc);\n        return;\n    }\n}", _DISPATCH)
    _replace_span(core, 'extern "C" void runtime_dispatch_literal_fallthrough(uint32_t target_pc) {',
                  "        g_tail_dispatch->pending = true;\n        return;\n    }\n    runtime_dispatch(target_pc);\n}",
                  _FALLTHROUGH)
    core.replace(
        'extern "C" int runtime_call_should_return(uint32_t target_pc) {\n'
        "    uint32_t pc = target_pc & ~1u;\n"
        "    uint32_t key = pc | ((g_cpu.cpsr & CPSR_T_BIT) ? 1u : 0u);",
        "namespace {\n[[gnu::noinline]] int call_should_return_slow(uint32_t pc, uint32_t key) {",
    )
    core.replace(
        "        g_crs_depth, 3u);\n    return 0;\n}\n",
        "        g_crs_depth, 3u);\n    return 0;\n}\n}  // namespace\n" + _CRS_FAST + "\n",
    )
    core.replace("    g_dispatch_cache[cpu & 1] = {};\n",
                 "    std::memset(&g_dispatch_cache[cpu & 1], 0, sizeof g_dispatch_cache[cpu & 1]);\n")
    core.replace("        ctx.exc_base = 0u;\n    }\n    g_static_guard = nullptr;\n",
                 "        ctx.exc_base = 0u;\n    }\n    g_static_guard = nullptr;\n"
                 "    g_tail_state = 2u;\n    g_tail_target_pc = 0u;\n")
    core.write()
