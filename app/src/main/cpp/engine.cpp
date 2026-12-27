#include "engine.h"

Engine::Engine(AssetReader r, size_t memBudget) : reader(std::move(r)), budget(memBudget) {
    world.generate();
    restore(World::riverX(40) + 20, 46, -.6f, 8.5f, 0);
}

void Engine::surfaceCreated() {
    // A new EGL context invalidates every GL handle, so simply start a fresh renderer.
    renderer = std::make_unique<Renderer>();
    renderer->init(&world, reader, budget);
    renderer->resize(width, height);
}

void Engine::resize(int w, int h) {
    width = w;
    height = h;
    if (renderer) renderer->resize(w, h);
}

void Engine::restore(float x, float z, float yaw, float hour, int foundMask) {
    pos = {clampf(x, -390, 390), 0, clampf(z, -390, 390)};
    pos.y = world.heightAt(pos.x, pos.z);
    params.yaw = yaw;
    params.hour = hour;
    found = foundMask;
}

void Engine::command(int id, float v) {
    switch (id) {
        case C_HOUR: params.hour = v; break;
        case C_RAIN: rainMode = int(v); break;     // -1 automatic, 0 off, 1 on
        case C_FOG: fogTarget = v; break;
        case C_PHOTO:
            photo = v > .5f;
            photoPos = pos + V3{0, 1.68f, 0};
            break;
        case C_FOV: photoFov = v; break;
        case C_CYCLE: cycle = v > .5f; break;
    }
}

void Engine::update(float dt, const Input &in) {
    params.yaw += in.lookX;
    params.pitch = clampf(params.pitch + in.lookY, -1.45f, 1.45f);
    V3 fwd{std::sin(params.yaw), 0, -std::cos(params.yaw)}, right{std::cos(params.yaw), 0, std::sin(params.yaw)};

    if (photo) {   // free camera, time frozen for the player
        float cp = std::cos(params.pitch);
        V3 dir{fwd.x * cp, std::sin(params.pitch), fwd.z * cp};
        V3 next = photoPos + (dir * in.moveY + right * in.moveX) * (8 * dt);
        if (in.jump) next.y += 4 * dt;
        V3 d = next - (pos + V3{0, 1.68f, 0});
        if (length(d) > 40) next = pos + V3{0, 1.68f, 0} + normalize(d) * 40.f;
        next.y = std::max(next.y, world.heightAt(next.x, next.z) + .3f);
        photoPos = next;
        speed = 0;
        return;
    }

    float wl = world.waterAt(pos.x, pos.z);
    float depth = std::max(0.f, wl - pos.y);
    float maxSpeed = (in.run ? 6.5f : 3.f) * (1 - clampf(depth * .45f, 0, .55f));
    V3 move = fwd * in.moveY + right * in.moveX;
    float len = length(move);
    if (len > 1) move = move * (1 / len);
    move = move * maxSpeed;
    // Resolve each axis separately so the player slides along obstacles.
    float oldX = pos.x, oldZ = pos.z;
    for (int axis = 0; axis < 2; axis++) {
        float nx = pos.x + (axis == 0 ? move.x * dt : 0), nz = pos.z + (axis == 1 ? move.z * dt : 0);
        float dist = std::fabs(nx - pos.x) + std::fabs(nz - pos.z);
        if (dist <= 0) continue;
        float rise = world.heightAt(nx, nz) - std::max(pos.y, world.heightAt(pos.x, pos.z));
        if (rise > dist * 1.25f + .02f && onGround) continue;
        if (world.heightAt(nx, nz) > pos.y + .5f) continue;
        if (world.blocked(nx, nz, .3f) && !world.blocked(pos.x, pos.z, .3f)) continue;
        if (std::fabs(nx) > 390 || std::fabs(nz) > 390) continue;
        pos.x = nx;
        pos.z = nz;
    }
    float moved = std::sqrt((pos.x - oldX) * (pos.x - oldX) + (pos.z - oldZ) * (pos.z - oldZ));
    speed = moved / std::max(dt, 1e-4f);

    float ground = world.heightAt(pos.x, pos.z);
    if (onGround && in.jump) { velY = 5.2f; onGround = false; }
    velY -= 14.f * dt;
    pos.y += velY * dt;
    if (pos.y <= ground || (onGround && velY <= 0 && pos.y - ground < .45f)) {
        if (!onGround) steps++;
        pos.y = ground;
        velY = 0;
        onGround = true;
    } else {
        onGround = false;
    }
    if (onGround && moved > 0) {
        stride += moved;
        bob += moved * 2.9f;
        float len2 = in.run ? 1.5f : 1.05f;
        if (stride > len2) { stride -= len2; steps++; }
    }

    for (int i = 0; i < SPOT_COUNT; i++) {
        float dx = pos.x - world.spots[i].x, dz = pos.z - world.spots[i].z;
        if (!(found & (1 << i)) && dx * dx + dz * dz < 9 * 9) {
            found |= 1 << i;
            newSpot = i;
        }
    }
}

void Engine::frame(float dt, const Input &in, float *st) {
    dt = clampf(dt, 0, .25f);
    if (dt > 0) fps = mixf(fps, 1 / dt, .08f);
    float step = std::min(dt, .1f);
    newSpot = -1;
    update(step, in);
    params.time += step;
    if (cycle && !photo) params.hour = std::fmod(params.hour + step / 50.f, 24.f);   // 20 minute day
    if (rainMode < 0) {
        autoRain -= step;
        if (autoRain <= 0) {
            rainTarget = rainTarget > 0 ? 0.f : 1.f;
            autoRain = rainTarget > 0 ? weather.range(45, 100) : weather.range(180, 360);
        }
    } else {
        rainTarget = float(rainMode);
    }
    params.rain += clampf(rainTarget - params.rain, -step / 6, step / 6);
    params.fog += clampf(fogTarget - params.fog, -step / 2, step / 2);

    if (photo) {
        params.cam = photoPos;
        params.fov = photoFov;
    } else {
        float amp = clampf(speed / 6.5f, 0, 1);
        params.cam = pos + V3{0, 1.68f + std::sin(bob * 2) * .045f * amp, 0};
        params.fov = 68 + 5 * clampf((speed - 3.5f) / 3, 0, 1);
    }
    if (renderer) renderer->render(settings, params);

    float wl = world.waterAt(pos.x, pos.z);
    float surface = 0;
    if (wl > pos.y + .02f) surface = 3;
    else if (world.splatAt(pos.x, pos.z, 0) > .5f) surface = 1;
    else if (world.splatAt(pos.x, pos.z, 1) > .55f) surface = 2;
    float fx = pos.x - World::riverX(FALL_Z), fz = pos.z - FALL_Z;
    st[S_FPS] = fps;
    st[S_GLES] = renderer ? float(renderer->glesVersion) : 30;
    st[S_MEM] = renderer ? renderer->gpuBytes() / 1048576.f : 0;
    st[S_SURFACE] = surface;
    st[S_WATER] = std::max(0.f, World::riverDist(pos.x, pos.z) - World::riverHalfWidth(pos.z));
    st[S_FALL] = std::sqrt(fx * fx + fz * fz);
    st[S_RAIN] = params.rain;
    st[S_HOUR] = params.hour;
    st[S_SPEED] = speed;
    st[S_FOUND] = float(found);
    st[S_NEWSPOT] = float(newSpot);
    st[S_LOAD] = renderer ? renderer->loadProgress() : 0;
    st[S_MEMCRIT] = renderer && renderer->memoryCritical() ? 1.f : 0.f;
    st[S_X] = pos.x;
    st[S_Y] = pos.y;
    st[S_Z] = pos.z;
    st[S_YAW] = params.yaw;
    st[S_STEPS] = float(steps);
    st[S_PITCH] = params.pitch;
    st[S_MISSING] = renderer && renderer->missingAssets() ? 1.f : 0.f;
    st[S_TEX] = renderer ? float(renderer->textureSize()) : 0;
}
