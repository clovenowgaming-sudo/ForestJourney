#pragma once
#include <GLES3/gl32.h>
#include <functional>
#include <string>
#include <vector>
#include <cstdint>

#ifdef __ANDROID__
#include <android/log.h>
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "ForestJourney", __VA_ARGS__)
#else
#include <cstdio>
#define LOGE(...) (fprintf(stderr, __VA_ARGS__), fputc('\n', stderr))
#endif

// Reads `len` bytes at `off` from an asset (len==0 means whole file). Empty on failure. Thread safe.
using AssetReader = std::function<std::vector<uint8_t>(const std::string &, size_t off, size_t len)>;
