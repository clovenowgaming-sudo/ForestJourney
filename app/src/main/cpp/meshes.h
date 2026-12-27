#pragma once
#include <vector>
#include "vmath.h"

// mat: 0 bark, 1 leaf, 2 rock, 3 grass blade
struct Vertex { float px, py, pz, nx, ny, nz, u, v, wind, mat; };
struct MeshData { std::vector<Vertex> v; std::vector<uint32_t> i; };

MeshData makePlant(int type, int lod);
MeshData makeGrassClump();
