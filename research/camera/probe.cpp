// Standalone, opt-in camera census for the Steam 1.1.5 AVX2 executable.
#include "hooks.h"
#include <MinHook.h>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "../replay/replay.h"
#include "../scheduler/probe.h"

namespace {
bool gpu, writer, pairMode;
using Byte = unsigned char;
using Counter = unsigned long long;
Byte *image;
FILE *output;
SRWLOCK outputLock = SRWLOCK_INIT;

struct Vec {
    float x, y, z, w;
};
struct alignas(16) Camera {
    float viewToWorld[16];
    float worldToView[16];
    float projection[16];
    Byte derived[0x310 - 0xc0];
    Vec axisX, up, axisZ, position;
    float aspect, zoom, nearZ, farZ;
    Byte rest[0x3d0 - 0x360];
};
struct Frame {
    Counter number;
    Byte body[0x13758 - 8];
    Camera *camera[2];
};
static_assert(sizeof(Camera) == 0x3d0 && offsetof(Frame, camera) == 0x13758);

using Setter = void (*)(unsigned, const Camera *);
using Prepare = void (*)(Frame *);
using Constants = void (*)(void *, const Frame *, void *, void *, void *);
using Rebuild = void (*)(Camera *, const Vec *);
using Heap = bool (*)(void ***, unsigned, unsigned char, unsigned char);
Heap makeHeap;
using Writer = Counter (*)(Counter, Counter, void *, void *, void *, void *);
using Address = Counter (*)(Counter);
Writer writeBlock;
Address resolveCpu, resolveGpu;
Setter setCamera;
Prepare prepare;
Constants constants;
Rebuild rebuild;

// FNV-1a across each complete .pdata range. Refuse a mismatched executable
// before arming any hooks or reading any game-specific addresses.
struct Site {
    unsigned rva, size, expected;
    bool matches() const {
        uint32_t h = 2166136261u;
        for (unsigned i = 0; i < size; ++i)
            h = (h ^ image[rva + i]) * 16777619u;
        return h == expected;
    }
};
constexpr Site heapSite{0x1ecbed8, 0x115, 0xb009f9b8};
constexpr Site writerSite{0x1efff3c, 0x24d, 0x32766f15};
constexpr Site cpuSite{0x1ed1448, 0x61, 0x3a6b8e65};
constexpr Site gpuSite{0x1ee8e80, 0x6f, 0x85150b7c};
constexpr Site setterSite{0x1f0d9e0, 0xe4, 0x56f2e651};
constexpr Site prepareSite{0x11c4ecc, 0x2b46, 0x9d41be4e};
constexpr Site constantsSite{0x1ef0604, 0x12d6, 0x3eb67f8e};
constexpr Site rebuildSite{0x1f0b070, 0x48d, 0xa4d1925f};

void sample(const char *event, Counter frame, const Camera *camera, unsigned slot, unsigned caller = 0,
            int offset = 0) {
    if (!camera)
        return;
    const auto &c = *camera;
    AcquireSRWLockExclusive(&outputLock);
    static unsigned count;
    if (count < 90000) {
        std::fprintf(output,
                     "%llu,%lu,%s,%llu,%u,%x,%d,%.8g,%.8g,%.8g,%.8g,%.8g,%.8g,"
                     "%.8g,%.8g,%.8g,%.8g,%.8g,%.8g,%.8g,%.8g,%.8g,%.8g,%.8g,%.8g,%.8g\n",
                     GetTickCount64(), GetCurrentThreadId(), event, frame, slot, caller, offset,
                     c.position.x, c.position.y, c.position.z, c.axisX.x, c.axisX.y, c.axisX.z, c.aspect,
                     c.zoom, c.nearZ, c.farZ, c.projection[0], c.projection[5], c.projection[8],
                     c.projection[9], c.projection[10], c.projection[11], c.projection[14],
                     c.viewToWorld[12], c.viewToWorld[13]);
        if (++count % 100 == 0)
            std::fflush(output);
    }
    ReleaseSRWLockExclusive(&outputLock);
}

// Only explicit lab bias mode reads this input. Change the offset on a
// temporary camera and ask the engine to regenerate all its derived data.
bool allowBias;
int eyeOffset() {
    if (!allowBias)
        return 0;
    // The setter migrates across worker threads. Share one value across jobs.
    static SRWLOCK lock = SRWLOCK_INIT;
    static ULONGLONG next;
    static int offset;
    AcquireSRWLockExclusive(&lock);
    const auto now = GetTickCount64();
    if (now >= next) {
        next = now + 250;
        int request =
            static_cast<int>(GetPrivateProfileIntA("camera", "millimetres", 0, ".\\camera.ini"));
        offset = request >= -64 && request <= 64 ? request : 0;
    }
    int current = offset;
    ReleaseSRWLockExclusive(&lock);
    return current;
}

bool onHeap(void ***object, unsigned count, unsigned char type, unsigned char visible) {
    bool result = makeHeap(object, count, type, visible);
    if (result && count == 786432 && visible == 1 && object && *object && **object)
        replay::mirror(**object);
    return result;
}

Counter onWrite(Counter flags, Counter upload, void *desc, void *a, void *b, void *c) {
    auto result = writeBlock(flags, upload, desc, a, b, c);
    if (upload && upload != ~Counter{}) {
        const auto caller = uintptr_t(__builtin_return_address(0)) - uintptr_t(image);
        replay::written(resolveGpu(upload), reinterpret_cast<void *>(resolveCpu(upload)),
                        unsigned(caller));
    }
    return result;
}

bool translate(Camera &shifted, const Camera &source, int offset) {
    const auto &r = source.axisX;
    float length2 = r.x * r.x + r.y * r.y + r.z * r.z;
    if (!offset || !(std::abs(length2 - 1) < 0.001f && source.zoom > 0 && source.aspect > 0))
        return false;
    shifted = source;
    const auto delta = offset * .001f;
    shifted.position.x += r.x * delta;
    shifted.position.y += r.y * delta;
    shifted.position.z += r.z * delta;
    rebuild(&shifted, nullptr);
    return true;
}

void onSet(unsigned slot, const Camera *src) {
    if (slot >= 2 || !src)
        return setCamera(slot, src);
    const auto caller = uintptr_t(__builtin_return_address(0)) - uintptr_t(image);
    const auto tick = *reinterpret_cast<const Counter *>(image + 0x3650bb0);
    int offset = slot == 0 && !writer ? eyeOffset() : 0;
    sample("set", tick, src, slot, caller, offset);
    Camera shifted;
    if (translate(shifted, *src, offset))
        src = &shifted;
    setCamera(slot, src);
    sample("previous", tick, reinterpret_cast<const Camera *>(image + 0x65821e0) + slot, slot);
}

void onPrepare(Frame *f) {
    prepare(f);
    scheduler::sample(image, f);
    for (unsigned i = 0; i < 2; ++i)
        sample("prepared", f->number, f->camera[i], i);
}

void onConstants(void *out, const Frame *f, void *a, void *b, void *c) {
    const auto caller = uintptr_t(__builtin_return_address(0)) - uintptr_t(image);
    sample("constants", f->number, f->camera[0], 0, caller);
    if (gpu && f->camera[0]) {
        const auto &cam = *f->camera[0];
        if (writer) {
            Camera shifted;
            int mm = eyeOffset();
            auto moved = translate(shifted, cam, mm);
            Camera other;
            auto both = pairMode && moved && translate(other, cam, -mm);
            replay::placeEye(f->number, &cam, moved ? &shifted : &cam, both ? &other : &cam,
                             moved ? mm : 0);
        }
        replay::frame(f->number, &cam, cam.position.x, cam.position.y, cam.position.z);
    }
    constants(out, f, a, b, c);
}

void install() {
    char mode[32]{};
    auto n = GetEnvironmentVariableA("FIREFLY_CAMERA_PROBE", mode, sizeof(mode));
    if (!GetEnvironmentVariableA("QUIVER_LAB", nullptr, 0) || !n || n >= sizeof(mode) ||
        !(std::strcmp(mode, "1") == 0 || std::strcmp(mode, "bias") == 0 ||
          std::strcmp(mode, "gpu") == 0 || std::strcmp(mode, "constants") == 0 ||
          std::strcmp(mode, "pair") == 0))
        return;
    pairMode = std::strcmp(mode, "pair") == 0;
    writer = pairMode || std::strcmp(mode, "constants") == 0;
    allowBias = writer || std::strcmp(mode, "bias") == 0;
    output = std::fopen("firefly-camera.csv", "w");
    if (!output)
        return;
    image = reinterpret_cast<Byte *>(GetModuleHandleW(nullptr));
    const auto dos = reinterpret_cast<IMAGE_DOS_HEADER *>(image);
    const auto nt = reinterpret_cast<IMAGE_NT_HEADERS64 *>(image + dos->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != 0x685bebe1 || nt->OptionalHeader.SizeOfImage != 0x8451000 ||
        !setterSite.matches() || !prepareSite.matches() || !constantsSite.matches() ||
        !rebuildSite.matches() || (pairMode && !heapSite.matches()) ||
        (writer && (!writerSite.matches() || !cpuSite.matches() || !gpuSite.matches()))) {
        std::fputs("Unsupported game build, no instrumentation\n", output);
        std::fclose(output);
        return;
    }
    rebuild = reinterpret_cast<Rebuild>(image + rebuildSite.rva);
    gpu = writer || std::strcmp(mode, "gpu") == 0;
    if (writer) {
        resolveCpu = reinterpret_cast<Address>(image + cpuSite.rva);
        resolveGpu = reinterpret_cast<Address>(image + gpuSite.rva);
        replay::enableEye(pairMode);
    }
    std::fputs("ms,thread,event,frame,slot,caller,mm,x,y,z,rx,ry,rz,aspect,zoom,near,far,"
               "p00,p11,p20,p21,p22,p23,p32,v30,v31\n",
               output);
    std::fflush(output);
    if (MH_Initialize() != MH_OK ||
        MH_CreateHook(image + setterSite.rva, (void *)onSet, (void **)&setCamera) != MH_OK ||
        MH_CreateHook(image + prepareSite.rva, (void *)onPrepare, (void **)&prepare) != MH_OK ||
        MH_CreateHook(image + constantsSite.rva, (void *)onConstants, (void **)&constants) != MH_OK ||
        (writer &&
         MH_CreateHook(image + writerSite.rva, (void *)onWrite, (void **)&writeBlock) != MH_OK) ||
        (pairMode && MH_CreateHook(image + heapSite.rva, (void *)onHeap, (void **)&makeHeap) != MH_OK) ||
        MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        AcquireSRWLockExclusive(&outputLock);
        std::fputs("# Hook installation failed\n", output);
        std::fflush(output);
        ReleaseSRWLockExclusive(&outputLock);
    }
}
} // namespace

namespace hooks {
void attach() {}
void initialize() {
    static const bool done = (install(), true);
    (void)done;
}
void factory(IUnknown *f) {
    if (gpu)
        replay::observe(f);
}
} // namespace hooks
