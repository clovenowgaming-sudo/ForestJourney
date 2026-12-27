#include "meshes.h"
#include "world.h"

namespace {
void push(MeshData &m, V3 p, V3 n, float u, float v, float wind, float mat) {
    m.v.push_back({p.x, p.y, p.z, n.x, n.y, n.z, u, v, wind, mat});
}
void tri(MeshData &m, uint32_t a, uint32_t b, uint32_t c) { m.i.insert(m.i.end(), {a, b, c}); }

// Alpha-tested leaf card. Normals point away from the crown centre for soft, volumetric shading.
void card(MeshData &m, V3 c, V3 right, V3 up, V3 crown, float wind) {
    uint32_t base = uint32_t(m.v.size());
    V3 face = normalize(cross(right, up));
    for (int k = 0; k < 4; k++) {
        float sx = (k & 1) ? 1.f : -1.f, sy = (k & 2) ? 1.f : -1.f;
        V3 p = c + right * sx + up * sy;
        V3 n = normalize(normalize(p - crown) * .85f + face * .15f + V3{0, .25f, 0});
        push(m, p, n, sx * .5f + .5f, .5f - sy * .5f, wind, 1);
    }
    tri(m, base, base + 1, base + 2);
    tri(m, base + 2, base + 1, base + 3);
}

V3 randDir(Rng &r) {
    float z = r.range(-1, 1), a = r.range(0, 6.2832f), s = std::sqrt(1 - z * z);
    return {s * std::cos(a), z, s * std::sin(a)};
}
void randomCard(MeshData &m, Rng &r, V3 c, float size, V3 crown, float wind) {
    V3 a = randDir(r);
    V3 right = normalize(cross(a, {0, 1, 0}));
    V3 up = normalize(cross(right, a));
    card(m, c, right * size, up * size, crown, wind);
}

MeshData rock(int lod) {
    MeshData m;
    int lat = lod == 0 ? 10 : 6, lon = lod == 0 ? 14 : 8;
    auto pos = [](float th, float ph) {
        V3 d{std::sin(th) * std::cos(ph), std::cos(th), std::sin(th) * std::sin(ph)};
        float r = .75f + .55f * fbm(d.x * 2.1f + d.y, d.z * 2.1f - d.y * 1.7f, 4);
        return V3{d.x * r * 1.05f, d.y * r * .8f + .35f, d.z * r * .9f};
    };
    for (int j = 0; j <= lat; j++)
        for (int i = 0; i <= lon; i++) {
            float th = 3.14159f * j / lat, ph = 6.28318f * (i % lon) / lon;
            V3 p = pos(th, ph);
            V3 n = normalize(cross(pos(th, ph + .15f) - pos(th, ph - .15f), pos(th + .15f, ph) - pos(th - .15f, ph)));
            if (j == 0) n = {0, 1, 0};
            if (j == lat) n = {0, -1, 0};
            if (dot(n, p - V3{0, .35f, 0}) < 0) n = n * -1.f;
            push(m, p, n, 3.f * i / lon, 2.f * j / lat, 0, 2);
        }
    for (int j = 0; j < lat; j++)
        for (int i = 0; i < lon; i++) {
            uint32_t a = j * (lon + 1) + i, b = a + lon + 1;
            tri(m, a, a + 1, b);
            tri(m, a + 1, b + 1, b);
        }
    return m;
}
}

MeshData makePlant(int type, int lod) {
    if (type == ROCK) return rock(lod);
    MeshData m;
    Rng r(1234u + type * 91u);   // trees are not built here: they are scanned models (assets/models)
    if (type == BUSH) {
    } else if (type == BUSH) {
        V3 crown{0, .45f, 0};
        for (int k = 0; k < (lod == 0 ? 26 : 9); k++) {
            V3 d = randDir(r);
            randomCard(m, r, crown + V3{d.x * .75f, std::fabs(d.y) * .55f, d.z * .75f}, lod == 0 ? .36f : .6f, {0, 0, 0}, .25f);
        }
    } else if (type == FERN) {  // arching fronds
        int n = lod == 0 ? 9 : 5;
        for (int k = 0; k < n; k++) {
            float a = 6.2832f * k / n + r.range(-.2f, .2f);
            V3 out{std::cos(a), 0, std::sin(a)}, side{-std::sin(a), 0, std::cos(a)};
            card(m, out * .42f + V3{0, .32f, 0}, side * .17f, out * .45f + V3{0, .18f, 0}, {0, -.6f, 0}, .2f);
        }
    }
    return m;
}

MeshData makeGrassClump() {
    MeshData m;
    Rng r(99);
    for (int b = 0; b < 9; b++) {
        float a = r.range(0, 6.2832f), d = std::sqrt(r.next()) * .36f, h = r.range(.22f, .55f), w = r.range(.012f, .024f);
        V3 root{std::cos(a) * d, 0, std::sin(a) * d};
        float face = r.range(0, 6.2832f);
        V3 side{std::cos(face), 0, std::sin(face)}, fwd{-side.z, 0, side.x};
        float lean = r.range(.05f, .28f);
        uint32_t base = uint32_t(m.v.size());
        for (int s = 0; s < 3; s++) {
            float t = s / 2.f;
            V3 c = root + fwd * (lean * t * t) + V3{0, h * t, 0};
            V3 n = normalize(fwd * -.35f + V3{0, 1, 0});
            float ww = w * (1 - t * .9f);
            push(m, c - side * ww, n, 0, t, t * t, 3);
            push(m, c + side * ww, n, 1, t, t * t, 3);
        }
        for (int s = 0; s < 2; s++) {
            uint32_t o = base + s * 2;
            tri(m, o, o + 1, o + 2);
            tri(m, o + 2, o + 1, o + 3);
        }
    }
    return m;
}
