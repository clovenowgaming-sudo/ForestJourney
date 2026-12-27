#include <android/asset_manager_jni.h>
#include <jni.h>
#include <cstdio>
#include <memory>
#include "engine.h"

// Every function here is called on the GL thread only.
namespace {
std::unique_ptr<Engine> engine;
jobject assetRef = nullptr;
}

#define JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_com_vinzgd_forestjourney_Native_##name

JNI(void, create)(JNIEnv *env, jobject, jobject assets, jint budgetMb) {
    if (engine) return;
    assetRef = env->NewGlobalRef(assets);
    AAssetManager *am = AAssetManager_fromJava(env, assetRef);
    engine = std::make_unique<Engine>([am](const std::string &name, size_t off, size_t len) {
        std::vector<uint8_t> out;
        AAsset *a = AAssetManager_open(am, name.c_str(), AASSET_MODE_RANDOM);
        if (!a) return out;
        size_t total = size_t(AAsset_getLength64(a));
        if (off < total) {
            if (!len || len > total - off) len = total - off;
            AAsset_seek64(a, off64_t(off), SEEK_SET);
            out.resize(len);
            size_t got = 0;
            while (got < len) {
                int r = AAsset_read(a, out.data() + got, len - got);
                if (r <= 0) break;
                got += size_t(r);
            }
            out.resize(got);
        }
        AAsset_close(a);
        return out;
    }, size_t(budgetMb) << 20);
}

JNI(void, surfaceCreated)(JNIEnv *, jobject) { if (engine) engine->surfaceCreated(); }
JNI(void, resize)(JNIEnv *, jobject, jint w, jint h) { if (engine) engine->resize(w, h); }

// [texSize, renderScale, shadows, bloom, ssao, godrays, volumetric, reflections, grass, viewDist]
JNI(void, settings)(JNIEnv *env, jobject, jfloatArray arr) {
    float v[10];
    if (!engine || env->GetArrayLength(arr) < 10) return;
    env->GetFloatArrayRegion(arr, 0, 10, v);
    Settings s;
    s.texSize = int(v[0]);
    s.renderScale = clampf(v[1], .5f, 1.f);
    s.shadows = int(clampf(v[2], 0, 3));
    s.bloom = v[3] > .5f;
    s.ssao = v[4] > .5f;
    s.godrays = v[5] > .5f;
    s.volumetric = v[6] > .5f;
    s.reflections = v[7] > .5f;
    s.grass = clampf(v[8], 0, 1);
    s.viewDist = clampf(v[9], 60, 350);
    engine->setSettings(s);
}

JNI(void, command)(JNIEnv *, jobject, jint id, jfloat v) { if (engine) engine->command(id, v); }
JNI(void, restore)(JNIEnv *, jobject, jfloat x, jfloat z, jfloat yaw, jfloat hour, jint found) {
    if (engine) engine->restore(x, z, yaw, hour, found);
}

JNI(void, frame)(JNIEnv *env, jobject, jfloat dt, jfloat mx, jfloat my, jfloat lx, jfloat ly, jboolean jump,
                 jboolean run, jfloatArray out) {
    if (!engine) return;
    Input in{mx, my, lx, ly, jump == JNI_TRUE, run == JNI_TRUE};
    float st[S_COUNT] = {};
    engine->frame(dt, in, st);
    env->SetFloatArrayRegion(out, 0, std::min<int>(S_COUNT, env->GetArrayLength(out)), st);
}

// Returns {width, height, pixels...} of the last rendered frame.
JNI(jintArray, capture)(JNIEnv *env, jobject) {
    std::vector<uint32_t> px;
    int w = 0, h = 0;
    if (!engine || !engine->capture(px, w, h)) return nullptr;
    jintArray arr = env->NewIntArray(w * h + 2);
    if (!arr) return nullptr;
    jint head[2] = {w, h};
    env->SetIntArrayRegion(arr, 0, 2, head);
    env->SetIntArrayRegion(arr, 2, w * h, reinterpret_cast<const jint *>(px.data()));
    return arr;
}
