// Read-only ground-unit motion metadata. The map and unit draws use the
// same coordinate system once we add the camera to the native DS quad.
// All calls run on the emulation/presentation thread.
struct MotionUnit {
    int id, l, t, w, h;
    int px, py; // 1/4096 map pixel
};
struct MotionDraws {
    int count;
    MotionUnit units[256];
};
static MotionDraws motion_build{}, motion_live{};
static void motion_draw() {
    if ((g_cpu.R[14] & ~1u) != kBillboardDrawRet || motion_build.count >= 256)
        return;
    const uint32_t ent = g_cpu.R[0] - 0x10u;
    const uint32_t bp = guest_ptr(ent) ? unit_blueprint(ent) : 0u;
    if (!bp || bus_read_u8(bp + 0x5Cu) > 4)
        return;
    MotionUnit u{bus_read_u16(ent + 0xDCu), // pool slot and generation
                 int16_t(bus_read_u16(ent + 0x18u)), int16_t(bus_read_u16(ent + 0x1Au)),
                 bus_read_u16(ent + 0x1Cu), bus_read_u16(ent + 0x1Eu),
                 int32_t(bus_read_u32(ent + 0xECu)), int32_t(bus_read_u32(ent + 0xF0u))};
    if (u.w > 0 && u.w <= 96 && u.h > 0 && u.h <= 96)
        motion_build.units[motion_build.count++] = u;
}
static void motion_latch() {
    motion_live.count = motion_build.count;
    std::copy_n(motion_build.units, motion_build.count, motion_live.units);
    motion_build.count = 0;
}
extern "C" int lb_tag_render_get(int*, int*);
extern "C" int mv_enabled();

// The compositor can pick a saved raster or reuse the previous one.
// Preserve the corresponding objects at that same boundary.
struct MotionImage {
    Scene scene;
    int cx = 0, cy = 0;
    bool ok = false;
    // Names the ground units and their health bars among the sprites of the layer the
    // renderer has just finished. Identity and place come from the game's own draw
    // calls, never from the looks. Bounds change to map pixels.
    void read() {
        ok = mv_enabled() && motion_live.count && lb_tag_render_get(&cx, &cy);
        if (!ok)
            return;
        nds_gpu3d_scene(scene);
        const int bx = lb_band_render(), by = lb_band_render_y();
        auto& all = scene.things;
        SceneThing* named[256]{};
        for (auto& s : all) {
            if (s.front != s.back || s.look < 0)
                continue;
            for (int j = 0; j < motion_live.count; ++j) {
                const auto& u = motion_live.units[j];
                if (s.l != u.l + bx || s.t != u.t + by || s.r != s.l + u.w || s.b != s.t + u.h)
                    continue;
                // Two units on one spot, or two sprites for one unit: not certain.
                if (s.id < 0) {
                    s.id = u.id;
                    s.px = u.px;
                    s.py = u.py;
                    if (named[u.id & 255]) {
                        s.rival = u.id;
                        named[u.id & 255]->rival = named[u.id & 255]->id;
                    }
                } else
                    s.rival = s.rival < 0 ? u.id : s.id;
                named[u.id & 255] = &s;
            }
        }
        // A bar is four rows high and hangs two or six rows above its unit. The game
        // rounds both on their own, so they can be two columns apart.
        SceneThing* bars[2][256]{};
        for (auto& s : all) {
            if (s.id >= 0 || s.look < 0 || s.b - s.t != 4 || s.r - s.l < 20 || s.r - s.l > 24)
                continue;
            SceneThing* owners[3]{};
            int parts[3]{};
            int count = 0;
            for (auto* u : named) {
                const int gap = u ? u->t - s.b : 0;
                if ((gap != 2 && gap != 6) || abs(s.l - u->l) > 2 || s.front >= u->front)
                    continue;
                // There is room for two names only. Of three nobody knows who it is.
                if (count < 3) {
                    owners[count] = u;
                    parts[count] = gap == 2 ? 1 : 2;
                }
                if (++count > 2)
                    u->rival = u->id;
            }
            if (!count)
                continue;
            if (count == 2 && abs(s.l - owners[1]->l) < abs(s.l - owners[0]->l)) {
                std::swap(owners[0], owners[1]);
                std::swap(parts[0], parts[1]);
            }
            s.id = owners[0]->id;
            s.part = parts[0];
            if (count == 2)
                s.rival = owners[1]->id;
            if (count > 2) {
                for (auto* u : {&s, owners[0], owners[1]})
                    u->rival = u->id;
            } else {
                // Two bars claiming the same (id, part) slot would alias seen[part][id & 255].
                auto& slot = bars[s.part - 1][s.id & 255];
                if (slot) {
                    for (auto* p : {slot, &s}) {
                        if (p->rival >= 0 && named[p->rival & 255])
                            named[p->rival & 255]->rival = named[p->rival & 255]->id;
                        p->rival = p->id;
                    }
                    owners[0]->rival = owners[0]->id;
                } else {
                    slot = &s;
                }
            }
        }
        for (auto& s : all) {
            s.l += cx - bx;
            s.r += cx - bx;
            s.t += cy - by;
            s.b += cy - by;
        }
    }
};
static MotionImage motion_front{}, motion_snap[2]{};
extern "C" void motion_snapshot(int index) { motion_snap[index & 1].read(); }
extern "C" void motion_pick(int hold, int snapshot, int index) {
    if (hold)
        return;
    if (snapshot)
        motion_front = motion_snap[index & 1];
    else
        motion_front.read();
}
extern "C" const Scene* motion_scene() {
    int x = 0, y = 0;
    return motion_front.ok && lb_shown_cam(&x, &y) && x == motion_front.cx && y == motion_front.cy
               ? &motion_front.scene
               : nullptr;
}
