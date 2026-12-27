#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include "gfx.h"

enum Material { MAT_FOREST, MAT_PATH, MAT_ROCK, MAT_LEAF, MAT_GRASS, MAT_COUNT };

// Progressive texture streaming: coarse mips first, then finer ones within a per-frame upload budget.
class TextureStreamer {
public:
    ~TextureStreamer();
    void init(AssetReader reader, bool astc, size_t budgetBytes, const std::vector<std::string> &extra);
    void setResolution(int size);
    void update();                              // GL thread, once per frame
    GLuint albedo(int m) const { return slots[m * 2].shown; }   // m >= MAT_COUNT: extra names
    GLuint nra(int m) const { return slots[m * 2 + 1].shown; }
    float progress() const;
    size_t gpuBytes() const { return bytes; }
    bool memoryCritical() const { return critical; }
    bool filesMissing() const { return missing; }
    int loadedSize() const;                     // smallest resolution currently on screen

private:
    struct Slot {
        GLuint shown = 0, loading = 0;
        size_t shownBytes = 0, loadingBytes = 0;
        int shownSize = 0, loadingSize = 0, levels = 0, pending = 0;
        uint32_t generation = 0;
    };
    struct Job { int slot; uint32_t gen; std::string file; size_t off, len; int level, size; };
    struct Done { Job job; std::vector<uint8_t> data; };

    void start(int slot, int size);
    void run();

    AssetReader read;
    bool astc = false, critical = false, missing = false, quit = false;
    size_t budget = 0, bytes = 0;
    int totalPending = 0, totalQueued = 0, resolution = 0;
    std::vector<std::string> names;
    std::vector<Slot> slots;                    // albedo, nra for each name
    std::vector<uint32_t> formats;
    std::deque<Job> jobs;
    std::deque<Done> done;
    std::mutex mutex;
    std::condition_variable cv;
    std::thread worker;
};
