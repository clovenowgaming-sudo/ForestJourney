#pragma once
#include <memory>
#include "renderer.h"

struct Input { float moveX = 0, moveY = 0, lookX = 0, lookY = 0; bool jump = false, run = false; };

// Indices of the float array handed to the UI each frame (mirrored in GameView.kt).
enum State { S_FPS, S_GLES, S_MEM, S_SURFACE, S_WATER, S_FALL, S_RAIN, S_HOUR, S_SPEED, S_FOUND, S_NEWSPOT,
             S_LOAD, S_MEMCRIT, S_X, S_Y, S_Z, S_YAW, S_STEPS, S_PITCH, S_MISSING, S_TEX, S_COUNT };
enum Command { C_HOUR, C_RAIN, C_FOG, C_PHOTO, C_FOV, C_CYCLE };

class Engine {
public:
    Engine(AssetReader reader, size_t memBudget);
    void surfaceCreated();
    void resize(int w, int h);
    void setSettings(const Settings &s) { settings = s; }
    void command(int id, float value);
    void restore(float x, float z, float yaw, float hour, int found);
    void frame(float dt, const Input &in, float *state);
    bool capture(std::vector<uint32_t> &px, int &w, int &h) { return renderer && renderer->capture(px, w, h); }

private:
    void update(float dt, const Input &in);

    AssetReader reader;
    size_t budget;
    World world;
    std::unique_ptr<Renderer> renderer;
    Settings settings;
    FrameParams params;
    V3 pos, photoPos;
    float velY = 0, speed = 0, stride = 0, bob = 0, rainTarget = 0, fogTarget = 0, autoRain = 120, fps = 30, photoFov = 68;
    int rainMode = -1, found = 0, newSpot = -1, steps = 0, width = 1, height = 1;
    bool onGround = true, photo = false, cycle = true;
    Rng weather{42};
};
