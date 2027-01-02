#include "head_tracker.h"
#include "settings.h"
#include <windows.h>
#include <atomic>
#include <bit>
#include <mutex>

namespace head {
namespace {
double seconds() {
    static const double factor = [] {
        LARGE_INTEGER frequency;
        QueryPerformanceFrequency(&frequency);
        return 1. / frequency.QuadPart;
    }();
    LARGE_INTEGER ticks;
    QueryPerformanceCounter(&ticks);
    return ticks.QuadPart * factor;
}

auto unixEnvironment() {
    using Get = LONG(WINAPI*)(const char*, char*, unsigned);
    static const auto get =
        std::bit_cast<Get>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "__wine_get_unix_env"));
    return get;
}

std::string environment(const char* key) {
    char value[1024]{};
    const auto n = GetEnvironmentVariableA(key, value, sizeof value);
    if (n) return n < sizeof value ? std::string(value, n) : "?";
    // Proton can remove XDG_RUNTIME_DIR from the Windows environment.
    const auto get = unixEnvironment();
    if (get && get(key, value, sizeof value) == 0 && std::memchr(value, 0, sizeof value)) return value;
    return {};
}

std::string winePath(const std::string& path) {
    std::string name = "\\\\?\\unix" + path;
    std::replace(name.begin(), name.end(), '/', '\\');
    return name;
}
std::string runtimeDirectory() {
    auto runtime = environment("XDG_RUNTIME_DIR");
    // Respect an explicit Unix environment, including removals. Some
    // Wine distributions have neither an exported runtime nor this API.
    if (!runtime.empty() || unixEnvironment()) return runtime;
    HANDLE file = CreateFileA(R"(\\?\unix\proc\self\status)", GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                              0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    char prefix[1024];
    DWORD size = 0;
    const auto ok = ReadFile(file, prefix, sizeof prefix, &size, nullptr);
    CloseHandle(file);
    return ok ? userRuntime({prefix, size}) : std::string{};
}

struct Source {
    std::string page, requests;
};
Source source() {
    const auto run = environment("QUIVER_LAB_RUN_DIR");
    const bool lab =
        !run.empty() || !environment("QUIVER_LAB").empty() || !environment("QUIVER_LAB_RUN").empty();
    const auto runtime = lab ? std::string{} : runtimeDirectory();
    const auto path = pagePath(lab, environment("QUIVER_HEAD_RUN_PAGE") == "1", run, runtime);
    if (path.empty()) return {};
    return {winePath(path), lab ? std::string{} : winePath(runtime + "/firefly-tracking")};
}

// The optional per-user tracker owns this directory and removes each
// request. Never create a directory, open an existing marker or send data.
void request(const std::string& directory) {
    if (directory.empty()) return;
    // Wine also marks pressure-vessel bind mounts as reparse points.
    // Accept only a directory or an explicit mount tag, never a symlink.
    WIN32_FIND_DATAA entry{};
    const HANDLE search = FindFirstFileA(directory.c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE) return;
    FindClose(search);
    const auto attr = entry.dwFileAttributes;
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY) ||
        ((attr & FILE_ATTRIBUTE_REPARSE_POINT) && entry.dwReserved0 != IO_REPARSE_TAG_MOUNT_POINT))
        return;
    HANDLE file = CreateFileA((directory + "\\request").c_str(), GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, CREATE_NEW,
                              FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
}

class Reader {
    const Page* page{};
    double retry{}, lastChange{}, nextRequest{};
    std::optional<Source> paths;
    std::optional<uint32_t> sequence;
    bool replacing{};
    void open() {
        const auto& name = paths->page;
        if (name.empty()) return;
        HANDLE file =
            CreateFileA(name.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) return;
        LARGE_INTEGER size{};
        if (GetFileSizeEx(file, &size) && size.QuadPart >= LONGLONG(sizeof(Page))) {
            if (auto map = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr)) {
                page = static_cast<const Page*>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(Page)));
                CloseHandle(map);
            }
        }
        CloseHandle(file);
    }

  public:
    ~Reader() { close(); }
    void close() {
        paths.reset();
        nextRequest = 0;
        release();
    }

  private:
    void release() {
        if (page) UnmapViewOfFile(page);
        page = nullptr;
        sequence.reset();
        retry = 0;
        replacing = false;
    }

  public:
    std::optional<Sample> read(double now) {
        if (!paths) paths = source();
        if (now >= nextRequest) {
            request(paths->requests);
            nextRequest = now + 2;
        }
        if (!page && now >= retry) {
            retry = now + 1;
            open();
            lastChange = now;
        }
        auto value = snapshot(page);
        if (value && sequence != value->sequence) {
            if (sequence) replacing = false;
            sequence = value->sequence;
            lastChange = now;
        }
        // A producer can restart with a different inode. Remap stale pages
        // occasionally, even if they still advertise a tracked viewer.
        if (page && now - lastChange >= .5 && now >= retry) {
            release();
            replacing = true;
        }
        // A replacement file may itself be abandoned. Do not count
        // a different file's initial sequence as a heartbeat.
        return replacing ? std::nullopt : value;
    }
};

struct Controller {
    std::mutex mutex;
    Reader reader;
    Tracker tracker;
    std::atomic<Status> published{Status::off};
    Action command{};
};
Controller& controller() {
    static Controller c;
    return c;
}
} // namespace

Shift sample(uint64_t pair, bool cut, float aspect, bool aiming) {
    const auto s = settings::get();
    if (!s.headTracking || !s.enabled || !s.independent) {
        const bool reset = status() != Status::off;
        suspend();
        return {0, 0, 1, reset};
    }
    const Panel panel{s.panelWidth, s.seatDistance, s.headMotion,
                      s.headReach,  s.holdAim,      {s.headCentre[0], s.headCentre[1], s.headCentre[2]}};
    auto& c = controller();
    std::lock_guard lock(c.mutex);
    const double now = seconds();
    const auto view = c.tracker.begin(pair, cut, aspect, aiming, panel, c.reader.read(now), now, c.command);
    c.command = Action::none;
    c.published = c.tracker.status();
    return view;
}
void suspend() {
    auto& c = controller();
    if (c.published == Status::off) return;
    std::lock_guard lock(c.mutex);
    c.reader.close();
    c.tracker.suspend();
    c.command = Action::none;
    c.published = Status::off;
}
Status status() { return controller().published.load(); }
void recenter() {
    auto& c = controller();
    std::lock_guard lock(c.mutex);
    c.command = Action::measure;
}
void clear() {
    auto& c = controller();
    std::lock_guard lock(c.mutex);
    c.command = Action::clear;
}
bool takeCentre(float (&xyz)[3]) {
    auto& c = controller();
    std::lock_guard lock(c.mutex);
    const auto centre = c.tracker.takeCentre();
    if (!centre) return false;
    xyz[0] = centre->x;
    xyz[1] = centre->y;
    xyz[2] = centre->z;
    return true;
}
} // namespace head
