#include "renderer.h"
#include <cstring>
#include "shaders.h"

namespace {
struct FrameUbo {
    M4 viewProj, invViewProj, view, lightVP[3];
    float cam[4], sun[4], sunCol[4], split[4], fog[4], zenith[4], horizon[4], sh[9][4];
};
void set4(float *d, V3 v, float w) { d[0] = v.x; d[1] = v.y; d[2] = v.z; d[3] = w; }
constexpr int ATLAS_CELL = 256;
}

GLuint Renderer::program(const std::string &vs, const std::string &fs) {
    auto compile = [](GLenum type, const std::string &src) {
        GLuint s = glCreateShader(type);
        const char *p = src.c_str();
        glShaderSource(s, 1, &p, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[2048];
            glGetShaderInfoLog(s, sizeof log, nullptr, log);
            LOGE("shader error: %s", log);
        }
        return s;
    };
    GLuint p = glCreateProgram();
    if (fs.empty()) {
        glAttachShader(p, compile(GL_COMPUTE_SHADER, vs));
    } else {
        glAttachShader(p, compile(GL_VERTEX_SHADER, vs));
        glAttachShader(p, compile(GL_FRAGMENT_SHADER, fs));
    }
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        LOGE("link error: %s", log);
        return 0;
    }
    // Fixed texture units, shared by every program.
    static const char *names[] = {"uForestA", "uForestN", "uPathA", "uPathN", "uRockA", "uRockN", "uBarkA", "uBarkN",
                                  "uLeafA", "uLeafN", "uShadow", "uSkyCube", "uHeight", "uSplatMap", "uAtlasA", "uAtlasN", "uGrassA", "uGrassN"};
    glUseProgram(p);
    for (int i = 0; i < 18; i++) glUniform1i(glGetUniformLocation(p, names[i]), i);
    static const char *post[] = {"uScene", "uDepth", "uAO", "uRays", "uBloom"};
    for (int i = 0; i < 5; i++) glUniform1i(glGetUniformLocation(p, post[i]), i == 2 ? 14 : i == 3 ? 15 : i == 4 ? 9 : i);
    glUniform1i(glGetUniformLocation(p, "uSrc"), 0);
    GLuint block = glGetUniformBlockIndex(p, "Frame");
    if (block != GL_INVALID_INDEX) glUniformBlockBinding(p, block, 0);
    return p;
}

Renderer::Mesh Renderer::upload(const MeshData &d) {
    Mesh m;
    glGenVertexArrays(1, &m.vao);
    glBindVertexArray(m.vao);
    glGenBuffers(1, &m.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, d.v.size() * sizeof(Vertex), d.v.data(), GL_STATIC_DRAW);
    glGenBuffers(1, &m.ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, d.i.size() * 4, d.i.data(), GL_STATIC_DRAW);
    const int sizes[4] = {3, 3, 2, 2}, offs[4] = {0, 12, 24, 32};
    for (int a = 0; a < 4; a++) {
        glEnableVertexAttribArray(a);
        glVertexAttribPointer(a, sizes[a], GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)(intptr_t)offs[a]);
    }
    glGenBuffers(1, &m.inst);
    glBindBuffer(GL_ARRAY_BUFFER, m.inst);
    for (int a = 4; a < 6; a++) {
        glEnableVertexAttribArray(a);
        glVertexAttribPointer(a, 4, GL_FLOAT, GL_FALSE, sizeof(Inst), (void *)(intptr_t)((a - 4) * 16));
        glVertexAttribDivisor(a, 1);
    }
    glBindVertexArray(0);
    m.count = GLsizei(d.i.size());
    meshBytes += d.v.size() * sizeof(Vertex) + d.i.size() * 4;
    return m;
}

void Renderer::drawInstanced(const Mesh &m, const std::vector<Inst> &list) {
    if (list.empty()) return;
    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.inst);
    glBufferData(GL_ARRAY_BUFFER, list.size() * sizeof(Inst), list.data(), GL_STREAM_DRAW);
    if (m.parts.empty()) {
        glDrawElementsInstanced(GL_TRIANGLES, m.count, GL_UNSIGNED_INT, nullptr, GLsizei(list.size()));
        drawCalls++;
        return;
    }
    // Scanned trees: each part has its own 2K textures in place of the shared bark / leaf ones.
    for (const Part &p : m.parts) {
        bindPair(p.foliage ? 8 : 6, p.material);
        glDrawElementsInstanced(GL_TRIANGLES, p.count, GL_UNSIGNED_INT, (void *)(intptr_t)(p.first * 4), GLsizei(list.size()));
        drawCalls++;
    }
    bindPair(8, MAT_LEAF);
}

void Renderer::bindPair(int unit, int material) {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, textures.albedo(material));
    glActiveTexture(GL_TEXTURE0 + unit + 1);
    glBindTexture(GL_TEXTURE_2D, textures.nra(material));
    glActiveTexture(GL_TEXTURE0);
}

bool Renderer::loadTree(int type, const std::vector<uint8_t> &file, std::vector<std::string> &names, MeshData (&lods)[2],
                        std::vector<Part> (&parts)[2]) {
    auto u32 = [&](size_t off) { uint32_t v; memcpy(&v, &file[off], 4); return v; };
    if (file.size() < 12 || memcmp(file.data(), "FJM1", 4) != 0) return false;
    uint32_t count = u32(4), mask = u32(8);
    if (count == 0 || count > 8 || file.size() < 12 + count * 2 * 8) return false;
    size_t data = 12 + count * 2 * 8;
    const int firstName = int(names.size());
    for (uint32_t lod = 0; lod < 2; lod++)
        for (uint32_t k = 0; k < count; k++) {
            size_t nv = u32(12 + (lod * count + k) * 8), ni = u32(16 + (lod * count + k) * 8);
            if (data + nv * sizeof(Vertex) + ni * 4 > file.size()) return false;
            MeshData &m = lods[lod];
            const uint32_t base = uint32_t(m.v.size());
            const size_t first = m.i.size();
            m.v.resize(base + nv);
            if (nv) memcpy(&m.v[base], &file[data], nv * sizeof(Vertex));
            data += nv * sizeof(Vertex);
            for (size_t i = 0; i < ni; i++, data += 4) {
                uint32_t idx = u32(data);
                if (idx >= nv) return false;
                m.i.push_back(base + idx);
            }
            parts[lod].push_back({GLsizei(first), GLsizei(ni), firstName + MAT_COUNT + int(k), ((mask >> k) & 1u) != 0});
        }
    for (uint32_t k = 0; k < count; k++) names.push_back("tree" + std::to_string(type) + "p" + std::to_string(k));
    return true;
}

Renderer::Target Renderer::makeTarget(int w, int h, GLenum format, GLenum filter) {
    Target t;
    t.w = std::max(w, 1);
    t.h = std::max(h, 1);
    glGenTextures(1, &t.tex);
    glBindTexture(GL_TEXTURE_2D, t.tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, format, t.w, t.h);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
    return t;
}
void Renderer::destroy(Target &t) {
    if (t.tex) glDeleteTextures(1, &t.tex);
    if (t.fbo) glDeleteFramebuffers(1, &t.fbo);
    t = {};
}

void Renderer::allocTargets(int w, int h) {
    for (GLuint *t : {&sceneColor, &sceneDepth, &copyColor, &copyDepth}) if (*t) glDeleteTextures(1, t);
    for (GLuint *f : {&sceneFbo, &copyFbo}) if (*f) glDeleteFramebuffers(1, f);
    destroy(ao); destroy(rays); destroy(ldr);
    for (auto &b : bloom) destroy(b);
    rw = w; rh = h;
    GLenum hdr = floatTargets ? GL_RGBA16F : GL_RGB10_A2;
    Target a = makeTarget(w, h, hdr, GL_LINEAR), b = makeTarget(w, h, hdr, GL_LINEAR);
    auto depth = [&](GLuint fbo) {
        GLuint t;
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT24, w, h);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, t, 0);
        return t;
    };
    sceneFbo = a.fbo; sceneColor = a.tex; sceneDepth = depth(a.fbo);
    copyFbo = b.fbo; copyColor = b.tex; copyDepth = depth(b.fbo);
    ao = makeTarget(w / 2, h / 2, GL_R8, GL_LINEAR);
    rays = makeTarget(w / 4, h / 4, GL_R8, GL_LINEAR);
    ldr = makeTarget(w, h, GL_RGBA8, GL_LINEAR);
    for (int i = 0; i < 5; i++) bloom[i] = makeTarget(w >> (i + 1), h >> (i + 1), hdr, GL_LINEAR);
    size_t px = size_t(w) * h;
    targetBytes = px * (2 * (floatTargets ? 8 : 4) + 2 * 4 + 4) + px / 4 + px / 16 + px / 3 * (floatTargets ? 8 : 4);
    if (glGetError() == GL_OUT_OF_MEMORY) outOfMemory = true;
}

void Renderer::allocShadow(int cascades) {
    shadowCascades = cascades;
    shadowSize = cascades == 0 ? 1 : cascades == 1 ? 1024 : cascades == 2 ? 1536 : 2048;
    if (shadowTex) glDeleteTextures(1, &shadowTex);
    glGenTextures(1, &shadowTex);
    glActiveTexture(GL_TEXTURE10);
    glBindTexture(GL_TEXTURE_2D_ARRAY, shadowTex);
    glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_DEPTH_COMPONENT24, shadowSize, shadowSize, std::max(cascades, 1));
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glActiveTexture(GL_TEXTURE0);
    shadowBytes = size_t(shadowSize) * shadowSize * 4 * std::max(cascades, 1);
}

void Renderer::buildTerrain() {
    for (int lod = 0; lod < 3; lod++) {
        int step = 1 << lod, n = CHUNK / step;
        std::vector<float> v;
        std::vector<uint32_t> idx;
        for (int j = 0; j <= n; j++)
            for (int i = 0; i <= n; i++) v.insert(v.end(), {float(i * step), float(j * step), 0.f});
        for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++) {
                uint32_t a = j * (n + 1) + i, b = a + n + 1;
                idx.insert(idx.end(), {a, b, a + 1, a + 1, b, b + 1});
            }
        for (int side = 0; side < 4; side++) {   // skirts hide cracks between LODs
            uint32_t base = uint32_t(v.size() / 3);
            for (int k = 0; k <= n; k++) {
                int i = side == 0 ? k : side == 1 ? n : side == 2 ? n - k : 0;
                int j = side == 0 ? 0 : side == 1 ? k : side == 2 ? n : n - k;
                v.insert(v.end(), {float(i * step), float(j * step), 0.f});
                v.insert(v.end(), {float(i * step), float(j * step), 1.f});
            }
            for (int k = 0; k < n; k++) {
                uint32_t a = base + k * 2;
                idx.insert(idx.end(), {a, a + 2, a + 1, a + 1, a + 2, a + 3});
            }
        }
        Mesh &m = terrain[lod];
        glGenVertexArrays(1, &m.vao);
        glBindVertexArray(m.vao);
        glGenBuffers(1, &m.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
        glBufferData(GL_ARRAY_BUFFER, v.size() * 4, v.data(), GL_STATIC_DRAW);
        glGenBuffers(1, &m.ibo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size() * 4, idx.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
        m.count = GLsizei(idx.size());
        meshBytes += v.size() * 4 + idx.size() * 4;
    }
    glBindVertexArray(0);
}

void Renderer::buildWater() {
    struct WV { float x, y, z, u, v, fall; };
    std::vector<WV> v;
    std::vector<uint32_t> idx;
    constexpr int ACROSS = 6;
    auto strip = [&](const std::vector<std::array<float, 4>> &rows, float fall) {  // z, y, halfWidth, along
        uint32_t base = uint32_t(v.size());
        for (auto &r : rows)
            for (int i = 0; i <= ACROSS; i++) {
                float u = 2.f * i / ACROSS - 1;
                v.push_back({World::riverX(r[0]) + u * r[2], r[1], r[0], u, r[3], fall});
            }
        for (size_t j = 0; j + 1 < rows.size(); j++)
            for (int i = 0; i < ACROSS; i++) {
                uint32_t a = base + uint32_t(j) * (ACROSS + 1) + i, b = a + ACROSS + 1;
                idx.insert(idx.end(), {a, b, a + 1, a + 1, b, b + 1});
            }
    };
    auto river = [&](float from, float to) {
        std::vector<std::array<float, 4>> rows;
        for (float z = from;; z = std::min(z + 2.f, to)) {
            rows.push_back({z, World::waterLevel(z), World::riverHalfWidth(z) * 1.12f + .6f, z});
            if (z >= to) break;
        }
        strip(rows, 0);
    };
    river(-WORLD_HALF, FALL_Z - 1.2f);
    river(FALL_Z + 2.2f, WORLD_HALF);
    std::vector<std::array<float, 4>> rows;
    float top = World::waterLevel(FALL_Z - 1.2f), bottom = World::waterLevel(FALL_Z + 2.2f);
    for (int k = 0; k <= 10; k++) {
        float t = k / 10.f;
        rows.push_back({FALL_Z - 1.2f + 3.4f * std::sqrt(t), mixf(top, bottom, t * t), World::riverHalfWidth(FALL_Z) + .3f, t * (top - bottom)});
    }
    strip(rows, 1);
    glGenVertexArrays(1, &water.vao);
    glBindVertexArray(water.vao);
    glGenBuffers(1, &water.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, water.vbo);
    glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(WV), v.data(), GL_STATIC_DRAW);
    glGenBuffers(1, &water.ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, water.ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size() * 4, idx.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(WV), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(WV), (void *)12);
    water.count = GLsizei(idx.size());
    glBindVertexArray(0);
    meshBytes += v.size() * sizeof(WV) + idx.size() * 4;
}

void Renderer::init(const World *w, AssetReader reader, size_t memBudget) {
    world = w;
    GLint major = 3, minor = 0, count = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    glesVersion = major * 10 + minor;
    bool astc = false;
    floatTargets = glesVersion >= 32;
    glGetIntegerv(GL_NUM_EXTENSIONS, &count);
    for (int i = 0; i < count; i++) {
        const char *e = (const char *)glGetStringi(GL_EXTENSIONS, i);
        if (strstr(e, "texture_compression_astc_ldr")) astc = true;
        if (strcmp(e, "GL_EXT_color_buffer_float") == 0 || strcmp(e, "GL_EXT_color_buffer_half_float") == 0) floatTargets = true;
    }
    hdrScale = floatTargets ? 1.f : .25f;
    compute = glesVersion >= 31 && floatTargets;
    MeshData treeData[3][2];
    std::vector<Part> treeParts[3][2];
    std::vector<std::string> treeTextures;
    for (int t = 0; t < 3; t++)
        if (!loadTree(t, reader("models/tree" + std::to_string(t) + ".fjm", 0, 0), treeTextures, treeData[t], treeParts[t])) {
            LOGE("tree model %d missing or damaged", t);
            modelsMissing = true;
            treeData[t][0] = treeData[t][1] = MeshData{};
            treeParts[t][0].clear();
            treeParts[t][1].clear();
        }
    textures.init(std::move(reader), astc, memBudget, treeTextures);

    const std::string v = "#version 300 es\n", head = v + kCommon, lit = head + kLighting;
    pTerrain = program(head + kTerrainVS, lit + kTerrainFS);
    pTerrainDepth = program(head + kTerrainVS, v + "precision highp float; void main(){}");
    pPlant = program(head + kPlantVS, lit + kAlphaBoost + kPlantSurface + kPlantFS);
    pPlantDepth = program(head + kPlantVS, v + kShadowFS);
    pBake = program(head + kPlantVS, head + kAlphaBoost + kPlantSurface + kBakeFS);
    pImpostor = program(head + kImpostorVS, lit + kAlphaBoost + kImpostorFS);
    pBlob = program(head + kBlobVS, v + kBlobFS);
    pSky = program(head + kFullVS, head + kSkyFS);
    pWater = program(head + kWaterVS, lit + kWaterFS);
    pParticle = program(head + kParticleVS, lit + kParticleFS);
    pSsao = program(v + kFullVS, v + kSsaoFS);
    pRays = program(v + kFullVS, v + kRaysFS);
    pDown = program(v + kFullVS, v + kDownFS);
    if (compute) pDownCS = program(kDownCS, "");
    if (!pDownCS) compute = false;
    pComposite = program(head + kFullVS, lit + kCompositeFS);

    glGenVertexArrays(1, &emptyVao);
    glGenBuffers(1, &ubo);
    glBindBuffer(GL_UNIFORM_BUFFER, ubo);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(FrameUbo), nullptr, GL_DYNAMIC_DRAW);

    auto dataTex = [](GLuint &t, GLenum internal, GLenum format, GLenum type, GLenum filter, const void *data) {
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, internal, GRID, GRID, 0, format, type, data);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };
    dataTex(heightTex, GL_R32F, GL_RED, GL_FLOAT, GL_NEAREST, world->height.data());
    dataTex(splatTex, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, GL_LINEAR, world->splat.data());
    meshBytes += size_t(GRID) * GRID * 8;

    glGenTextures(1, &skyCube);
    glBindTexture(GL_TEXTURE_CUBE_MAP, skyCube);
    glTexStorage2D(GL_TEXTURE_CUBE_MAP, 7, floatTargets ? GL_RGBA16F : GL_RGB10_A2, 64, 64);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glGenFramebuffers(1, &skyFbo);
    glGenFramebuffers(1, &shadowFbo);

    for (int t = 0; t < PLANT_TYPES; t++)
        for (int l = 0; l < 2; l++) {
            MeshData d = t <= SAPLING ? std::move(treeData[t][l]) : makePlant(t, l);
            if (t <= SAPLING && l == 0) {
                Bounds b{.1f, 0, .1f};
                for (auto &p : d.v) {
                    b.r = std::max(b.r, std::sqrt(p.px * p.px + p.pz * p.pz));
                    b.lo = std::min(b.lo, p.py);
                    b.hi = std::max(b.hi, p.py);
                }
                bounds[t] = b;
            }
            plant[t][l] = upload(d);
            if (t <= SAPLING) plant[t][l].parts = treeParts[t][l];
        }
    grass = upload(makeGrassClump());

    glGenVertexArrays(1, &impostorQuad.vao);
    glBindVertexArray(impostorQuad.vao);
    glGenBuffers(1, &impostorQuad.inst);
    glBindBuffer(GL_ARRAY_BUFFER, impostorQuad.inst);
    for (int a = 4; a < 6; a++) {
        glEnableVertexAttribArray(a);
        glVertexAttribPointer(a, 4, GL_FLOAT, GL_FALSE, sizeof(Inst), (void *)(intptr_t)((a - 4) * 16));
        glVertexAttribDivisor(a, 1);
    }
    glGenVertexArrays(1, &blob.vao);
    glBindVertexArray(blob.vao);
    glGenBuffers(1, &blob.inst);
    glBindBuffer(GL_ARRAY_BUFFER, blob.inst);
    for (int a = 0; a < 2; a++) {
        glEnableVertexAttribArray(a);
        glVertexAttribPointer(a, 4, GL_FLOAT, GL_FALSE, sizeof(Inst), (void *)(intptr_t)(a * 16));
        glVertexAttribDivisor(a, 1);
    }
    glBindVertexArray(0);
    buildTerrain();
    buildWater();
}

void Renderer::bindMaterials() {
    for (int m = 0; m < MAT_COUNT; m++) {
        // Units 6/7 (bark) are bound per tree part; 10..15 are shadow, sky, terrain data, atlas.
        static const int units[MAT_COUNT] = {0, 2, 4, 8, 16};
        int unit = units[m];
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, textures.albedo(m));
        glActiveTexture(GL_TEXTURE0 + unit + 1);
        glBindTexture(GL_TEXTURE_2D, textures.nra(m));
    }
    glActiveTexture(GL_TEXTURE0);
}

// Renders each tree from 8 directions into an atlas used by distant billboards.
void Renderer::bakeImpostors() {
    const int w = ATLAS_CELL * 8, h = ATLAS_CELL * 3, levels = 6;
    if (!atlasA) {
        for (GLuint *t : {&atlasA, &atlasN}) {
            glGenTextures(1, t);
            glBindTexture(GL_TEXTURE_2D, *t);
            glTexStorage2D(GL_TEXTURE_2D, levels, t == &atlasA ? GL_SRGB8_ALPHA8 : GL_RGBA8, w, h);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        meshBytes += size_t(w) * h * 8 * 4 / 3;
    }
    GLuint fbo, depth;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glGenRenderbuffers(1, &depth);
    glBindRenderbuffer(GL_RENDERBUFFER, depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, atlasA, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, atlasN, 0);
    const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, bufs);
    glViewport(0, 0, w, h);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    // Wind must not move vertices while baking: a zeroed frame block gives gust*sin(0).
    FrameUbo u{};
    glBindBuffer(GL_UNIFORM_BUFFER, ubo);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof u, &u);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, ubo);
    glUseProgram(pBake);
    uni(pBake, "uFade", 0);
    bindMaterials();
    for (int t = 0; t < 3; t++)
        for (int k = 0; k < 8; k++) {
            const Bounds &b = bounds[t];
            float a = 6.28318f * k / 8, mid = (b.lo + b.hi) * .5f, half = (b.hi - b.lo) * .5f;
            M4 vp = ortho(-b.r, b.r, -half, half, .1f, 60) *
                    lookAt({std::sin(a) * 30, mid, std::cos(a) * 30}, {0, mid, 0}, {0, 1, 0});
            glUniformMatrix4fv(glGetUniformLocation(pBake, "uVP"), 1, GL_FALSE, vp.m);
            glViewport(k * ATLAS_CELL, t * ATLAS_CELL, ATLAS_CELL, ATLAS_CELL);
            drawInstanced(plant[t][0], {Inst{0, 0, 0, 1, 1, 0, .5f, 0}});
        }
    glDeleteFramebuffers(1, &fbo);
    glDeleteRenderbuffers(1, &depth);
    for (GLuint t : {atlasA, atlasN}) {
        glBindTexture(GL_TEXTURE_2D, t);
        glGenerateMipmap(GL_TEXTURE_2D);
    }
}

Renderer::Env Renderer::environment(const FrameParams &f) const {
    Env e;
    float a = (f.hour - 6.f) / 12.f * 3.14159f;
    V3 sun = normalize({std::cos(a) * .85f, std::sin(a), -.42f * std::fabs(std::sin(a)) - .2f});
    float day = smooth(-.08f, .25f, sun.y), dusk = std::exp(-std::pow(sun.y / .22f, 2.f));
    e.night = 1 - smooth(-.15f, .12f, sun.y);
    e.zenith = mix3({.006f, .009f, .022f}, {.13f, .3f, .72f}, day);
    e.horizon = mix3({.014f, .019f, .035f}, {.55f, .68f, .85f}, day);
    e.horizon = mix3(e.horizon, {.85f, .36f, .14f}, dusk * .75f);
    float grayZ = dot(e.zenith, {.3f, .5f, .2f}), grayH = dot(e.horizon, {.3f, .5f, .2f});
    e.zenith = mix3(e.zenith, {grayZ, grayZ, grayZ * 1.1f}, f.rain * .85f);
    e.horizon = mix3(e.horizon, {grayH, grayH, grayH * 1.05f}, f.rain * .85f) * (1 - .3f * f.rain);
    if (sun.y > -.04f) {
        e.light = sun;
        V3 col = mix3({1.f, .42f, .15f}, {1.f, .93f, .82f}, smooth(.02f, .45f, sun.y));
        e.lightColor = col * (7.5f * smooth(-.04f, .12f, sun.y));
    } else {
        e.light = normalize({-.35f, .75f, .4f});
        e.lightColor = V3{.35f, .45f, .7f} * (.35f * smooth(.04f, .2f, -sun.y));
    }
    e.lightColor = e.lightColor * (1 - .82f * f.rain);
    // Project the sky gradient (plus a ground bounce) onto 2nd order spherical harmonics.
    for (auto &c : e.sh) c = {};
    const int N = 96;
    for (int i = 0; i < N; i++) {
        float y = 1 - 2 * (i + .5f) / N, r = std::sqrt(1 - y * y), phi = i * 2.39996f;
        float x = r * std::cos(phi), z = r * std::sin(phi);
        V3 c = y > 0 ? mix3(e.horizon, e.zenith, std::sqrt(y))
                     : mix3(e.horizon * .35f, V3{.09f, .11f, .05f} * (e.horizon.y + e.lightColor.y * .12f) * 1.6f, clampf(-y * 4, 0, 1));
        float basis[9] = {.282095f, .488603f * y, .488603f * z, .488603f * x, 1.092548f * x * y, 1.092548f * y * z,
                          .315392f * (3 * z * z - 1), 1.092548f * x * z, .546274f * (x * x - y * y)};
        for (int k = 0; k < 9; k++) e.sh[k] = e.sh[k] + c * (basis[k] * 4 * 3.14159f / N);
    }
    for (int k = 1; k < 9; k++) e.sh[k] = e.sh[k] * (k < 4 ? 2.f / 3 : .25f);
    return e;
}

void Renderer::updateSkyCube() {
    static const float F[6][9] = {
        {1, 0, 0, 0, 0, -1, 0, -1, 0}, {-1, 0, 0, 0, 0, 1, 0, -1, 0}, {0, 1, 0, 1, 0, 0, 0, 0, 1},
        {0, -1, 0, 1, 0, 0, 0, 0, -1}, {0, 0, 1, 1, 0, 0, 0, -1, 0}, {0, 0, -1, -1, 0, 0, 0, -1, 0}};
    glBindFramebuffer(GL_FRAMEBUFFER, skyFbo);
    glViewport(0, 0, 64, 64);
    glDisable(GL_DEPTH_TEST);
    glUseProgram(pSky);
    uni(pSky, "uCube", 1);
    for (int i = 0; i < 6; i++) {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, skyCube, 0);
        glUniform3fv(glGetUniformLocation(pSky, "uFaceF"), 1, F[i]);
        glUniform3fv(glGetUniformLocation(pSky, "uFaceR"), 1, F[i] + 3);
        glUniform3fv(glGetUniformLocation(pSky, "uFaceU"), 1, F[i] + 6);
        full();
    }
    glActiveTexture(GL_TEXTURE11);
    glBindTexture(GL_TEXTURE_CUBE_MAP, skyCube);
    glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
    glActiveTexture(GL_TEXTURE0);
}

void Renderer::drawTerrain(GLuint prog, const M4 &vp, const Frustum &fr, V3 center, float range, int minLod) {
    glUseProgram(prog);
    glUniformMatrix4fv(glGetUniformLocation(prog, "uVP"), 1, GL_FALSE, vp.m);
    GLint origin = glGetUniformLocation(prog, "uOrigin");
    for (int j = 0; j < CHUNKS; j++)
        for (int i = 0; i < CHUNKS; i++) {
            float x = -WORLD_HALF + i * CHUNK, z = -WORLD_HALF + j * CHUNK;
            float dx = x + CHUNK * .5f - center.x, dz = z + CHUNK * .5f - center.z;
            float d = std::sqrt(dx * dx + dz * dz);
            if (d > range + CHUNK) continue;
            float y = world->heightAt(x + CHUNK * .5f, z + CHUNK * .5f);
            if (!fr.sphere({x + CHUNK * .5f, y, z + CHUNK * .5f}, CHUNK * 1.3f)) continue;
            int lod = std::max(minLod, d < 70 ? 0 : d < 150 ? 1 : 2);
            glUniform2f(origin, x, z);
            glBindVertexArray(terrain[lod].vao);
            glDrawElements(GL_TRIANGLES, terrain[lod].count, GL_UNSIGNED_INT, nullptr);
            drawCalls++;
        }
}

void Renderer::gather(const Settings &s, const FrameParams &f, const Frustum &fr) {
    for (auto &t : lists) for (auto &l : t) l.clear();
    blobs.clear();
    const float near0 = clampf(s.viewDist * .11f, 13.f, 30.f), near1 = clampf(s.viewDist * .28f, 32.f, 70.f);
    const float maxBush = clampf(s.viewDist * .3f, 28.f, 70.f);
    int reach = int(s.viewDist / CHUNK) + 1;
    int ccx = int((f.cam.x + WORLD_HALF) / CHUNK), ccz = int((f.cam.z + WORLD_HALF) / CHUNK);
    for (int j = std::max(0, ccz - reach); j <= std::min(CHUNKS - 1, ccz + reach); j++)
        for (int i = std::max(0, ccx - reach); i <= std::min(CHUNKS - 1, ccx + reach); i++)
            for (const Plant &p : world->plants[j * CHUNKS + i]) {
                float dx = p.x - f.cam.x, dz = p.z - f.cam.z, d = std::sqrt(dx * dx + dz * dz);
                bool tree = p.type <= SAPLING;
                float maxD = tree ? s.viewDist : p.type == ROCK ? std::min(s.viewDist, 110.f) : p.type == FERN ? maxBush * .6f : maxBush;
                if (d > maxD) continue;
                float h = tree ? 6.f * p.scale : p.scale;
                if (!fr.sphere({p.x, p.y + h, p.z}, (tree ? 8.f : 2.f) * p.scale)) continue;
                Inst in{p.x, p.y, p.z, p.scale, std::cos(p.rot), std::sin(p.rot), p.tint, 0};
                int lod;
                if (tree) lod = d < near0 * (p.scale > 2 ? 4 : 1) ? 0 : d < near1 * (p.scale > 2 ? 3 : 1) ? 1 : 2;
                else lod = d < near0 ? 0 : 1;
                if (p.type == SAPLING && s.viewDist < 100 && lod == 2 && d > 60) continue;
                lists[p.type][lod].push_back(in);
                if (s.shadows == 0 && d < 35 && p.type != FERN) {
                    V3 n = world->normalAt(p.x, p.z);
                    float r = (tree ? 2.6f : .9f) * p.scale;
                    blobs.push_back({p.x, world->heightAt(p.x, p.z), p.z, r, n.x, n.y, n.z, 0});
                }
            }
}

void Renderer::gatherGrass(const Settings &s, const FrameParams &f, const Frustum &fr) {
    grassList.clear();
    if (s.grass <= .01f) return;
    if (grassDensity != s.grass) { grassCells.clear(); grassDensity = s.grass; }
    if (grassCells.size() > 500) grassCells.clear();
    const float cell = 8.f, range = 16.f + 26.f * s.grass, spacing = 1.f / std::sqrt(1.2f + 5.f * s.grass);
    int reach = int(range / cell) + 1;
    int cx = int(std::floor(f.cam.x / cell)), cz = int(std::floor(f.cam.z / cell));
    for (int j = cz - reach; j <= cz + reach; j++)
        for (int i = cx - reach; i <= cx + reach; i++) {
            float mx = (i + .5f) * cell, mz = (j + .5f) * cell;
            float dx = mx - f.cam.x, dz = mz - f.cam.z;
            if (dx * dx + dz * dz > (range + 6) * (range + 6)) continue;
            if (!fr.sphere({mx, world->heightAt(mx, mz), mz}, 9.f)) continue;
            int key = (j + 1024) * 4096 + (i + 1024);
            auto it = grassCells.find(key);
            if (it == grassCells.end()) {
                std::vector<Inst> v;
                Rng r{uint32_t(key)};
                int n = int(cell / spacing);
                for (int b = 0; b < n; b++)
                    for (int a = 0; a < n; a++) {
                        float x = i * cell + (a + r.next()) * spacing, z = j * cell + (b + r.next()) * spacing;
                        float g = world->splatAt(x, z, 3), pick = r.next();
                        if (world->splatAt(x, z, 0) > .15f || pick > g * .85f + .15f) continue;
                        if (World::riverDist(x, z) < World::riverHalfWidth(z) + .2f) continue;
                        float ang = r.range(0, 6.2832f);
                        v.push_back({x, world->heightAt(x, z) - .02f, z, r.range(.6f, 1.15f) * (.6f + .6f * g), std::cos(ang), std::sin(ang), r.next(), 0});
                    }
                it = grassCells.emplace(key, std::move(v)).first;
            }
            grassList.insert(grassList.end(), it->second.begin(), it->second.end());
        }
}

void Renderer::shadowPass(const Settings &s, const FrameParams &f, const M4 *lightVP, const float *radius, const V3 *center) {
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo);
    const GLenum none = GL_NONE;
    glDrawBuffers(1, &none);
    glReadBuffer(GL_NONE);
    glViewport(0, 0, shadowSize, shadowSize);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.f, 4.f);
    for (int c = 0; c < s.shadows; c++) {
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, shadowTex, 0, c);
        glClear(GL_DEPTH_BUFFER_BIT);
        Frustum fr;
        fr.set(lightVP[c]);
        drawTerrain(pTerrainDepth, lightVP[c], fr, center[c], radius[c] + 20, c == 0 ? 0 : 1);
        for (auto &l : casters) l.clear();
        int reach = int((radius[c] + 20) / CHUNK) + 1;
        int ccx = int((center[c].x + WORLD_HALF) / CHUNK), ccz = int((center[c].z + WORLD_HALF) / CHUNK);
        for (int j = std::max(0, ccz - reach); j <= std::min(CHUNKS - 1, ccz + reach); j++)
            for (int i = std::max(0, ccx - reach); i <= std::min(CHUNKS - 1, ccx + reach); i++)
                for (const Plant &p : world->plants[j * CHUNKS + i]) {
                    if (p.type == FERN || (p.type == BUSH && c > 0)) continue;
                    float dx = p.x - center[c].x, dz = p.z - center[c].z, lim = radius[c] + 12 * p.scale;
                    if (dx * dx + dz * dz > lim * lim || !fr.sphere({p.x, p.y + 5 * p.scale, p.z}, 8 * p.scale)) continue;
                    casters[p.type].push_back({p.x, p.y, p.z, p.scale, std::cos(p.rot), std::sin(p.rot), p.tint, 0});
                }
        glUseProgram(pPlantDepth);
        glUniformMatrix4fv(glGetUniformLocation(pPlantDepth, "uVP"), 1, GL_FALSE, lightVP[c].m);
        uni(pPlantDepth, "uFade", 0);
        for (int t = 0; t < PLANT_TYPES; t++) drawInstanced(plant[t][1], casters[t]);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
    (void)f;
}

void Renderer::render(const Settings &s, const FrameParams &f) {
    drawCalls = 0;
    int w = std::max(16, int(screenW * s.renderScale)), h = std::max(16, int(screenH * s.renderScale));
    if (w != rw || h != rh) allocTargets(w, h);
    if (s.shadows != shadowCascades) allocShadow(s.shadows);
    textures.setResolution(s.texSize);
    textures.update();
    if (!atlasA) bakeImpostors();
    if (!impostorsFinal && textures.progress() >= 1.f) { bakeImpostors(); impostorsFinal = true; }

    Env env = environment(f);
    float cp = std::cos(f.pitch);
    V3 fwd{std::sin(f.yaw) * cp, std::sin(f.pitch), -std::cos(f.yaw) * cp};
    const float zn = .12f, zf = 900.f;
    float aspect = float(w) / h, fovY = f.fov * 3.14159f / 180;
    M4 view = lookAt(f.cam, f.cam + fwd, {0, 1, 0});
    M4 vp = perspective(fovY, aspect, zn, zf) * view;

    static const float SPLITS[4][3] = {{0, 0, 0}, {32, 32, 32}, {18, 60, 60}, {13, 34, 85}};
    M4 lightVP[3];
    float radius[3] = {};
    V3 center[3];
    float tanY = std::tan(fovY * .5f), tanX = tanY * aspect;
    for (int c = 0; c < s.shadows; c++) {
        float n = c == 0 ? zn : SPLITS[s.shadows][c - 1], fr = SPLITS[s.shadows][c];
        float mid = (n + fr) * .5f;
        float r = std::sqrt((fr - mid) * (fr - mid) + fr * fr * (tanX * tanX + tanY * tanY));
        r = std::ceil(std::min(r, fr * 1.05f));
        V3 cen = f.cam + fwd * mid;
        // Snap to shadow texels so edges don't shimmer while moving.
        V3 side = normalize(cross(env.light, std::fabs(env.light.y) > .99f ? V3{1, 0, 0} : V3{0, 1, 0}));
        V3 up = cross(side, env.light);
        float texel = 2 * r / shadowSize;
        float a = dot(cen, side), b = dot(cen, up);
        cen = cen + side * (std::floor(a / texel) * texel - a) + up * (std::floor(b / texel) * texel - b);
        center[c] = cen;
        radius[c] = r;
        lightVP[c] = ortho(-r, r, -r, r, 1.f, 260.f) * lookAt(cen + env.light * 130.f, cen, up);
    }

    FrameUbo u{};
    u.viewProj = vp;
    u.invViewProj = inverse(vp);
    u.view = view;
    for (int c = 0; c < 3; c++) u.lightVP[c] = lightVP[c];
    set4(u.cam, f.cam, f.time);
    set4(u.sun, env.light, hdrScale);
    set4(u.sunCol, env.lightColor, f.rain);
    set4(u.split, {SPLITS[s.shadows][0], SPLITS[s.shadows][1], SPLITS[s.shadows][2]}, float(s.shadows));
    float morning = std::exp(-std::pow((f.hour - 6.3f) / 1.4f, 2.f));
    u.fog[0] = .0016f + .022f * f.fog + .007f * f.rain + .004f * morning;
    u.fog[1] = s.viewDist;
    u.fog[2] = f.rain;
    u.fog[3] = env.night;
    set4(u.zenith, env.zenith, 0);
    set4(u.horizon, env.horizon, 0);
    for (int k = 0; k < 9; k++) set4(u.sh[k], env.sh[k], 0);
    glBindBuffer(GL_UNIFORM_BUFFER, ubo);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof u, &u);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, ubo);

    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glActiveTexture(GL_TEXTURE10); glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    if (s.shadows > 0) shadowPass(s, f, lightVP, radius, center);

    if (std::fabs(f.hour - skyStamp) > .08f || std::fabs(f.rain - skyRain) > .05f) {
        updateSkyCube();
        skyStamp = f.hour;
        skyRain = f.rain;
    }
    bindMaterials();
    glActiveTexture(GL_TEXTURE10); glBindTexture(GL_TEXTURE_2D_ARRAY, shadowTex);
    glActiveTexture(GL_TEXTURE11); glBindTexture(GL_TEXTURE_CUBE_MAP, skyCube);
    glActiveTexture(GL_TEXTURE12); glBindTexture(GL_TEXTURE_2D, heightTex);
    glActiveTexture(GL_TEXTURE13); glBindTexture(GL_TEXTURE_2D, splatTex);
    glActiveTexture(GL_TEXTURE14); glBindTexture(GL_TEXTURE_2D, atlasA);
    glActiveTexture(GL_TEXTURE15); glBindTexture(GL_TEXTURE_2D, atlasN);
    glActiveTexture(GL_TEXTURE0);

    Frustum frustum;
    frustum.set(vp);
    gather(s, f, frustum);
    gatherGrass(s, f, frustum);

    glBindFramebuffer(GL_FRAMEBUFFER, sceneFbo);
    glViewport(0, 0, w, h);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    drawTerrain(pTerrain, vp, frustum, f.cam, s.viewDist + 40, 0);
    if (s.shadows == 0 && !blobs.empty()) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        glUseProgram(pBlob);
        glUniformMatrix4fv(glGetUniformLocation(pBlob, "uVP"), 1, GL_FALSE, vp.m);
        glBindVertexArray(blob.vao);
        glBindBuffer(GL_ARRAY_BUFFER, blob.inst);
        glBufferData(GL_ARRAY_BUFFER, blobs.size() * sizeof(Inst), blobs.data(), GL_STREAM_DRAW);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, GLsizei(blobs.size()));
        drawCalls++;
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    glUseProgram(pPlant);
    glUniformMatrix4fv(glGetUniformLocation(pPlant, "uVP"), 1, GL_FALSE, vp.m);
    uni(pPlant, "uFade", 0);
    for (int t = 0; t < PLANT_TYPES; t++)
        for (int l = 0; l < 2; l++) drawInstanced(plant[t][l], lists[t][l]);
    uni(pPlant, "uFade", 16.f + 26.f * s.grass);
    drawInstanced(grass, grassList);

    glUseProgram(pImpostor);
    glUniformMatrix4fv(glGetUniformLocation(pImpostor, "uVP"), 1, GL_FALSE, vp.m);
    for (int t = 0; t < 3; t++) {
        if (lists[t][2].empty()) continue;
        glUniform3f(glGetUniformLocation(pImpostor, "uBounds"), bounds[t].r, bounds[t].lo, bounds[t].hi);
        uni(pImpostor, "uRow", float(t));
        glBindVertexArray(impostorQuad.vao);
        glBindBuffer(GL_ARRAY_BUFFER, impostorQuad.inst);
        glBufferData(GL_ARRAY_BUFFER, lists[t][2].size() * sizeof(Inst), lists[t][2].data(), GL_STREAM_DRAW);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, GLsizei(lists[t][2].size()));
        drawCalls++;
    }

    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glUseProgram(pSky);
    uni(pSky, "uCube", 0);
    full();
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);

    // Copy opaque colour + depth, then draw water that refracts and reflects them.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, sceneFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, copyFbo);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, sceneFbo);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, copyColor);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, copyDepth);
    glUseProgram(pWater);
    glUniformMatrix4fv(glGetUniformLocation(pWater, "uVP"), 1, GL_FALSE, vp.m);
    uni(pWater, "uSSR", s.reflections ? 1.f : 0.f);
    glBindVertexArray(water.vao);
    glDrawElements(GL_TRIANGLES, water.count, GL_UNSIGNED_INT, nullptr);
    drawCalls++;

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glUseProgram(pParticle);
    glUniformMatrix4fv(glGetUniformLocation(pParticle, "uVP"), 1, GL_FALSE, vp.m);
    glBindVertexArray(emptyVao);
    float fx = World::riverX(FALL_Z + 3), fy = World::waterLevel(FALL_Z + 3);
    float fdx = f.cam.x - fx, fdz = f.cam.z - FALL_Z;
    if (fdx * fdx + fdz * fdz < 120 * 120) {
        uni(pParticle, "uMist", 1);
        glUniform3f(glGetUniformLocation(pParticle, "uOrigin"), fx, fy, FALL_Z + 1.5f);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, s.shadows >= 2 ? 90 : 40);
        drawCalls++;
    }
    if (f.rain > .03f) {
        uni(pParticle, "uMist", 0);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, int(f.rain * (s.shadows == 0 ? 900 : 3500)));
        drawCalls++;
    }
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);

    post(s, f, vp, env);
}

void Renderer::post(const Settings &s, const FrameParams &f, const M4 &vp, const Env &env) {
    int w = rw, h = rh;
    float tanY = std::tan(f.fov * 3.14159f / 360), tanX = tanY * w / h;
    glDisable(GL_DEPTH_TEST);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, sceneDepth);
    glActiveTexture(GL_TEXTURE0);

    if (s.ssao) {
        glBindFramebuffer(GL_FRAMEBUFFER, ao.fbo);
        glViewport(0, 0, ao.w, ao.h);
        glUseProgram(pSsao);
        glUniform4f(glGetUniformLocation(pSsao, "uProj"), tanX, tanY, .12f, 900.f);
        full();
    }

    // Project the light to the screen for god rays.
    float strength = 0;
    V3 sp = f.cam + env.light * 500.f;
    float cx = vp.m[0] * sp.x + vp.m[4] * sp.y + vp.m[8] * sp.z + vp.m[12];
    float cy = vp.m[1] * sp.x + vp.m[5] * sp.y + vp.m[9] * sp.z + vp.m[13];
    float cw = vp.m[3] * sp.x + vp.m[7] * sp.y + vp.m[11] * sp.z + vp.m[15];
    if (s.godrays && cw > 0) {
        float nx = cx / cw, ny = cy / cw;
        strength = .032f * (1 - smooth(1.f, 2.f, std::max(std::fabs(nx), std::fabs(ny)))) * (1 - f.rain);
        if (strength > 0) {
            glBindFramebuffer(GL_FRAMEBUFFER, rays.fbo);
            glViewport(0, 0, rays.w, rays.h);
            glUseProgram(pRays);
            glUniform2f(glGetUniformLocation(pRays, "uSunUV"), nx * .5f + .5f, ny * .5f + .5f);
            uni(pRays, "uAspect", float(w) / h);
            full();
        }
    }
    if (strength <= 0) {
        glBindFramebuffer(GL_FRAMEBUFFER, rays.fbo);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    if (s.bloom) {
        GLuint src = sceneColor;
        for (int i = 0; i < 5; i++) {
            glBindTexture(GL_TEXTURE_2D, src);
            GLuint p = compute ? pDownCS : pDown;
            glUseProgram(p);
            uni(p, "uThreshold", i == 0 ? 1.4f : 0.f);
            uni(p, "uScale", hdrScale);
            if (compute) {
                glBindImageTexture(0, bloom[i].tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
                glDispatchCompute((bloom[i].w + 7) / 8, (bloom[i].h + 7) / 8, 1);
                glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_FRAMEBUFFER_BARRIER_BIT);
            } else {
                glBindFramebuffer(GL_FRAMEBUFFER, bloom[i].fbo);
                glViewport(0, 0, bloom[i].w, bloom[i].h);
                full();
            }
            src = bloom[i].tex;
        }
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glUseProgram(pDown);
        uni(pDown, "uThreshold", 0);
        uni(pDown, "uScale", hdrScale);
        for (int i = 4; i > 0; i--) {
            glBindTexture(GL_TEXTURE_2D, bloom[i].tex);
            glBindFramebuffer(GL_FRAMEBUFFER, bloom[i - 1].fbo);
            glViewport(0, 0, bloom[i - 1].w, bloom[i - 1].h);
            full();
        }
        glDisable(GL_BLEND);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, ldr.fbo);
    glViewport(0, 0, w, h);
    glBindTexture(GL_TEXTURE_2D, sceneColor);
    glActiveTexture(GL_TEXTURE14); glBindTexture(GL_TEXTURE_2D, ao.tex);
    glActiveTexture(GL_TEXTURE15); glBindTexture(GL_TEXTURE_2D, rays.tex);
    glActiveTexture(GL_TEXTURE9); glBindTexture(GL_TEXTURE_2D, bloom[0].tex);
    glActiveTexture(GL_TEXTURE0);
    glUseProgram(pComposite);
    glUniform4f(glGetUniformLocation(pComposite, "uFx"), s.ssao, strength, s.bloom, s.volumetric);
    full();

    glBindFramebuffer(GL_READ_FRAMEBUFFER, ldr.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBlitFramebuffer(0, 0, w, h, 0, 0, screenW, screenH, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindVertexArray(0);
}

bool Renderer::capture(std::vector<uint32_t> &out, int &w, int &h) {
    if (!ldr.fbo) return false;
    w = rw;
    h = rh;
    out.resize(size_t(w) * h);
    glBindFramebuffer(GL_FRAMEBUFFER, ldr.fbo);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}
