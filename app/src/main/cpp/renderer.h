#pragma once
#include <array>
#include <unordered_map>
#include "textures.h"
#include "world.h"
#include "meshes.h"

struct Settings {
    int texSize = 1024;
    float renderScale = .7f;
    int shadows = 1;          // 0 = blob shadows, 1..3 = cascades
    bool bloom = true, ssao = false, godrays = false, volumetric = false, reflections = false;
    float grass = .5f;        // 0..1
    float viewDist = 170.f;
};

struct FrameParams {
    V3 cam;
    float yaw = 0, pitch = 0, fov = 68, time = 0, hour = 9, rain = 0, fog = 0;
};

class Renderer {
public:
    void init(const World *world, AssetReader reader, size_t memBudget);
    void resize(int w, int h) { screenW = w; screenH = h; }
    void render(const Settings &s, const FrameParams &f);
    bool capture(std::vector<uint32_t> &rgba, int &w, int &h);

    int glesVersion = 30, drawCalls = 0;
    float loadProgress() const { return textures.progress(); }
    size_t gpuBytes() const { return textures.gpuBytes() + targetBytes + meshBytes + shadowBytes; }
    bool memoryCritical() const { return textures.memoryCritical() || outOfMemory; }
    bool missingAssets() const { return textures.filesMissing() || modelsMissing; }
    int textureSize() const { return textures.loadedSize(); }

private:
    struct Inst { float x, y, z, scale, c, s, tint, pad; };
    struct Part { GLsizei first, count; int material; bool foliage; };
    struct Mesh { GLuint vao = 0, vbo = 0, ibo = 0, inst = 0; GLsizei count = 0; std::vector<Part> parts; };
    struct Target { GLuint fbo = 0, tex = 0; int w = 0, h = 0; };
    struct Env { V3 light, lightColor, zenith, horizon, sh[9]; float night; };

    Mesh upload(const MeshData &m);
    GLuint program(const std::string &vs, const std::string &fs);
    Target makeTarget(int w, int h, GLenum format, GLenum filter);
    void destroy(Target &t);
    void allocTargets(int w, int h);
    void allocShadow(int cascades);
    void buildTerrain();
    void buildWater();
    void bakeImpostors();
    Env environment(const FrameParams &f) const;
    void updateSkyCube();
    void bindMaterials();
    void bindPair(int unit, int material);
    bool loadTree(int type, const std::vector<uint8_t> &file, std::vector<std::string> &names, MeshData (&lods)[2], std::vector<Part> (&parts)[2]);
    void drawInstanced(const Mesh &m, const std::vector<Inst> &list);
    void drawTerrain(GLuint prog, const M4 &vp, const Frustum &fr, V3 center, float range, int minLod);
    void gather(const Settings &s, const FrameParams &f, const Frustum &fr);
    void gatherGrass(const Settings &s, const FrameParams &f, const Frustum &fr);
    void shadowPass(const Settings &s, const FrameParams &f, const M4 *lightVP, const float *radius, const V3 *center);
    void post(const Settings &s, const FrameParams &f, const M4 &viewProj, const Env &env);
    void full() { glBindVertexArray(emptyVao); glDrawArrays(GL_TRIANGLES, 0, 3); drawCalls++; }
    void uni(GLuint p, const char *n, float v) { glUniform1f(glGetUniformLocation(p, n), v); }

    const World *world = nullptr;
    TextureStreamer textures;
    bool floatTargets = false, compute = false, outOfMemory = false, impostorsFinal = false, modelsMissing = false;
    float hdrScale = .25f, skyStamp = -1e9f, skyRain = -1;
    int screenW = 1, screenH = 1, rw = 0, rh = 0, shadowCascades = -1, shadowSize = 1;
    size_t targetBytes = 0, meshBytes = 0, shadowBytes = 0;

    GLuint pTerrain, pTerrainDepth, pPlant, pPlantDepth, pImpostor, pBake, pBlob, pSky, pWater, pParticle,
        pSsao, pRays, pDown, pDownCS = 0, pComposite;
    GLuint ubo = 0, emptyVao = 0, heightTex = 0, splatTex = 0, skyCube = 0, skyFbo = 0;
    GLuint shadowTex = 0, shadowFbo = 0;
    GLuint sceneFbo = 0, sceneColor = 0, sceneDepth = 0, copyFbo = 0, copyColor = 0, copyDepth = 0;
    Target ao, rays, ldr, bloom[5];
    GLuint atlasA = 0, atlasN = 0;
    Mesh plant[PLANT_TYPES][2], grass, water, terrain[3], impostorQuad, blob;
    struct Bounds { float r, lo, hi; } bounds[3];
    std::vector<Inst> lists[PLANT_TYPES][3], grassList, casters[PLANT_TYPES], blobs;
    std::unordered_map<int, std::vector<Inst>> grassCells;
    float grassDensity = -1;
};
