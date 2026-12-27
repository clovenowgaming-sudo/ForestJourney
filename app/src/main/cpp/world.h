#pragma once
#include <vector>
#include "vmath.h"

constexpr int WORLD_HALF = 400;
constexpr int GRID = WORLD_HALF * 2 + 1;
constexpr int CHUNK = 32;
constexpr int CHUNKS = WORLD_HALF * 2 / CHUNK;
constexpr float FALL_Z = -100.f;
constexpr int SPOT_COUNT = 5;

enum PlantType { BROADLEAF, PINE, SAPLING, BUSH, ROCK, FERN, PLANT_TYPES };
struct Plant { float x, y, z, scale, rot, tint; int type; };
struct Spot { float x, z; const char *name; };

struct World {
    std::vector<float> height;          // GRID*GRID
    std::vector<uint8_t> splat;         // GRID*GRID*4: path, rock, shore, grass
    std::vector<Plant> plants[CHUNKS * CHUNKS];
    Spot spots[SPOT_COUNT];

    void generate();
    float heightAt(float x, float z) const;
    V3 normalAt(float x, float z) const;
    float splatAt(float x, float z, int channel) const;
    static float riverX(float z);
    static float riverHalfWidth(float z);
    static float waterLevel(float z);
    static float riverDist(float x, float z);
    // Water surface height at point, or -1000 when dry.
    float waterAt(float x, float z) const;
    bool blocked(float x, float z, float radius) const;
};
