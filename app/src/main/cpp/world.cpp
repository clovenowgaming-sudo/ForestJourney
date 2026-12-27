#include "world.h"

float World::riverX(float z) { return 42.f * std::sin(z * .012f) + 18.f * std::sin(z * .031f + 1.f); }
float World::riverHalfWidth(float z) {
    float pond = (z - 120.f) / 20.f, plunge = (z - (FALL_Z + 9.f)) / 8.f;
    return 4.5f + 10.f * std::exp(-pond * pond) + 4.f * std::exp(-plunge * plunge);
}
float World::waterLevel(float z) {
    float up = 19.f + (FALL_Z - z) * .004f, down = 7.f - (z - FALL_Z) * .004f;
    return mixf(up, down, smooth(FALL_Z - 1.f, FALL_Z + 1.f, z));
}
float World::riverDist(float x, float z) {
    float slope = (riverX(z + 1) - riverX(z - 1)) * .5f;
    return std::fabs(x - riverX(z)) / std::sqrt(1 + slope * slope);
}

namespace {
struct P { float x, z; };
float segDist(float px, float pz, P a, P b) {
    float dx = b.x - a.x, dz = b.z - a.z;
    float t = clampf(((px - a.x) * dx + (pz - a.z) * dz) / (dx * dx + dz * dz), 0.f, 1.f);
    float ex = px - a.x - dx * t, ez = pz - a.z - dz * t;
    return std::sqrt(ex * ex + ez * ez);
}
}

void World::generate() {
    spots[0] = {riverX(-70) + 13, -74, "Air Terjun Embun"};
    spots[1] = {riverX(120) + 19, 120, "Telaga Bening"};
    spots[2] = {-190, -30, "Puncak Angin"};
    spots[3] = {175, 85, "Pohon Raksasa"};
    spots[4] = {-135, 185, "Batu Lingkaran"};

    const P ford{riverX(40), 40}, east{ford.x + 18, 42}, west{ford.x - 18, 40};
    const std::vector<std::vector<P>> paths = {
        {{spots[3].x, spots[3].z}, {120, 62}, {70, 58}, east, ford, west, {-60, 62}, {-105, 110}, {spots[4].x, spots[4].z}},
        {east, {riverX(0) + 22, 0}, {riverX(-40) + 20, -40}, {spots[0].x, spots[0].z}},
        {east, {riverX(80) + 22, 82}, {spots[1].x, spots[1].z}},
        {{-60, 62}, {-115, 30}, {-150, 5}, {spots[2].x, spots[2].z}},
    };

    height.assign(GRID * GRID, 0);
    splat.assign(GRID * GRID * 4, 0);
    for (int j = 0; j < GRID; j++) {
        for (int i = 0; i < GRID; i++) {
            float x = float(i - WORLD_HALF), z = float(j - WORLD_HALF);
            float d = riverDist(x, z), hw = riverHalfWidth(z), wl = waterLevel(z);
            // Cliff is sharp next to the river and becomes a walkable slope far away.
            float cliffW = mixf(2.5f, 40.f, smooth(hw + 6, hw + 70, d));
            float base = mixf(20.5f, 8.5f, smooth(FALL_Z - cliffW, FALL_Z + cliffW, z));
            base += (fbm(x * .011f, z * .011f, 4) - .45f) * 17.f + (fbm(x * .06f, z * .06f, 3) - .45f) * 1.6f;
            float hx = x - spots[2].x, hz = z - spots[2].z;
            base += 34.f * std::exp(-(hx * hx + hz * hz) / (55.f * 55.f));
            float edge = std::max(std::fabs(x), std::fabs(z));
            base += smooth(330, 400, edge) * 30.f;

            float h;
            if (d < hw) {
                float t = d / hw;
                float depth = 1.5f;
                float fz = (z - ford.z) / 6.f;
                depth = mixf(depth, .3f, std::exp(-fz * fz));
                h = wl - depth * (1 - t * t) - .08f;
            } else {
                h = mixf(wl + .15f, base, smooth(hw, hw + 16.f, d));
            }
            height[j * GRID + i] = h;

            float pd = 1e9f;
            float wx = x + (vnoise(x * .08f, z * .08f) - .5f) * 5.f, wz = z + (vnoise(x * .08f + 9, z * .08f) - .5f) * 5.f;
            for (auto &line : paths)
                for (size_t k = 0; k + 1 < line.size(); k++) pd = std::min(pd, segDist(wx, wz, line[k], line[k + 1]));
            splat[(j * GRID + i) * 4] = uint8_t(255 * (1 - smooth(1.1f, 2.4f, pd)));
        }
    }
    for (int j = 0; j < GRID; j++) {
        for (int i = 0; i < GRID; i++) {
            float x = float(i - WORLD_HALF), z = float(j - WORLD_HALF);
            V3 n = normalAt(x, z);
            float d = riverDist(x, z) - riverHalfWidth(z);
            float rock = smooth(.18f, .38f, 1 - n.y);
            float shore = 1 - smooth(.5f, 2.5f, d);
            uint8_t *s = &splat[(j * GRID + i) * 4];
            s[1] = uint8_t(255 * clampf(std::max(rock, shore * .8f), 0, 1));
            s[2] = uint8_t(255 * clampf(shore, 0, 1));
            float grass = (1 - s[0] / 255.f) * (1 - rock) * smooth(.3f, 1.8f, d) * smooth(.32f, .55f, fbm(x * .045f, z * .045f, 3));
            s[3] = uint8_t(255 * clampf(grass, 0, 1));
        }
    }

    auto add = [&](int type, float x, float z, float scale, Rng &r) {
        int cx = int((x + WORLD_HALF) / CHUNK), cz = int((z + WORLD_HALF) / CHUNK);
        if (cx < 0 || cz < 0 || cx >= CHUNKS || cz >= CHUNKS) return;
        plants[cz * CHUNKS + cx].push_back({x, heightAt(x, z) - .08f * scale, z, scale, r.range(0, 6.2832f), r.next(), type});
    };
    auto nearSpot = [&](float x, float z) {
        for (auto &s : spots) if ((x - s.x) * (x - s.x) + (z - s.z) * (z - s.z) < 13.f * 13.f) return true;
        return false;
    };
    auto scatter = [&](float step, uint32_t seed, auto &&fn) {
        int n = int(2 * WORLD_HALF / step);
        for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++) {
                Rng r(seed + uint32_t(j * n + i));
                float x = -WORLD_HALF + (i + r.next()) * step, z = -WORLD_HALF + (j + r.next()) * step;
                fn(x, z, r);
            }
    };
    scatter(6.2f, 11, [&](float x, float z, Rng &r) {
        if (riverDist(x, z) < riverHalfWidth(z) + 2.5f || splatAt(x, z, 0) > .02f || nearSpot(x, z)) return;
        if (splatAt(x - 2, z, 0) > .1f || splatAt(x + 2, z, 0) > .1f || splatAt(x, z - 2, 0) > .1f || splatAt(x, z + 2, 0) > .1f) return;
        if (normalAt(x, z).y < .8f || r.next() > smooth(.22f, .55f, fbm(x * .018f, z * .018f, 3))) return;
        float kind = fbm(x * .009f + 40, z * .009f, 2);
        int type = r.next() < .14f ? SAPLING : (kind > .42f ? PINE : BROADLEAF);
        add(type, x, z, r.range(.75f, 1.25f), r);
    });
    scatter(5.f, 100003, [&](float x, float z, Rng &r) {
        if (riverDist(x, z) < riverHalfWidth(z) + 1.f || splatAt(x, z, 0) > .05f || r.next() > .34f) return;
        add(r.next() < .45f ? BUSH : FERN, x, z, r.range(.6f, 1.3f), r);
    });
    scatter(11.f, 500009, [&](float x, float z, Rng &r) {
        float edge = riverDist(x, z) - riverHalfWidth(z);
        if (splatAt(x, z, 0) > .05f || nearSpot(x, z)) return;
        if (r.next() > (edge < 4 && edge > -1.5f ? .7f : .09f)) return;
        add(ROCK, x, z, r.range(.4f, edge < 4 ? 1.4f : 2.2f), r);
    });
    Rng r(777);
    for (int k = 0; k < 26; k++) {   // boulders framing the waterfall
        float side = (k & 1) ? 1.f : -1.f, z = FALL_Z + r.range(-4, 8);
        add(ROCK, riverX(z) + side * (riverHalfWidth(z) * r.range(.85f, 1.3f)), z, r.range(1.2f, 3.f), r);
    }
    add(BROADLEAF, spots[3].x - 7, spots[3].z - 3, 3.4f, r);
    for (int k = 0; k < 11; k++) {
        float a = k * 6.2832f / 11;
        add(ROCK, spots[4].x + std::cos(a) * 9, spots[4].z + std::sin(a) * 9, 1.6f, r);
    }
}

float World::heightAt(float x, float z) const {
    float fx = clampf(x + WORLD_HALF, 0, GRID - 1.001f), fz = clampf(z + WORLD_HALF, 0, GRID - 1.001f);
    int i = int(fx), j = int(fz);
    float tx = fx - i, tz = fz - j;
    const float *h = &height[j * GRID + i];
    return mixf(mixf(h[0], h[1], tx), mixf(h[GRID], h[GRID + 1], tx), tz);
}
V3 World::normalAt(float x, float z) const {
    return normalize({heightAt(x - 1, z) - heightAt(x + 1, z), 2.f, heightAt(x, z - 1) - heightAt(x, z + 1)});
}
float World::splatAt(float x, float z, int c) const {
    int i = int(clampf(x + WORLD_HALF + .5f, 0, GRID - 1)), j = int(clampf(z + WORLD_HALF + .5f, 0, GRID - 1));
    return splat[(j * GRID + i) * 4 + c] / 255.f;
}
float World::waterAt(float x, float z) const {
    return riverDist(x, z) < riverHalfWidth(z) + .4f ? waterLevel(z) : -1000.f;
}
bool World::blocked(float x, float z, float radius) const {
    int cx = int((x + WORLD_HALF) / CHUNK), cz = int((z + WORLD_HALF) / CHUNK);
    for (int b = cz - 1; b <= cz + 1; b++)
        for (int a = cx - 1; a <= cx + 1; a++) {
            if (a < 0 || b < 0 || a >= CHUNKS || b >= CHUNKS) continue;
            for (const Plant &p : plants[b * CHUNKS + a]) {
                float r = 0;
                if (p.type == BROADLEAF || p.type == PINE) r = .42f * p.scale;
                else if (p.type == ROCK && p.scale > .8f) r = .75f * p.scale;
                if (r <= 0) continue;
                float dx = x - p.x, dz = z - p.z;
                if (dx * dx + dz * dz < (r + radius) * (r + radius)) return true;
            }
        }
    return false;
}
