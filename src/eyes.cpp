// Pair the engine's two full outer iterations at the camera boundary.
// The scheduler owns world time. The renderer and presenter consume immutable
// frame tags because their callbacks may move between workers.
#include "eyes.h"
#include "eye_camera.h"
#include "aim.h"
#include "head.h"
#include "world_lens.h"
#include "ambient_clock.h"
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
#include "material_clock.h"

namespace eyes {
namespace {
constexpr bool partOne = std::string_view(MOD_ID) == "firefly";
constexpr size_t capacity = 32;
std::mutex mutex;
std::atomic<bool> installed;
std::atomic<const char *> problem{"Camera hooks unavailable on this game build"};
bool trace;
#ifdef QUIVER_PAIR_BURST
bool zeroPair, shiftOnly, pulse;
#else
constexpr bool zeroPair = false, shiftOnly = false, pulse = false;
#endif
struct Tags : Sequence {
    std::array<Frame, capacity> ring{}, pending{};
    InputExtents inputs;
    std::array<AmbientClock, capacity> ambient{};
    size_t head{}, size{};
    bool published{};
    uint64_t publishedNumber{};
    void clear() {
        disable();
        ring = {};
        inputs = {};
        ambient = {};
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
void invalidate(uint64_t number, const char *reason, bool invalidClock = false) {
    std::lock_guard lock(mutex);
    if (invalidClock && tags.ambient[number % capacity].number == number)
        tags.ambient[number % capacity] = {};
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
Constants material;
constexpr Site materialBuilder{0x17a4da0, 0x240a, 0x1b94e9b2};
constexpr DWORD materialReturn = 0x132b277;
Rebuild rebuild;
struct Pose {
    uint64_t number{}, pair{};
    Camera camera{};
};
std::mutex cameraMutex;
Pose center;
PanelPair panel;
std::array<Pose, capacity> poses{};
// All consumers use the same prior pose for their eye. Requires cameraMutex.
const Pose *previousPose(const Frame &f) {
    const auto &p = poses[(f.number - 2) % capacity];
    return !f.reset && p.number + 2 == f.number && p.pair + 1 == f.pair ? &p : nullptr;
}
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
        if (trace) {
            std::lock_guard lock(mutex);
            modLog("pair-job frame=%llu source=%llu", tags.publishedNumber, f.number);
        }
        if (f.stereo) {
            std::lock_guard lock(cameraMutex);
            const auto &pose = poses[f.number % capacity];
            if (pose.number == f.number && pose.pair == f.pair) {
                const auto *prev = previousPose(f);
                slCurrent = pose.camera;
                slPrevious = prev ? prev->camera : slCurrent;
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
    if (!valid(*source)) {
        invalidate(number, "Waiting for a perspective camera.");
        return setter(slot, source);
    }
    Camera original;
    bool cut, wrong;
    {
        std::lock_guard lock(cameraMutex);
        cut = jumped(center.camera, *source);
        if (!f.eye)
            center = {number, f.pair, *source};
        wrong = center.pair != f.pair || (f.eye && cut);
        original = center.camera;
        f.reset |= cut;
        // Cut detection uses the unmodified source. Both views, even if
        // a setting changes between setters, use one tracking sample.
        if (!wrong)
            wrong = !panel.latch(f, [&](bool reset) {
                if (zeroPair || shiftOnly || pulse || !panelLens(original)) {
                    const bool active = head::status() != head::Status::off;
                    head::suspend();
                    return head::Shift{0, 0, 1, active};
                }
                return head::sample(f.pair, reset, original.projection[5] / -original.projection[0],
                                    aim::active());
            });
        const auto *prev = previousPose(f);
        pairJitter(original, prev ? &prev->camera : nullptr, f.number - f.eye);
    }
    if (wrong) {
        invalidate(number, "Camera cut between views");
        return setter(slot, source);
    }
    {
        std::lock_guard lock(mutex);
        auto &tag = tags.ring[number % capacity];
        if (tag.stereo && tag.number == number && tag.pair == f.pair)
            tag = f;
        if (tags.last.pair == f.pair && tags.last.number == number)
            tags.last = f;
    }
    Camera shifted = original;
    auto m = lens(f, original.projection[0]);
    if (shiftOnly)
        m.distance = 0;
    if (pulse)
        m = {number % 4 == 1 ? .032f : 0.f, 0.f};
    Vec midpoint{};
    if (!offset(shifted, f, rebuild, m, &midpoint)) {
        invalidate(number, "Waiting for a perspective camera.");
        return setter(slot, source);
    }
    // Setter updates the published camera arrays. Replace its cross-eye
    // previous pose before frame preparation consumes it.
    setter(slot, &shifted);
    if (trace && number % 120 < 5) {
        auto &post =
            *reinterpret_cast<const Camera *>(image + layout.previous - (partOne ? 0xc20 : 0x7c0));
        modLog("pair-set frame=%llu pre=%.8g post=%.8g ref=%.8g,%.8g,%.8g", number,
               shifted.otherProjection[8], post.otherProjection[8], post.reference.x, post.reference.y,
               post.reference.z);
    }
    uint64_t previous = 0;
    {
        std::lock_guard lock(cameraMutex);
        const auto *prev = previousPose(f);
        *reinterpret_cast<Camera *>(image + layout.previous) = prev ? prev->camera : shifted;
        if (prev)
            previous = prev->number;
        poses[number % capacity] = {number, f.pair, shifted};
    }
    if (trace) {
        modLog("pair-camera frame=%llu pair=%llu eye=%u reset=%u center=%.8g,%.8g,%.8g "
               "origin=%.8g,%.8g,%.8g offset=%.8g p00=%.8g p20=%.8g p21=%.8g shift=%.8g prior=%llu "
               "near=%.6g far=%.6g axis=%.8g,%.8g,%.8g "
               "headX=%.8g headY=%.8g headScale=%.8g headCenter=%.8g,%.8g,%.8g p11=%.8g "
               "axisX=%.8g,%.8g,%.8g up=%.8g,%.8g,%.8g convergence=%.8g separation=%.8g",
               number, f.pair, f.eye, unsigned(f.reset), original.position.x, original.position.y,
               original.position.z, shifted.position.x, shifted.position.y, shifted.position.z,
               m.distance, shifted.projection[0], shifted.projection[8], shifted.projection[9], m.shift,
               previous, shifted.nearZ, shifted.farZ, shifted.axisZ.x, shifted.axisZ.y, shifted.axisZ.z,
               f.headX, f.headY, f.headScale, midpoint.x, midpoint.y, midpoint.z, shifted.projection[5],
               shifted.axisX.x, shifted.axisX.y, shifted.axisX.z, shifted.up.x, shifted.up.y, shifted.up.z,
               f.convergence, f.separation);
    }
}
// The registration routine copies the camera synchronously. Intercept only
// the verified after-aa call, after the title has removed jitter.
using RegisterView = Camera *(*)(void *, const Camera *);
RegisterView registerView;
constexpr Site registerSite{0x11e6de8, 0x42, 0x7eb50b93};
constexpr Site passSetup{0x11e0d5d, 0x119, 0x651f0ce3};
constexpr Site passSource{0x11e0b28, 0x36, 0x9828b11b};
constexpr Site passCopy{0x11d9410, 0x198, 0x7aa8dd9c};
constexpr DWORD worldReturn = 0x11e0dba;

Camera *registerWorldView(void *dst, const Camera *source) {
    if (!installed || !dst || !source || __builtin_return_address(0) != image + worldReturn)
        return registerView(dst, source);
    const auto n = *reinterpret_cast<const uint64_t *>(image + 0x3650bb0);
    const auto f = frame(n);
    if (!f.stereo)
        return registerView(dst, source);
    Camera copy = *source;
    bool applied;
    {
        std::lock_guard lock(cameraMutex);
        const auto &p = poses[n % capacity];
        applied = p.number == n && p.pair == f.pair && restoreWorldLens(copy, p.camera, f);
    }
    if (trace)
        modLog("pair-lens frame=%llu pair=%llu eye=%u applied=%u lens=%.7g",
               n, f.pair, f.eye, unsigned(applied), copy.lensTransform.z);
    return registerView(dst, applied ? &copy : source);
}

bool restoreUnjittered(Camera &camera, const Camera &target) {
    return Frustum(target.otherProjection).restore(
        camera.otherProjection, camera.otherWorldToClip, camera.otherRelativeToClip);
}
// Part I computes a camera-speed blend using reciprocal auxiliary time.
// A held right frame has zero elapsed ticks, so its target can become NaN
// and persist in both shader parameters. Return the last finite value at
// this one call site without changing time or stepping the filter twice.
using Smooth = float (*)(float *, float *, const float *, float, float);
Smooth smooth;
constexpr Site ambientUpdate{0x205ead2, 0x10a, 0x5417656b};
constexpr Site speedToBlend{0x205e340, 0x77, 0x0bf369d6};
constexpr Site smoothingStep{0x1207a30, 0xa2, 0x1ede6c25};
constexpr DWORD ambientReturn = 0x205ebd4;

float smoothAmbient(float *velocity, float *value, const float *target, float dt, float strength) {
    if (__builtin_return_address(0) == image + ambientReturn && installed &&
        velocity == reinterpret_cast<float *>(image + 0x6660f24) &&
        value == reinterpret_cast<float *>(image + 0x6660f20) && target &&
        invalidAmbientStep(dt, *target, *value, *velocity, strength)) {
        const auto job = render();
        std::lock_guard lock(mutex);
        const auto &left = tags.ambient[(job.number - 1) % capacity];
        if (tags.ambient[job.number % capacity].heldAfter(left, job))
            return *value;
    }
    return smooth(velocity, value, target, dt, strength);
}

// Part II inlines the smoothing step. The speed remap is called with a
// prepared frame in R14, the filter owner in RSI, and dt in XMM9.
// Keep the original call and its surrounding stack layout. Only an
// unordered result needs validation. XMM7 is callee-preserved and the
// native step assigns it the target before its next use.
constexpr Site jacksonUpdate{0x14311e0, 0x10c3, 0x277a44e1};
constexpr Site jacksonRemap{0x1430c40, 0x93, 0x75c8bca7};
constexpr DWORD jacksonReturn = 0x143158b;

bool holdJackson(const RenderFrame *record, const BYTE *owner, float target, float dt) {
    if (!installed || !record || owner != image + 0x83385b0 || dt != 0 || std::isfinite(target))
        return false;
    float value, velocity;
    std::memcpy(&value, owner + 0x3c0, sizeof value);
    std::memcpy(&velocity, owner + 0x3c4, sizeof velocity);
    if (!std::isfinite(value) || !std::isfinite(velocity))
        return false;
    std::lock_guard lock(mutex);
    const auto job = tags.lookup(record->number);
    const auto &left = tags.ambient[(job.number - 1) % capacity];
    return tags.ambient[job.number % capacity].heldAfter(left, job);
}

__attribute__((naked, noinline)) void jacksonAmbient() {
    __asm__ volatile (
        "call *jacksonMap(%rip)\n\t"
        "vucomiss %xmm0, %xmm0\n\t"
        "jnp 1f\n\t"
        "vmovaps %xmm0, %xmm7\n\t"
        "movq %r14, %rcx\n\t"
        "movq %rsi, %rdx\n\t"
        "vmovaps %xmm0, %xmm2\n\t"
        "vmovaps %xmm9, %xmm3\n\t"
        "call *jacksonCheck(%rip)\n\t"
        "vmovaps %xmm7, %xmm0\n\t"
        "test %al, %al\n\t"
        "jnz 2f\n\t"
        "1: jmp *jacksonContinue(%rip)\n\t"
        "2: jmp *jacksonHold(%rip)");
}

bool installJacksonAmbient() {
    // Only the assembly reads these addresses. Function-local storage keeps
    // the adapter and its entry points out of optimized Part I builds.
    [[maybe_unused]] static decltype(&holdJackson) volatile jacksonCheck asm("jacksonCheck");
    [[maybe_unused]] static void *volatile jacksonMap asm("jacksonMap");
    [[maybe_unused]] static void *volatile jacksonContinue asm("jacksonContinue");
    [[maybe_unused]] static void *volatile jacksonHold asm("jacksonHold");
    jacksonCheck = holdJackson;
    jacksonMap = image + jacksonRemap.rva;
    jacksonContinue = image + jacksonReturn;
    jacksonHold = image + 0x143164a;
    auto *site = image + jacksonReturn - 5;
    return MH_CreateHook(site, reinterpret_cast<void *>(&jacksonAmbient), nullptr) == MH_OK &&
           MH_EnableHook(site) == MH_OK;
}

Frame preparedView(const RenderFrame *record) {
    std::lock_guard lock(mutex);
    const auto f = tags.lookup(record->number);
    auto &clock = tags.ambient[f.number % capacity];
    if (clock.matches(f)) {
        const auto *data = reinterpret_cast<const BYTE *>(record);
        std::memcpy(&clock.time, data + 0x6988, sizeof clock.time);
        std::memcpy(&clock.dt, data + 0x6998, sizeof clock.dt);
        std::memcpy(&clock.ticks, data + 0x69a0, sizeof clock.ticks);
        std::memcpy(&clock.gameDt, data + 0x6920, sizeof clock.gameDt);
        clock.prepared = true;
    }
    return f;
}

void prepareFrame(RenderFrame *record) {
    prepare(record);
    if (!installed || !record)
        return;
    if constexpr (partOne)
        gameclock::prepared(record);
    else
        jackson::prepared(record);
    auto f = preparedView(record);
    if (!f.stereo)
        return;
    std::lock_guard lock(cameraMutex);
    auto &pose = poses[f.number % capacity];
    auto *camera = record->camera[0];
    if (!camera || pose.number != f.number || pose.pair != f.pair) {
        invalidate(f.number, "Eye camera unavailable during preparation");
        return;
    }
    if (trace && f.number % 120 < 5)
        modLog("pair-prepare frame=%llu p20=%.8g other=%.8g ref=%.8g,%.8g,%.8g", f.number,
               camera->projection[8], camera->otherProjection[8], camera->reference.x,
               camera->reference.y, camera->reference.z);
    // Use the engine's private frame copy, preserving any non-matrix state
    // added by preparation. Restore the lens shift if a rebuild replaced it.
    if (!Frustum(pose.camera.projection).restore(camera->projection, camera->worldToClip,
                                                camera->relativeToClip) ||
        !Frustum(pose.camera.stableProjection).restore(camera->stableProjection, camera->worldToClipStable) ||
        !restoreUnjittered(*camera, pose.camera)) {
        invalidate(f.number, "Unsupported prepared camera lens");
        return;
    }
    pose.camera = *camera;
}
void setup(void *dst, const RenderFrame *record, void *a, void *b, void *c) {
    if (record) {
        publish(record->number);
        // A second native lens build can run between preparation and the
        // first material job. Match the frozen Streamline pose before setup.
        const auto f = frame(record->number);
        if (f.stereo && record->camera[0]) {
            std::lock_guard lock(cameraMutex);
            const auto &pose = poses[f.number % capacity];
            if (pose.number == f.number && pose.pair == f.pair)
                restoreUnjittered(*record->camera[0], pose.camera);
        }
        if (trace && record->number % 120 < 5 && record->camera[0])
            modLog("pair-setup frame=%llu p20=%.8g other=%.8g ref=%.8g,%.8g,%.8g", record->number,
                   record->camera[0]->projection[8], record->camera[0]->otherProjection[8],
                   record->camera[0]->reference.x, record->camera[0]->reference.y,
                   record->camera[0]->reference.z);
    }
    constants(dst, record, a, b, c);
    if (!record || !installed)
        return;
    const auto f = frame(record->number);
    if (!f.stereo || !record->camera[0] || !dst)
        return;
    std::lock_guard lock(cameraMutex);
    const auto *prev = previousPose(f);
    const auto &now = *record->camera[0];
    const auto &old = prev ? prev->camera : now;
    std::memcpy(static_cast<BYTE *>(dst) + 0x3d0, &old.position, sizeof(Vec));
    if (trace)
        modLog("pair-constants frame=%llu eye=%u origin=%.7g,%.7g,%.7g p20=%.8g stable=%.8g other=%.8g "
               "vp=%.8g,%.8g,%.8g,%.8g lens=%.8g,%.8g",
               f.number, f.eye, now.position.x, now.position.y, now.position.z, now.projection[8],
               now.stableProjection[8], now.otherProjection[8], now.worldToClip[0], now.worldToClip[4],
               now.worldToClip[8], now.worldToClip[12], now.lensTransform.z, now.lensTransform.w);
}
// Jackson's main scene rotates shader time even on the held render.
// Keep the native current time, auxiliary clocks and all other passes intact.
void setupMaterial(void *dst, const RenderFrame *record, void *a, void *b, void *c) {
    material(dst, record, a, b, c);
    if (!installed || __builtin_return_address(0) != image + materialReturn ||
        !record || !dst || !a)
        return;
    const auto f = frame(record->number);
    if (!f.stereo)
        return;
    auto *out = static_cast<BYTE *>(dst);
    const auto *in = reinterpret_cast<const BYTE *>(record);
    uint64_t ticks;
    float dt, now, before;
    std::memcpy(&ticks, in + 0x6910, sizeof ticks);
    std::memcpy(&dt, in + 0x6920, sizeof dt);
    std::memcpy(&now, out + 0x2e0, sizeof now);
    std::memcpy(&before, out + 0x2f0, sizeof before);
    static std::array<MaterialClock, capacity> clocks{};
    std::lock_guard lock(cameraMutex);
    const bool applied = clocks[f.pair % capacity].update(
        f, reinterpret_cast<uintptr_t>(dst), ticks, dt, now, before);
    if (applied)
        std::memcpy(out + 0x2f0, &before, sizeof before);
    if (trace)
        modLog("pair-material frame=%llu pair=%llu eye=%u time=%.9g previous=%.9g applied=%u",
               f.number, f.pair, f.eye, now, before, unsigned(applied));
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
    if constexpr (partOne) {
        if (!ambientUpdate.matches() || !speedToBlend.matches() || !smoothingStep.matches() ||
            !calls(ambientReturn, smoothingStep) || !hook(smoothingStep, smoothAmbient, smooth)) {
            modLog("Ambient smoothing hook unavailable, disabling independent views");
            return false;
        }
        if (!registerSite.matches() || !passSetup.matches() || !passSource.matches() ||
            !passCopy.matches() || !calls(worldReturn, registerSite) ||
            !hook(registerSite, registerWorldView, registerView))
            modLog("World text lens unavailable, retaining native overlay registration");
    } else {
        if (!jacksonUpdate.matches() || !jacksonRemap.matches() ||
            !calls(jacksonReturn, jacksonRemap) || !installJacksonAmbient()) {
            modLog("Ambient smoothing hook unavailable, disabling independent views");
            return false;
        }
        if (!materialBuilder.matches() || !calls(materialReturn, materialBuilder) ||
            !hook(materialBuilder, setupMaterial, material))
            modLog("Jackson material clock unavailable, using native shader times");
    }
    rebuild = reinterpret_cast<Rebuild>(image + layout.rebuild.rva);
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
#ifdef QUIVER_PAIR_BURST
    zeroPair = labFlag("QUIVER_PAIR_ZERO");
    shiftOnly = labFlag("QUIVER_PAIR_SHIFT");
    pulse = labFlag("QUIVER_PAIR_PULSE");
#endif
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
    const bool active = enabled(s);
    if (!active)
        head::suspend();
    std::lock_guard lock(mutex);
    auto &record = tags.ring[number % capacity];
    if (!active) {
        tags.disable();
        return record = Frame{number};
    }
    record = tags.begin(number, s.swapEyes, zeroPair ? 0.f : s.separation, s.convergence);
    tags.ambient[number % capacity] = {number, record.pair, record.eye};
    return record;
}
void cancel(uint64_t number) {
    invalidate(number, "Simulation changed between views", true);
}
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
    // Mono records also occupy the queue. A user may enable stereo while
    // an earlier mono Present is pending. Do not let it consume a left eye.
    if (tags.size == capacity) {
        tags.clear();
        problem = "Render and Present out of sync";
        return;
    }
    tags.pending[(tags.head + tags.size++) % capacity] = f;
    if (trace && f.stereo)
        modLog("pair-render frame=%llu pair=%llu eye=%u reset=%u", f.number, f.pair, f.eye,
               unsigned(f.reset));
}
Frame render() {
    // The active render job owns this identity, independently of Present.
    // The same engine getter supplies the frame ID for Streamline.
    if (!installed)
        return {};
    auto job = reinterpret_cast<const RenderFrame *(*)()>(image + layout.job.rva)();
    if (!job)
        return {};
    std::lock_guard lock(mutex);
    auto f = tags.lookup(job->number);
    // A resolution transition requires fresh temporal samples on both
    // features. It is not a scene cut in the eye presenter.
    if (tags.inputs.resetHistory(f))
        f.reset = true;
    return f;
}
void inputExtent(const Frame &f, unsigned width, unsigned height) {
    if (!f.stereo)
        return;
    std::lock_guard lock(mutex);
    tags.inputs.record(f, width, height);
}
Frame present() {
    auto s = settings::get();
    std::lock_guard lock(mutex);
    if (!enabled(s))
        tags.disable();
    if (!tags.size)
        return {};
    auto f = tags.present(tags.pending[tags.head]);
    tags.head = (tags.head + 1) % capacity;
    --tags.size;
    f.suppress = tags.inputs.suppress(f);
    if (f.suppress && trace)
        modLog("pair-size-change frame=%llu pair=%llu", f.number, f.pair);
    if (f.stereo && !f.retired && f.eye)
        problem = nullptr;
    if (trace && f.stereo)
        modLog("pair-present frame=%llu pair=%llu eye=%u queued=%zu", f.number, f.pair, f.eye,
               tags.size);
    return f;
}
void reset() {
    head::suspend();
    std::lock_guard lock(mutex);
    tags.clear();
}
} // namespace eyes
