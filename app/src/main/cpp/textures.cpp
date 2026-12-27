#include "textures.h"
#include <cstring>
#include "vmath.h"

static const char *kNames[MAT_COUNT] = {"forest", "path", "rock", "leaf", "grass"};

static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

TextureStreamer::~TextureStreamer() {
    { std::lock_guard<std::mutex> l(mutex); quit = true; }
    cv.notify_all();
    if (worker.joinable()) worker.join();
}

void TextureStreamer::init(AssetReader reader, bool useAstc, size_t budgetBytes, const std::vector<std::string> &extra) {
    names.assign(kNames, kNames + MAT_COUNT);
    names.insert(names.end(), extra.begin(), extra.end());
    slots.resize(names.size() * 2);
    formats.resize(names.size() * 2);
    read = std::move(reader);
    astc = useAstc;
    budget = budgetBytes;
    worker = std::thread([this] { run(); });
}

void TextureStreamer::run() {
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> l(mutex);
            // Keep only a few decoded mips waiting so RAM use stays flat.
            cv.wait(l, [this] { return quit || (!jobs.empty() && done.size() < 3); });
            if (quit) return;
            job = jobs.front();
            jobs.pop_front();
        }
        auto data = read(job.file, job.off, job.len);
        std::lock_guard<std::mutex> l(mutex);
        done.push_back({std::move(job), std::move(data)});
    }
}

void TextureStreamer::setResolution(int size) {
    if (size == resolution) return;
    resolution = size;
    critical = false;
    {
        std::lock_guard<std::mutex> l(mutex);
        jobs.clear();
        done.clear();
    }
    totalPending = totalQueued = 0;
    for (int s = 0; s < int(slots.size()); s++) {
        Slot &sl = slots[s];
        sl.generation++;
        if (sl.loading && sl.loading != sl.shown) { glDeleteTextures(1, &sl.loading); bytes -= sl.loadingBytes; }
        sl.loading = 0;
        sl.loadingBytes = 0;
        sl.pending = 0;
        start(s, size);
    }
    cv.notify_all();
}

static void sampling(GLuint tex) {
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
}

void TextureStreamer::start(int s, int size) {
    Slot &sl = slots[s];
    std::string file = "tex/" + names[s / 2] + ((s & 1) ? "_n." : "_a.") + (astc ? "astc" : "etc2") + ".fjt";
    auto head = read(file, 0, 16);
    // No substitute textures: a missing or damaged file is reported to the player.
    if (head.size() < 16 || memcmp(head.data(), "FJT1", 4) != 0) { missing = true; LOGE("missing %s", file.c_str()); return; }
    uint32_t fmt = u32(&head[4]), full = u32(&head[8]), mips = u32(&head[12]);
    auto table = read(file, 16, mips * 8);
    if (table.size() < mips * 8) { missing = true; return; }
    uint32_t skip = 0;
    while (skip + 1 < mips && (full >> skip) > uint32_t(size)) skip++;
    auto total = [&](uint32_t first) { size_t t = 0; for (uint32_t m = first; m < mips; m++) t += u32(&table[m * 8 + 4]); return t; };
    while (skip + 1 < mips && (full >> skip) > 256 && bytes + total(skip) > budget) { skip++; critical = true; }
    int target = int(full >> skip);
    if (sl.shown && sl.shownSize == target) return;

    glGenTextures(1, &sl.loading);
    sampling(sl.loading);
    sl.levels = int(mips - skip);
    glTexStorage2D(GL_TEXTURE_2D, sl.levels, fmt, target, target);
    if (glGetError() == GL_OUT_OF_MEMORY) {
        glDeleteTextures(1, &sl.loading);
        sl.loading = 0;
        critical = true;
        return;
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, sl.levels - 1);
    sl.loadingBytes = total(skip);
    sl.loadingSize = target;
    bytes += sl.loadingBytes;
    formats[s] = fmt;
    sl.pending = sl.levels;
    totalPending += sl.levels;
    totalQueued += sl.levels;
    std::lock_guard<std::mutex> l(mutex);
    std::vector<Job> first;
    for (int level = sl.levels - 1; level >= 0; level--) {
        uint32_t m = skip + uint32_t(level);
        Job j{s, sl.generation, file, u32(&table[m * 8]), u32(&table[m * 8 + 4]), level, std::max(1, target >> level)};
        if (j.size <= 128) first.push_back(j); else jobs.push_back(j);
    }
    // Small mips of every texture jump the queue (coarsest first) so something is visible immediately.
    jobs.insert(jobs.begin(), first.begin(), first.end());
}

void TextureStreamer::update() {
    size_t uploaded = 0;
    while (uploaded < 2 * 1024 * 1024) {
        Done d;
        {
            std::lock_guard<std::mutex> l(mutex);
            if (done.empty()) break;
            d = std::move(done.front());
            done.pop_front();
        }
        cv.notify_all();
        Slot &sl = slots[d.job.slot];
        if (d.job.gen != sl.generation || !sl.loading) continue;
        sl.pending--;
        totalPending--;
        if (d.data.size() != d.job.len) { LOGE("short read %s", d.job.file.c_str()); critical = true; continue; }
        glBindTexture(GL_TEXTURE_2D, sl.loading);
        glCompressedTexSubImage2D(GL_TEXTURE_2D, d.job.level, 0, 0, d.job.size, d.job.size,
                                  formats[d.job.slot], GLsizei(d.data.size()), d.data.data());
        if (glGetError() == GL_OUT_OF_MEMORY) critical = true;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, d.job.level);
        uploaded += d.data.size();
        // Swap once the new texture is at least as sharp as what is on screen.
        if (sl.loading != sl.shown && (d.job.size >= sl.shownSize || d.job.level == 0)) {
            if (sl.shown) { glDeleteTextures(1, &sl.shown); bytes -= sl.shownBytes; }
            sl.shown = sl.loading;
            sl.shownBytes = sl.loadingBytes;
        }
        if (sl.shown == sl.loading) sl.shownSize = d.job.size;
        if (d.job.level == 0) { sl.loading = 0; sl.loadingBytes = 0; }
    }
}

int TextureStreamer::loadedSize() const {
    int smallest = 1 << 20;
    for (const Slot &s : slots) smallest = std::min(smallest, s.shownSize);
    return smallest;
}

float TextureStreamer::progress() const {
    return totalQueued ? 1.f - float(totalPending) / float(totalQueued) : 1.f;
}
