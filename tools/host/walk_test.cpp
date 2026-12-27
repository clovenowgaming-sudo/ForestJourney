// Checks that every viewpoint can be reached on foot from the start position.
#include <cstdio>
#include <deque>
#include "../../app/src/main/cpp/world.h"

int main() {
    World w;
    w.generate();
    std::vector<char> seen(GRID * GRID, 0);
    int sx = int(World::riverX(40) + 20) + WORLD_HALF, sz = 46 + WORLD_HALF;
    std::deque<int> q{sz * GRID + sx};
    seen[q.front()] = 1;
    while (!q.empty()) {
        int c = q.front(); q.pop_front();
        int x = c % GRID - WORLD_HALF, z = c / GRID - WORLD_HALF;
        const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (auto &k : d) {
            int nx = x + k[0], nz = z + k[1];
            if (std::abs(nx) > 390 || std::abs(nz) > 390) continue;
            int n = (nz + WORLD_HALF) * GRID + nx + WORLD_HALF;
            if (seen[n] || w.heightAt(nx, nz) - w.heightAt(x, z) > 1.27f || w.blocked(nx, nz, .3f)) continue;
            seen[n] = 1;
            q.push_back(n);
        }
    }
    int failed = 0;
    for (auto &s : w.spots) {
        bool ok = false;
        for (int dz = -8; dz <= 8; dz++)
            for (int dx = -8; dx <= 8; dx++)
                if (dx * dx + dz * dz < 81 && seen[(int(s.z) + dz + WORLD_HALF) * GRID + int(s.x) + dx + WORLD_HALF]) ok = true;
        printf("%-18s %s\n", s.name, ok ? "bisa dicapai" : "TIDAK BISA");
        failed += !ok;
    }
    size_t n = 0; for (auto &v : w.plants) n += v.size();
    printf("objek dunia: %zu\n", n);
    return failed;
}
