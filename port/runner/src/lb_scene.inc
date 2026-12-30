// The complete picture of every upright sprite in the 3D layer, also of the parts another
// sprite hides on screen. Read only, right after the layer was drawn: palettes and
// textures are still the ones the renderer used. Anything that is not an opaque, axis
// aligned sprite with a palette is reported by its bounds and depth alone.
#include "lb_scene.h"
namespace {
// The renderer's own linear interpolation of a texture coordinate (GPU3D_Soft.h).
int scene_lerp(int a, int b, int at, int length) {
    return a < b ? a + (b - a) * at / length : b + (a - b) * (length - at) / length;
}
int scene_wrap(int v, int size, bool repeat, bool mirror) {
    if (!repeat)
        return std::clamp(v, 0, size - 1);
    return mirror && (v & size) ? size - 1 - (v & (size - 1)) : v & (size - 1);
}
bool scene_sprite(const melonDS::Polygon& p, SceneThing& s, std::vector<uint32_t>& out) {
    const auto& gpu = g_nds.GPU;
    const unsigned format = (p.TexParam >> 26) & 7;
    const int w = s.r - s.l, h = s.b - s.t;
    if (p.NumVertices != 4 || s.front != s.back || s.alpha != 31 || p.Translucent || p.IsShadow ||
        p.IsShadowMask || (p.Attr & 0x30) || format < 2 || format > 4 ||
        !(gpu.GPU3D.RenderDispCnt & 1) || w < 1 || h < 1 || w > 64 || h > 64)
        return false;
    const auto* first = p.Vertices[0];
    int u[2]{}, v[2]{}, corners = 0;
    for (int i = 0; i < 4; ++i) {
        const auto* q = p.Vertices[i];
        const int x = q->FinalPosition[0], y = q->FinalPosition[1];
        if ((x != s.l && x != s.r) || (y != s.t && y != s.b) || p.FinalW[i] != p.FinalW[0] ||
            (p.FinalW[i] & 0x7F) || std::memcmp(q->FinalColor, first->FinalColor, 12))
            return false;
        corners |= 1 << (2 * (y == s.b) + (x == s.r));
        u[x == s.r] = q->TexCoords[0];
        v[y == s.b] = q->TexCoords[1];
    }
    for (int i = 0; i < 4; ++i) {
        const auto* q = p.Vertices[i];
        if (q->TexCoords[0] != u[q->FinalPosition[0] == s.r] ||
            q->TexCoords[1] != v[q->FinalPosition[1] == s.b])
            return false;
    }
    if (corners != 15)
        return false;
    const unsigned param = p.TexParam;
    const int width = 8 << ((param >> 20) & 7), height = 8 << ((param >> 23) & 7);
    const int bits = format == 2 ? 2 : format == 3 ? 4 : 8;
    const uint32_t base = (param & 0xFFFF) << 3, bank = p.TexPalette << (format == 2 ? 3 : 4);
    // One look at each palette entry, in the colours of the finished picture.
    uint32_t colour[256];
    for (int i = 0; i < 1 << bits; ++i) {
        const unsigned c = gpu.ReadVRAMFlat_TexPal<uint16_t>(bank + 2 * i);
        colour[i] = 0xFF000000u;
        for (int k = 0; k < 3; ++k) {
            unsigned x = (c >> (5 * k) & 31) << 1;
            x += x != 0;
            x = ((x + 1) * ((first->FinalColor[k] >> 3) + 1) - 1) >> 6;
            colour[i] |= (x << 2 | x >> 4) << (16 - 8 * k);
        }
    }
    if (param & 1u << 29)
        colour[0] = 0;
    int column[64];
    for (int x = 0; x < w; ++x)
        column[x] = scene_wrap(int16_t(scene_lerp(u[0], u[1], x, w)) >> 4, width, param & 1 << 16,
                               param & 1 << 18);
    s.look = out.size();
    out.resize(out.size() + w * h);
    auto* to = out.data() + s.look;
    for (int y = 0; y < h; ++y) {
        const int row = scene_wrap(int16_t(scene_lerp(v[0], v[1], y, h)) >> 4, height,
                                   param & 1 << 17, param & 1 << 19);
        for (int x = 0; x < w; ++x) {
            const int at = (row * width + column[x]) * bits;
            const unsigned texel = gpu.ReadVRAMFlat_Texture<uint8_t>(base + at / 8);
            *to++ = colour[texel >> (at & 7) & ((1 << bits) - 1)];
        }
    }
    return true;
}
} // namespace
extern "C" void nds_gpu3d_scene(Scene& out) {
    out.things.clear();
    out.pixels.clear();
    const auto& g3 = g_nds.GPU.GPU3D;
    for (uint32_t i = 0; i < g3.RenderNumPolygons; ++i) {
        const auto* p = g3.RenderPolygonRAM[i];
        if (!p || !p->NumVertices || p->Degenerate)
            continue;
        SceneThing s{1 << 20,     1 << 20, -(1 << 20), -(1 << 20), 0xFFFFFFFFu, 0,
                     int(p->Attr >> 16 & 31), -1,      -1,         0,          -1,
                     0,       0};
        // A texture can be half transparent although its polygon is not.
        if (p->Translucent)
            s.alpha = std::min(s.alpha, 30);
        for (uint32_t k = 0; k < p->NumVertices; ++k) {
            const auto& at = p->Vertices[k]->FinalPosition;
            s.l = std::min(s.l, int(at[0]));
            s.r = std::max(s.r, int(at[0]));
            s.t = std::min(s.t, int(at[1]));
            s.b = std::max(s.b, int(at[1]));
            s.front = std::min(s.front, uint32_t(p->FinalZ[k]));
            s.back = std::max(s.back, uint32_t(p->FinalZ[k]));
        }
        // The controls lie in front of everything and are moved to the window's
        // edge later, the mask of the finished picture says where they are.
        if (s.front <= 4275712u)
            continue;
        // Edges of models are smoothed and reach one pixel further than their corners.
        if (!scene_sprite(*p, s, out.pixels))
            ++s.r, ++s.b;
        out.things.push_back(s);
    }
}
