// Pair the engine's two full outer iterations at the camera boundary.
// The scheduler owns world time. The renderer and presenter consume immutable
// frame tags because their callbacks may move between workers.
#include "eyes.h"
#include "eye_camera.h"
#include "settings.h"
#include "graphics.h"
#include "dlss.h"
#include "log.h"
#include <windows.h>
#include <MinHook.h>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string_view>
#include "clock_pair.h"
#include "jackson_eyes.h"

namespace eyes {
namespace {
constexpr bool partOne = std::string_view(MOD_ID) == "firefly";
constexpr size_t capacity = 32;
std::mutex mutex;
std::atomic<bool> installed;
std::atomic<const char *> problem{"Camera hooks unavailable on this game build"};
bool trace, zeroPair, shiftOnly, pulse, self;
struct Tags {
    std::array<Frame, capacity> ring{}, pending{};
    uint64_t nextPair{};
    Frame last{};
    size_t head{}, size{};
    bool published{};
    uint64_t publishedNumber{};
    void clear() {
        last = {};
        ring = {};
        pending = {};
        size = head = 0;
        published = false;
    }
    Frame lookup(uint64_t id) const {
        auto f = ring[id % capacity];
        return f.number == id ? f : Frame{id};
    }
} tags;
bool enabled(const settings::Settings &s) {
    return s.enabled && s.independent && s.separation > 0 && installed.load() &&
           !graphics::fsrFrameGeneration() && dlss::stereoCompatible();
}
void invalidate(uint64_t number, const char *reason) {
    std::lock_guard lock(mutex);
    auto f = tags.lookup(number);
    if (!f.stereo)
        return;
    for (auto &t : tags.ring)
        if (t.pair == f.pair)
            t.stereo = false;
    for (auto &t : tags.pending)
        if (t.pair == f.pair)
            t.stereo = false;
    if (tags.last.pair == f.pair)
        tags.last = {};
    problem = reason;
}

// The two games share the camera structure and callback ABI. Validate the
// PE and complete routines before writing camera data, with no guessed offsets.
BYTE *image;
struct Site {
    unsigned rva, length, hash;
    bool matches() const {
        uint32_t h = 2166136261u;
        for (unsigned i = 0; i < length; ++i)
            h = (h ^ image[rva + i]) * 16777619u;
        return h == hash;
    }
};
struct Layout {
    DWORD timestamp, size;
    Site setter, prepare, constants, rebuild, current, prior, job;
    DWORD currentCall, priorCall;
    DWORD camera, previous;
};
constexpr Layout firefly{0x685bebe1,
                         0x8451000,
                         {0x1f0d9e0, 0xe4, 0x56f2e651},
                         {0x11c4ecc, 0x2b46, 0x9d41be4e},
                         {0x1ef0604, 0x12d6, 0x3eb67f8e},
                         {0x1f0b070, 0x48d, 0xa4d1925f},
                         {0x1f0c444, 0x45, 0xb6ed8d50},
                         {0x1f0c57c, 0x45, 0x932a665f},
                         {0x3b3e44, 0x9b, 0x5e7d3b7c},
                         0x1f28d8e,
                         0x1f28d96,
                         0x13758,
                         0x65821e0};
constexpr Layout partTwo{0x687df976,
                         0x9a68000,
                         {0x13920a0, 0xe2, 0x0388784f},
                         {0x2a1440, 0x361a, 0x8a512997},
                         {0x132baf0, 0x111a, 0x46ef394b},
                         {0x138ea80, 0x6fe, 0x0545a862},
                         {0x1390570, 0x48, 0xac319ca2},
                         {0x1390750, 0x48, 0xb77822c3},
                         {0x12d5680, 0xa3, 0xf9d9daca},
                         0x1346de7,
                         0x1346def,
                         0x13530,
                         0x824c3a0};
constexpr auto layout = partOne ? firefly : partTwo;
struct RenderFrame {
    uint64_t number;
    BYTE body[layout.camera - 8];
    Camera *camera[2];
};
static_assert(offsetof(RenderFrame, camera) == layout.camera);
using Setter = void (*)(unsigned, const Camera *);
using Prepare = void (*)(RenderFrame *);
using Constants = void (*)(void *, const RenderFrame *, void *, void *, void *);
Setter setter;
Prepare prepare;
Constants constants;
Rebuild rebuild;
struct Pose {
    uint64_t number{}, pair{};
    Camera camera{};
};
std::mutex cameraMutex;
Pose center, history[2];
std::array<Pose, capacity> poses{};
// The global camera can already refer to the next frame when the renderer
// asks for Streamline transforms. Snapshot both transforms for this job.
using Getter = const Camera *(*)();
Getter current, prior;
thread_local Camera slCurrent, slPrevious;
thread_local bool slReady;
const Camera *getCurrent() {
    if (__builtin_return_address(0) == image + layout.currentCall) {
        slReady = false;
        auto f = render();
        if (trace && installed) {
            auto job = reinterpret_cast<const RenderFrame *(*)()>(image + layout.job.rva)();
            modLog("pair-job frame=%llu source=%llu", f.number, job ? job->number : UINT64_MAX);
        }
        if (f.stereo) {
            std::lock_guard lock(cameraMutex);
            const auto &pose = poses[f.number % capacity];
            if (pose.number == f.number && pose.pair == f.pair) {
                const auto &prev = poses[(f.number - 2) % capacity];
                slCurrent = pose.camera;
                slPrevious =
                    (!self && !f.reset && prev.number + 2 == f.number && prev.pair + 1 == f.pair)
                        ? prev.camera
                        : slCurrent;
                slReady = true;
                return &slCurrent;
            }
        }
    }
    return current();
}
const Camera *getPrior() {
    if (__builtin_return_address(0) == image + layout.priorCall && slReady) {
        slReady = false;
        return &slPrevious;
    }
    return prior();
}
void setCamera(unsigned slot, const Camera *source) {
    if (slot || !installed || !source)
        return setter(slot, source);
    uint64_t number;
    if constexpr (partOne)
        number = *reinterpret_cast<const uint64_t *>(image + 0x3650bb0);
    else
        number = jackson::frameNumber();
    auto f = frame(number);
    if (!f.stereo)
        return setter(slot, source);
    Camera original;
    bool cut, wrong;
    {
        std::lock_guard lock(cameraMutex);
        cut = jumped(center.camera, *source);
        if (!f.eye)
            center = {number, f.pair, *source};
        wrong = center.pair != f.pair || (f.eye && cut);
        original = center.camera;
    }
    if (wrong) {
        invalidate(number, "Camera cut between views");
        return setter(slot, source);
    }
    if (cut && !f.reset) {
        std::lock_guard lock(mutex);
        if (tags.last.pair == f.pair)
            tags.last.reset = true;
        tags.ring[number % capacity].reset = f.reset = true;
    }
    Camera shifted = original;
    auto m = lens(f, original.projection[0]);
    if (shiftOnly)
        m.distance = 0;
    if (pulse)
        m = {number % 4 == 1 ? .032f : 0.f, 0.f};
    if (!offset(shifted, f, rebuild, m)) {
        invalidate(number, "Waiting for a perspective camera.");
        return setter(slot, source);
    }
    // Setter updates the published camera arrays. Replace its cross-eye
    // previous pose before frame preparation consumes it.
    setter(slot, &shifted);
    uint64_t previous = 0;
    {
        std::lock_guard lock(cameraMutex);
        auto &prior = history[f.eye];
        bool continuous = !self && !f.reset && prior.pair + 1 == f.pair && prior.number + 2 == number;
        *reinterpret_cast<Camera *>(image + layout.previous) = continuous ? prior.camera : shifted;
        if (continuous)
            previous = prior.number;
        poses[number % capacity] = prior = {number, f.pair, shifted};
    }
    if (trace || f.pair <= 3 || !(number % 600)) {
        modLog("pair-camera frame=%llu pair=%llu eye=%u reset=%u center=%.8g,%.8g,%.8g "
               "origin=%.8g,%.8g,%.8g offset=%.8g p00=%.8g p20=%.8g p21=%.8g shift=%.8g prior=%llu "
               "near=%.6g far=%.6g axis=%.8g,%.8g,%.8g",
               number, f.pair, f.eye, unsigned(f.reset), original.position.x, original.position.y,
               original.position.z, shifted.position.x, shifted.position.y, shifted.position.z,
               m.distance, shifted.projection[0], shifted.projection[8], shifted.projection[9], m.shift,
               previous, shifted.nearZ, shifted.farZ, shifted.axisZ.x, shifted.axisZ.y, shifted.axisZ.z);
    }
}
void prepareFrame(RenderFrame *record) {
    prepare(record);
    if (!installed || !record)
        return;
    if constexpr (partOne)
        gameclock::prepared(record);
    else
        jackson::prepared(record);
    auto f = frame(record->number);
    if (!f.stereo)
        return;
    std::lock_guard lock(cameraMutex);
    auto &pose = poses[f.number % capacity];
    auto *camera = record->camera[0];
    if (!camera || pose.number != f.number || pose.pair != f.pair) {
        invalidate(f.number, "Eye camera unavailable during preparation");
        return;
    }
    // Use the engine's private frame copy, preserving any non-matrix state
    // added by preparation. Restore the lens shift if a rebuild replaced it.
    if (camera->projection[8] != pose.camera.projection[8] ||
        camera->projection[9] != pose.camera.projection[9]) {
        auto dx = pose.camera.projection[8] - camera->projection[8];
        auto dy = pose.camera.projection[9] - camera->projection[9];
        shear(camera->projection, dx, dy);
        shear(camera->worldToClip, dx, dy);
        shear(camera->relativeToClip, dx, dy);
    }
}
void setup(void *dst, const RenderFrame *record, void *a, void *b, void *c) {
    if (record)
        publish(record->number);
    constants(dst, record, a, b, c);
    if (!record || !installed)
        return;
    const auto f = frame(record->number);
    if (!f.stereo || !record->camera[0] || !dst)
        return;
    std::lock_guard lock(cameraMutex);
    auto &prev = poses[(f.number - 2) % capacity];
    auto &now = *record->camera[0];
    const auto &old = (!self && !f.reset && prev.number + 2 == f.number && prev.pair + 1 == f.pair)
                          ? prev.camera
                          : now;
    std::memcpy(static_cast<BYTE *>(dst) + 0x3d0, &old.position, sizeof(Vec));
    if (trace)
        modLog("pair-constants frame=%llu eye=%u origin=%.7g,%.7g,%.7g p20=%.8g stable=%.8g other=%.8g "
               "vp=%.8g,%.8g,%.8g,%.8g lens=%.8g,%.8g",
               f.number, f.eye, now.position.x, now.position.y, now.position.z, now.projection[8],
               now.stableProjection[8], now.otherProjection[8], now.worldToClip[0], now.worldToClip[4],
               now.worldToClip[8], now.worldToClip[12], now.lensTransform.z, now.lensTransform.w);
}
template <typename F> bool hook(Site site, F replacement, F &original) {
    auto status = MH_CreateHook(image + site.rva, reinterpret_cast<void *>(replacement),
                                reinterpret_cast<void **>(&original));
    if (status == MH_OK)
        status = MH_EnableHook(image + site.rva);
    if (status != MH_OK)
        modLog("camera hook %x: %s", site.rva, MH_StatusToString(status));
    return status == MH_OK;
}
// Lab only: trace the per-pass view and projection matrices as they are
// bound to material constant buffers, independently of the scene camera.
using Material = void (*)(uint64_t, uint64_t, unsigned, unsigned, const BYTE *, unsigned, unsigned,
                          uint8_t);
Material material;
void writeMaterial(uint64_t flags, uint64_t dst, unsigned slot, unsigned size, const BYTE *src,
                   unsigned offset, unsigned stride, uint8_t kind) {
    if (!kind && size >= 64 && src && (slot == 64 || slot == 1488)) {
        float m[16];
        std::memcpy(m, src + offset, sizeof(m));
        if (std::abs(m[0]) > .01f && m[15] != 1.f) {
            auto job = reinterpret_cast<const RenderFrame *(*)()>(image + layout.job.rva)();
            if (job && job->number % 120 < 5)
                modLog(
                    "pair-material frame=%llu slot=%u offset=%u bytes=%u x=%.8g,%.8g,%.8g,%.8g p20=%.8g",
                    job->number, slot, offset, size, m[0], m[1], m[2], m[3], m[8]);
        }
    }
    material(flags, dst, slot, size, src, offset, stride, kind);
}
bool installCameras() {
    image = reinterpret_cast<BYTE *>(GetModuleHandleW(nullptr));
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(image);
    auto pe = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(image + dos->e_lfanew);
    if (pe->FileHeader.TimeDateStamp != layout.timestamp ||
        pe->OptionalHeader.SizeOfImage != layout.size)
        return false;
    for (auto site : {layout.setter, layout.prepare, layout.constants, layout.rebuild, layout.current,
                      layout.prior, layout.job}) {
        if (!site.matches()) {
            modLog("Independent camera checksum mismatch at %x", site.rva);
            return false;
        }
    }
    auto calls = [](DWORD end, Site target) {
        int32_t rel;
        std::memcpy(&rel, image + end - 4, sizeof(rel));
        return image[end - 5] == 0xe8 && end + rel == target.rva;
    };
    if (!calls(layout.currentCall, layout.current) || !calls(layout.priorCall, layout.prior))
        return false;
    rebuild = reinterpret_cast<Rebuild>(image + layout.rebuild.rva);
    if (trace && partOne) {
        constexpr Site pass{0x1efe95c, 0xd0, 0xd752db01};
        if (pass.matches())
            hook(pass, writeMaterial, material);
    }
    return hook(layout.setter, setCamera, setter) && hook(layout.prepare, prepareFrame, prepare) &&
           hook(layout.constants, setup, constants) && hook(layout.current, getCurrent, current) &&
           hook(layout.prior, getPrior, prior);
}
bool labFlag(const char *name) {
    char buf[2]{};
    return GetEnvironmentVariableA("QUIVER_LAB", nullptr, 0) &&
           GetEnvironmentVariableA(name, buf, sizeof(buf)) == 1 && buf[0] == '1';
}
} // namespace

void init() {
    trace = labFlag("QUIVER_PAIR_TRACE");
    zeroPair = labFlag("QUIVER_PAIR_ZERO");
    shiftOnly = labFlag("QUIVER_PAIR_SHIFT");
    pulse = labFlag("QUIVER_PAIR_PULSE");
    self = labFlag("QUIVER_PAIR_SELF");
    auto status = MH_Initialize();
    if ((status == MH_OK || status == MH_ERROR_ALREADY_INITIALIZED) && installCameras()) {
        if constexpr (partOne)
            installed = gameclock::install();
        else
            installed = jackson::installEyes();
    }
    if (installed)
        problem = nullptr;
    modLog("Independent camera hooks installed=%u trace=%u", unsigned(installed.load()),
           unsigned(trace));
}
bool available() { return installed; }
const char *issue() { return problem.load(); }
Frame begin(uint64_t number) {
    auto s = settings::get();
    std::lock_guard lock(mutex);
    if (!enabled(s)) {
        if (tags.last.stereo)
            tags.clear();
        return {number};
    }
    if (tags.last.stereo && tags.last.number == number)
        return tags.last;
    auto f = tags.last;
    bool adjacent = f.stereo && f.number + 1 == number;
    if (adjacent && !f.eye)
        f.eye = 1;
    else {
        float separation = zeroPair ? 0.f : s.separation;
        bool reset = !adjacent || f.separation != separation || f.convergence != s.convergence;
        f = {number, ++tags.nextPair, 0, true, reset, s.swapEyes, separation, s.convergence};
    }
    f.number = number;
    tags.ring[number % capacity] = tags.last = f;
    return f;
}
void cancel(uint64_t number) { invalidate(number, "Simulation changed between views"); }
Frame frame(uint64_t number) {
    std::lock_guard lock(mutex);
    return tags.lookup(number);
}
void publish(uint64_t number) {
    std::lock_guard lock(mutex);
    if (tags.published && tags.publishedNumber == number)
        return;
    tags.published = true;
    tags.publishedNumber = number;
    auto f = tags.lookup(number);
    if (!f.stereo && !tags.size)
        return;
    if (tags.size == capacity) {
        tags.clear();
        problem = "Render and Present out of sync";
        return;
    }
    tags.pending[(tags.head + tags.size++) % capacity] = f;
    if (trace)
        modLog("pair-render frame=%llu pair=%llu eye=%u reset=%u", f.number, f.pair, f.eye,
               unsigned(f.reset));
}
Frame render() {
    // Render setup for the next job can precede Present for the last job.
    std::lock_guard lock(mutex);
    return tags.size ? tags.lookup(tags.publishedNumber) : Frame{};
}
Frame present() {
    auto s = settings::get();
    std::lock_guard lock(mutex);
    if (!enabled(s)) {
        if (tags.size || tags.last.stereo)
            tags.clear();
        return {};
    }
    if (!tags.size)
        return {};
    auto f = tags.pending[tags.head];
    tags.head = (tags.head + 1) % capacity;
    --tags.size;
    if (f.stereo && f.eye)
        problem = nullptr;
    if (trace)
        modLog("pair-present frame=%llu pair=%llu eye=%u queued=%zu", f.number, f.pair, f.eye,
               tags.size);
    return f;
}
void reset() {
    std::lock_guard lock(mutex);
    tags.clear();
}
} // namespace eyes
