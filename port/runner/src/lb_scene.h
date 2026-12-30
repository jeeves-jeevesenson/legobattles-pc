// The objects of one finished 3D layer, for the pictures between two game steps.
#pragma once
#include <cstdint>
#include <vector>

struct SceneThing {
    int l, t, r, b;       // half-open bounds, in map pixels once the camera is known
    uint32_t front, back; // depth, the smaller one covers
    int alpha;            // 31 is opaque
    int look;             // offset of its own complete picture in Scene::pixels, -1 if unknown
    int id, part;         // unit slot and generation or -1; 0 figure, 1 and 2 health bars
    int rival;            // another unit it could belong to, or -1
    int px, py;           // the unit's own place in the game's memory, 1/4096 map pixel
};
// Things keep the drawing order: of two at the same depth the earlier one covers.
struct Scene {
    std::vector<SceneThing> things;
    std::vector<uint32_t> pixels; // 0 where the thing is transparent
};
// Reads the layer the renderer finished last. Surface coordinates, no unit is known yet.
extern "C" void nds_gpu3d_scene(Scene& out);
// The scene of the picture on screen, or null if its camera does not match.
extern "C" const Scene* motion_scene();
