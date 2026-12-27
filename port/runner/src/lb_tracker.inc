// Read-only ground-unit motion metadata. The map and unit draws use the
// same coordinate system once we add the camera to the native DS quad.
// All calls run on the emulation/presentation thread.
struct MotionUnit {
    int id, l, t, w, h;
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
                 bus_read_u16(ent + 0x1Cu), bus_read_u16(ent + 0x1Eu)};
    if (u.w > 0 && u.w <= 96 && u.h > 0 && u.h <= 96)
        motion_build.units[motion_build.count++] = u;
}
static void motion_latch() {
    motion_live.count = motion_build.count;
    std::copy_n(motion_build.units, motion_build.count, motion_live.units);
    motion_build.count = 0;
}
extern "C" int lb_tag_render_get(int*, int*);
// capacity counts records of seven ints. Bounds are half-open in world pixels.
// Returns rendered ground-unit quads, not an entity-pool or visibility query.
// Keep the camera tag of each rendered image with its unit bounds.
static int motion_read(int* buf, int capacity, int& cx, int& cy) {
    if (!buf || capacity <= 0 || !motion_live.count || !lb_tag_render_get(&cx, &cy))
        return 0;
    const int bx = lb_band_render(), by = lb_band_render_y();
    const int width = nds_gpu3d_output_width(), height = nds_gpu3d_output_height();
    const uint32_t n = nds_gpu3d_render_polygon_count();
    int count = 0;
    bool emitted[256]{};
    for (uint32_t i = 0; i < n && count < capacity && count < motion_live.count; ++i) {
        NdsGpu3dPolygonSnapshot p{};
        if (!nds_gpu3d_render_polygon(i, &p) || p.vertex_count != 4 || p.min_z != p.max_z ||
            p.max_x <= 0 || p.max_y <= 0 || p.min_x >= width || p.min_y >= height)
            continue;
        for (int j = 0; j < motion_live.count; ++j) {
            const auto& u = motion_live.units[j];
            if (emitted[u.id & 255] || p.min_x != u.l + bx || p.min_y != u.t + by ||
                p.max_x != u.l + bx + u.w || p.max_y != u.t + by + u.h)
                continue;
            emitted[u.id & 255] = true;
            const int l = cx + u.l, t = cy + u.t;
            int* out = buf + 7 * count++;
            out[0] = u.id;
            out[1] = l + u.w / 2;
            out[2] = t + u.h;
            out[3] = l;
            out[4] = t;
            out[5] = l + u.w;
            out[6] = t + u.h;
            break;
        }
    }
    return count;
}

// The compositor can pick a saved raster or reuse the previous one.
// Preserve the corresponding unit bounds at that same boundary.
struct MotionImage {
    int data[256 * 7], n = 0, cx = 0, cy = 0;
    void read() { n = motion_read(data, 256, cx, cy); }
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
extern "C" int motion_units(int* buf, int capacity) {
    int x = 0, y = 0;
    if (!buf || capacity < 1 || !lb_shown_cam(&x, &y) || x != motion_front.cx ||
        y != motion_front.cy)
        return 0;
    int n = std::min(motion_front.n, capacity);
    std::copy_n(motion_front.data, n * 7, buf);
    return n;
}
