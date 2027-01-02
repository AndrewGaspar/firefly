#include "settings.h"
#include "audio.h"
#include "comfort.h"
#include "display.h"
#include "dlss.h"
#include "eyes.h"
#include "fg.h"
#include "graphics.h"
#include "head.h"
#include "log.h"
#include "presentation_rates.h"
#include "stereo.h"

#include <windows.h>

#include <atomic>
#include <charconv>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>

#define QUIVER_MOD_VERSION MOD_VERSION
#define QUIVER_MOD_IMPLEMENTATION
#include "quiver_mod.h"

namespace {
std::wstring modFile(const wchar_t* suffix, bool log = false) {
    wchar_t path[4096];
    if (log) {
        DWORD n = GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", path, std::size(path));
        if (n && n < std::size(path)) return std::wstring(path, n) + L"\\" MOD_ID + suffix;
    }
    DWORD n = GetModuleFileNameW(nullptr, path, std::size(path));
    if (!n || n >= std::size(path)) return {};
    std::wstring dir(path, n);
    dir.resize(dir.rfind(L'\\') + 1);
    return dir + L"" MOD_ID + suffix;
}
}

void modLog(const char* fmt, ...) {
    static SRWLOCK lock = SRWLOCK_INIT;
    static HANDLE file = CreateFileW(modFile(L".log", true).c_str(), GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    char line[2048];
    int n = std::snprintf(line, sizeof line, "[%llu %lu] ", GetTickCount64(), GetCurrentThreadId());
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line + n, sizeof line - n - 1, fmt, ap);
    va_end(ap);
    DWORD len = static_cast<DWORD>(std::strlen(line));
    line[len++] = '\n';
    DWORD written;
    AcquireSRWLockExclusive(&lock);
    WriteFile(file, line, len, &written, nullptr);
    ReleaseSRWLockExclusive(&lock);
}

namespace settings {
namespace {
using std::string_view;
constexpr bool jackson = string_view(MOD_ID) == "jackson";
#ifdef LATEST_DLSS
constexpr bool latest = true;
#else
constexpr bool latest = false;
#endif
#ifdef STREAMLINE_214
constexpr bool streamline214 = true;
#else
constexpr bool streamline214 = false;
#endif
#ifdef LOCAL_DLSSNR
quiver_metric neural;
#endif
constexpr auto options = [] {
    constexpr const char* basic[] = {
        "stereo.enabled", "stereo.method", "stereo.separation", "stereo.convergence", "stereo.max_crossed", "stereo.swap_eyes", "stereo.protect_hud",
        "head.mode", "head.recentre", "head.motion", "head.aim", "head.screen_width", "head.distance", "head.reach", "head.centre",
        "graphics.film_grain", "graphics.chromatic_aberration", "graphics.lens_dirt",
        "dlss.dlaa", "dlss.scale", "dlss.model", "dlss.mfg", "dlss.prepare_mfg", "dlss.mfg_hz",
        "comfort.camera_shake", "comfort.fov_scale",
#ifdef LOCAL_DLSSNR
        "dlss.neural", "dlss.neural_original", "dlss.neural_look", "dlss.neural_blend",
        "dlss.neural_style", "dlss.neural_tone", "dlss.neural_structure", "dlss.neural_skin",
#endif
        "audio.master", "audio.sfx", "audio.music", "audio.dialog", "audio.movie"
    };
    std::array<const char*, std::size(basic) + std::size(graphics::renderOptions)> ids{};
    size_t i = 0;
    for (const auto* id : basic) ids[i++] = id;
    for (const auto& entry : graphics::renderOptions) ids[i++] = entry.id;
    return ids;
}();
bool live(string_view id) {
#ifdef LOCAL_DLSSNR
    if (id == "dlss.neural" || id.starts_with("dlss.neural_")) return true;
#endif
    return id.starts_with("stereo.") || id.starts_with("graphics.") || id.starts_with("comfort.") ||
           id.starts_with("audio.") || id.starts_with("head.") ||
           (id == "dlss.mfg_hz" && latest) ||
           (id == "dlss.model" && (jackson || latest)) ||
           (id == "dlss.mfg" && (jackson || latest)) ||
           (id == "dlss.dlaa" && (latest || jackson)) || id == "dlss.scale";
}

quiver_mod* sdk;
quiver_metric packing, pairStatus, headStatus, scaling, frameGeneration, renderSettings, presented;
quiver_metric baseFps, generatedFps, fgRatio, fgActive, baseViews;
SRWLOCK valueLock = SRWLOCK_INIT, pollLock = SRWLOCK_INIT;
Settings active;
std::atomic<bool> syncOverridden;

// Quiver declares the launch layout before the game starts. An unhinted
// desktop can move between monitors, so only cache the launch hint.
int launchStereo() {
    static const int hint = [] {
        char layout[16]{}, mode[16]{};
        auto read = [](const char* key, char (&buf)[16]) -> string_view {
            const DWORD n = GetEnvironmentVariableA(key, buf, sizeof buf);
            return n < sizeof buf ? string_view(buf, n) : string_view{};
        };
        const auto packing = read("QUIVER_DISPLAY_STEREO", layout);
        if (packing == "mono") return 0;
        if (packing == "hsbs" || packing == "sbs") return 1;
        const auto selected = read("QUIVER_DISPLAY_MODE", mode);
        if (selected == "2d") return 0;
        if (selected == "3d" || selected == "xr") return 1;
        return -1;
    }();
    return hint;
}

bool effectiveStereo(StereoMode mode) {
    if (mode != StereoMode::Auto) return mode == StereoMode::Enable;
    const int hint = launchStereo();
    return (hint < 0 ? display::stereo() : hint) == 1;
}

void refreshAuto() {
    auto s = get();
    if (s.stereoMode != StereoMode::Auto) return;
    const bool enabled = effectiveStereo(s.stereoMode);
    if (enabled == s.enabled) return;
    AcquireSRWLockExclusive(&valueLock);
    active.enabled = enabled;
    ReleaseSRWLockExclusive(&valueLock);
    modLog("Stereo Auto: enabled=%d", enabled);
}

void publish(const Settings& s, const char* source) {
    AcquireSRWLockExclusive(&valueLock);
    bool changed = active.render != s.render || active.filmGrain != s.filmGrain ||
                   active.lensDirt != s.lensDirt || active.chromaticAberration != s.chromaticAberration;
    unsigned revision = active.graphicsRevision + changed;
    // Wait for a short pause in slider input before draining GPU work.
    auto ready = active.requestedMode() == s.requestedMode() ? active.scaleReadyAt :
                 s.requestedMode() >= 33 ? GetTickCount64() + 300 : 0;
    active = s;
    active.scaleReadyAt = ready;
    active.graphicsRevision = revision;
    ReleaseSRWLockExclusive(&valueLock);
    audio::setGains(s.audioMaster, s.audioSfx, s.audioMusic, s.audioDialog, s.audioMovie);
    modLog("%s: enabled=%d method=%s separation=%.4f convergence=%.2f max_crossed=%.4f swap_eyes=%d dlaa=%d model=%d mfg=%d scale=%d prepare_mfg=%d mfg_hz=%d stereo=%s",
           source, s.enabled, s.independent ? "cameras" : "depth", s.separation, s.convergence, s.maxCrossed,
           s.swapEyes, s.dlaa, s.model, s.mfg, s.scale, s.prepareMfg, s.mfgHz,
           s.stereoMode == StereoMode::Auto ? "auto" : s.enabled ? "enable" : "disable");
#ifdef LOCAL_DLSSNR
    modLog("%s: neural=%d original=%d look=%d blend=%.2f style=%d tone=%.2f structure=%.2f skin=%.2f",
           source, s.neural, s.neuralOriginal, s.neuralLook, s.neuralBlend, s.neuralStyle,
           s.neuralTone, s.neuralStructure, s.neuralSkin);
#endif
}

bool toggle(string_view value, bool& dest) {
    if (value == "1" || value == "true") dest = true;
    else if (value == "0" || value == "false") dest = false;
    else return false;
    return true;
}

template<typename T>
bool number(string_view value, T lo, T hi, T& dest) {
    T v{};
    auto end = value.data() + value.size();
    auto result = std::from_chars(value.data(), end, v);
    if (result.ec != std::errc{} || result.ptr != end || !(v >= lo && v <= hi)) return false;
    dest = v;
    return true;
}

bool effect(string_view value, float& dest, float maximum = 1.f) {
    float v;
    if (!number(value, -1.f, maximum, v) || (v < 0.f && v != -1.f)) return false;
    dest = v;
    return true;
}

constexpr int nativeLimit = jackson ? (streamline214 ? 6 : 4) : 0;
constexpr int multiplierLimit = latest ? 6 : nativeLimit;

string_view trim(string_view text);

bool millimetres(string_view value, float lo, float hi, float& metres) {
    float mm;
    if (!number(value, lo, hi, mm)) return false;
    metres = mm / 1000.f;
    return true;
}

bool centre(string_view value, float (&xyz)[3]) {
    float v[3];
    for (int i = 0; i < 3; ++i) {
        const auto comma = value.find(',');
        if ((comma == string_view::npos) != (i == 2)) return false;
        if (!millimetres(trim(value.substr(0, comma)), i == 2 ? 0.f : -1000.f,
                         i == 2 ? 3000.f : 1000.f, v[i])) return false;
        if (i != 2) value.remove_prefix(comma + 1);
    }
    if (v[2] != 0 && v[2] < 0.2f) return false;
    for (int i = 0; i < 3; ++i) xyz[i] = v[i];
    return true;
}

// A one-shot command, never part of a renderer snapshot. Both readers
// deliver changes under pollLock, before processing the calibration result.
enum class Calibration { Keep, Here, Middle };
Calibration pending{};

bool set(Settings& s, string_view id, string_view value, Calibration& action) {
    if (value.empty()) return false;
    if (id == "stereo.enabled") {
        // Boolean profiles normalize to true/false. Older INIs and SDK
        // clients still write the original 1/0 representation.
        if (value == "auto") s.stereoMode = StereoMode::Auto;
        else if (value == "true" || value == "1") s.stereoMode = StereoMode::Enable;
        else if (value == "false" || value == "0") s.stereoMode = StereoMode::Disable;
        else return false;
        s.enabled = effectiveStereo(s.stereoMode);
        return true;
    }
    if (id == "stereo.method") {
        if (value != "cameras" && value != "depth") return false;
        s.independent = value == "cameras";
        return true;
    }
    if (id == "stereo.separation") return number(value, 0.f, 0.08f, s.separation);
    if (id == "stereo.convergence") return number(value, 0.1f, 50.f, s.convergence);
    if (id == "stereo.max_crossed") return number(value, 0.005f, 0.05f, s.maxCrossed);
    if (id == "stereo.swap_eyes") return toggle(value, s.swapEyes);
    if (id == "stereo.protect_hud") return toggle(value, s.protectHud);
    if (id == "head.mode") {
        if (value != "off" && value != "miniature") return false;
        s.headTracking = value == "miniature";
        return true;
    }
    if (id == "head.recentre") {
        if (value == "keep") action = Calibration::Keep;
        else if (value == "here") action = Calibration::Here;
        else if (value == "middle") action = Calibration::Middle;
        else return false;
        return true;
    }
    if (id == "head.aim") {
        if (value != "hold" && value != "move") return false;
        s.holdAim = value == "hold";
        return true;
    }
    if (id == "head.motion") return number(value, 0.f, 2.f, s.headMotion);
    if (id == "head.reach") return millimetres(value, 0.f, 300.f, s.headReach);
    if (id == "head.screen_width") return millimetres(value, 200.f, 3000.f, s.panelWidth);
    if (id == "head.distance") return millimetres(value, 200.f, 3000.f, s.seatDistance);
    if (id == "head.centre") return centre(value, s.headCentre);
    if (id == "comfort.camera_shake") return number(value, 0.f, 1.f, s.cameraShake);
    if (id == "comfort.fov_scale") return number(value, 0.9f, 1.15f, s.fovScale);
    if (id == "audio.master") return number(value, 0.f, 1.f, s.audioMaster);
    if (id == "audio.sfx") return number(value, 0.f, 1.f, s.audioSfx);
    if (id == "audio.music") return number(value, 0.f, 1.f, s.audioMusic);
    if (id == "audio.dialog") return number(value, 0.f, 1.f, s.audioDialog);
    if (id == "audio.movie") return number(value, 0.f, 1.f, s.audioMovie);
    if (id == "graphics.film_grain") return effect(value, s.filmGrain);
    if (id == "graphics.chromatic_aberration") return effect(value, s.chromaticAberration);
    if (id == "graphics.lens_dirt") return effect(value, s.lensDirt);
    for (size_t i = 0; i < s.render.size(); ++i) {
        const auto& entry = graphics::renderOptions[i];
        if (id == entry.id) return number(value, -1, entry.maximum, s.render[i]);
    }
    if (id == "dlss.dlaa") return toggle(value, s.dlaa);
    if (id == "dlss.scale") {
        if (value == "6") { s.scale = 6; return true; }
        return number(value, 0, 4, s.scale) || number(value, 33, 100, s.scale);
    }
#ifdef LOCAL_DLSSNR
    if (id == "dlss.neural") return toggle(value, s.neural);
    if (id == "dlss.neural_original") return toggle(value, s.neuralOriginal);
    if (id == "dlss.neural_look") return number(value, 0, 2, s.neuralLook);
    if (id == "dlss.neural_blend") return number(value, 0.f, 1.f, s.neuralBlend);
    if (id == "dlss.neural_style") return number(value, 0, 2, s.neuralStyle);
    if (id == "dlss.neural_tone") return effect(value, s.neuralTone);
    if (id == "dlss.neural_structure") return effect(value, s.neuralStructure, 2.f);
    if (id == "dlss.neural_skin") return effect(value, s.neuralSkin);
#endif
    if (id == "dlss.prepare_mfg") return latest && toggle(value, s.prepareMfg);
    if (id == "dlss.mfg_hz" && latest) {
        if (value == "0") { s.mfgHz = 0; return true; }
        return number(value, 60, 480, s.mfgHz);
    }
    if (id == "dlss.model") {
        if (value == "0") { s.model = 0; return true; }
        if (latest && value == "1") { s.model = 1; return true; }
        return (latest || jackson) && number(value, 10, latest ? 13 : 11, s.model);
    }
    return id == "dlss.mfg" && number(value, 0, multiplierLimit, s.mfg);
}

unsigned frameLimit() {
    if (!jackson || fg::requested()) return fg::maxMultiplier();
    const auto available = dlss::maxFrameMultiplier();
    return available > nativeLimit ? nativeLimit : available;
}

const char* generationBlocker(const Settings& s) {
    const bool stereo = s.enabled && s.separation > 0;
    if (!s.prepareMfg && (s.requestedMode() >= 33 || dlss::appliedScale()))
        return "Choose a named DLSS mode or DLAA.";
    if (s.requestedMode() >= 33 && !graphics::fixedDlss())
        return "Select a fixed DLSS quality in the game.";
    if (s.neural && !s.prepareMfg) return "Enable preparation and restart.";
    if (stereo && !s.independent) return "Choose Independent cameras or mono.";
    if (fg::requested()) {
        if (!graphics::nativeFgDisabled() || dlss::gameFrameGenerationEnabled() || !dlss::stereoCompatible())
            return "Disable in-game frame generation.";
        if (auto issue = fg::presentationIssue()) return issue;
        if (!fg::prepared()) return "Waiting for virtual back buffers.";
    } else if (!jackson || (latest && (stereo || s.mfg > nativeLimit || s.prepareMfg))) {
        return "Enable preparation and restart.";
    } else if (stereo) {
        return "This build requires mono for generation.";
    } else if (!dlss::gameFrameGenerationEnabled()) {
        return "Enable DLSS Frame Generation in the game first.";
    }
    return nullptr;
}

#ifdef LOCAL_DLSSNR
const char* neuralBlocker(const Settings& s) {
    if (!fg::neuralAllowed()) return "Requires a compatible neural build";
    if (s.enabled && s.separation > 0 && !s.independent)
        return "Choose Independent cameras or mono";
    if (!graphics::nativeFgDisabled() || dlss::gameFrameGenerationEnabled() ||
        !dlss::stereoCompatible() || (!s.prepareMfg && s.mfg > 1))
        return "Disable in-game frame generation";
    if (auto issue = fg::presentationIssue()) return issue;
    if (!fg::neuralAvailable()) return "Check DLSS and the local neural runtime";
    return nullptr;
}
#endif

const char* unavailable(string_view id, const Settings& s) {
#ifdef LOCAL_DLSSNR
    if (id == "dlss.neural" && s.neural) return neuralBlocker(s);
#endif
    if (id.starts_with("graphics.") && !graphics::available())
        return "This game build has no compatible graphics hook.";
    if (id == "comfort.camera_shake" && !comfort::available())
        return "Camera shake control is unavailable on this game build.";
    if (id == "comfort.fov_scale" && !comfort::fovAvailable())
        return "Field of view control is unavailable on this game build.";
    if (id.starts_with("audio.") && !audio::available())
        return "Audio control is unavailable on this game build.";
    if (id == "dlss.mfg_hz" && s.mfgHz) {
        if (!fg::requested()) return "Enable frame generation preparation and restart.";
        if (auto issue = fg::presentationIssue()) return issue;
        if (!fg::prepared()) return "Waiting for virtual back buffers.";
    }
    if (id == "dlss.scale" && !jackson && !latest && s.scale == 6)
        return "Firefly requires the updated runtime for DLAA.";
    if (id == "dlss.scale" && s.dlaa)
        return "Turn off Force DLAA before changing the render resolution.";
    if (id == "dlss.scale" && s.scale > 33 && s.scale < 50)
        return "Choose Ultra Performance (33%) or enter 50 to 100 percent.";
    if ((!jackson && id == "dlss.model") || id == "dlss.dlaa" || id == "dlss.scale") {
        if (!graphics::canRefreshDlss())
            return "This game build cannot refresh DLSS during play.";
        if (!graphics::nativeFgDisabled() || s.generationBlocksRefresh() || dlss::gameFrameGenerationEnabled())
            return "Turn off frame generation before changing DLSS.";
        if (s.requestedMode() >= 33) {
            if (!graphics::fixedDlss()) return "Select a fixed DLSS quality in the game first.";
            if (!dlss::supportsCustomScale(s.requestedMode()))
                return "This DLSS session cannot use that render percentage.";
        }
    }
    if (id == "dlss.mfg" && s.mfg > 1) {
        if (auto issue = generationBlocker(s)) return issue;
        if (static_cast<unsigned>(s.mfg) > frameLimit())
            return "The active DLSS runtime has not reported support for this multiplier.";
    }
    return nullptr;
}

int onValues(void*, const quiver_value* data, int n) {
    Settings next = get();
    auto apply = [&](const quiver_value& v) {
        Settings candidate = next;
        auto action = pending;
        if (!live(v.id) || !v.text || !set(candidate, v.id, v.text, action))
            quiver_reject(sdk, v.id, "This build cannot apply that value during play.");
        else if (string_view(v.id) == "head.recentre" && action != Calibration::Keep &&
                 !(candidate.headTracking && candidate.enabled && candidate.independent && candidate.separation > 0))
            quiver_reject(sdk, v.id, "Enable Window view and Independent cameras to calibrate.");
        else if (auto reason = unavailable(v.id, candidate))
            quiver_reject(sdk, v.id, reason);
        else {
            next = candidate;
            pending = action;
        }
    };
    // Set the stereo method before validating generation, and validate the
    // resolution against the final multiplier and Force DLAA state.
    for (int pass = 0; pass < 4; ++pass) {
        for (int i = 0; i < n; ++i) {
            const string_view id = data[i].id;
            const int order = id == "dlss.neural" || id == "head.recentre" ? 3 :
                              id == "dlss.scale" ? 2 : id == "dlss.mfg" ? 1 : 0;
            if (order == pass) apply(data[i]);
        }
    }
    publish(next, "Quiver settings");
    return 0;
}

string_view trim(string_view text) {
    auto start = text.find_first_not_of(" \t\r");
    if (start == string_view::npos) return {};
    return text.substr(start, text.find_last_not_of(" \t\r") - start + 1);
}

bool parseIni(string_view text, Settings& result, Calibration& action) {
    string_view section;
    bool found = false;
    while (!text.empty()) {
        auto end = text.find('\n');
        auto line = text.substr(0, end);
        text.remove_prefix(end == string_view::npos ? text.size() : end + 1);
        line = trim(line.substr(0, line.find_first_of(";#")));
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            section = trim(line.substr(1, line.size() - 2));
            continue;
        }
        auto eq = line.find('=');
        if (eq == string_view::npos) return false;
        auto key = trim(line.substr(0, eq));
        for (string_view id : options) {
            auto dot = id.find('.');
            if (section != id.substr(0, dot) || key != id.substr(dot + 1)) continue;
            if (!set(result, id, trim(line.substr(eq + 1)), action)) return false;
            found = true;
        }
    }
    return found;
}

void readIni(bool startup) {
    static const auto path = modFile(L".ini");
    static FILETIME stamp{};
    static Settings previous;
    static Calibration previousAction{};
    WIN32_FILE_ATTRIBUTE_DATA attr;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attr) ||
        !CompareFileTime(&stamp, &attr.ftLastWriteTime)) return;
    char data[8192];
    DWORD size = attr.nFileSizeLow;
    if (!size || size > sizeof data || attr.nFileSizeHigh) return;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD len;
    bool read = ReadFile(file, data, size, &len, nullptr) && len == size;
    CloseHandle(file);
    if (!read) return;
    stamp = attr.ftLastWriteTime;
    Settings parsed;
    Calibration action{};
    if (!parseIni({data, len}, parsed, action)) {
        modLog("Invalid " MOD_ID ".ini, keeping previous settings");
        return;
    }
#ifdef LOCAL_DLSSNR
    if (parsed.neural && !fg::neuralAllowed()) {
        parsed.neural = false;
        modLog("Ignoring dlss.neural on unsupported build");
    }
#endif
    Settings next = parsed;
    if (!startup) {
        // The SDK can apply a session-only override without rewriting the INI.
        // File edits should only replace values that actually changed on disk.
        next = get();
        if (parsed.stereoMode != previous.stereoMode) next.stereoMode = parsed.stereoMode;
        if (parsed.independent != previous.independent) next.independent = parsed.independent;
        if (parsed.separation != previous.separation) next.separation = parsed.separation;
        if (parsed.convergence != previous.convergence) next.convergence = parsed.convergence;
        if (parsed.maxCrossed != previous.maxCrossed) next.maxCrossed = parsed.maxCrossed;
        if (parsed.swapEyes != previous.swapEyes) next.swapEyes = parsed.swapEyes;
        if (parsed.protectHud != previous.protectHud) next.protectHud = parsed.protectHud;
        if (parsed.headTracking != previous.headTracking) next.headTracking = parsed.headTracking;
        if (parsed.holdAim != previous.holdAim) next.holdAim = parsed.holdAim;
        if (parsed.headMotion != previous.headMotion) next.headMotion = parsed.headMotion;
        if (parsed.headReach != previous.headReach) next.headReach = parsed.headReach;
        if (parsed.panelWidth != previous.panelWidth) next.panelWidth = parsed.panelWidth;
        if (parsed.seatDistance != previous.seatDistance) next.seatDistance = parsed.seatDistance;
        if (std::memcmp(parsed.headCentre, previous.headCentre, sizeof parsed.headCentre))
            std::memcpy(next.headCentre, parsed.headCentre, sizeof next.headCentre);
        if (action != previousAction) pending = action;
        if (parsed.cameraShake != previous.cameraShake) next.cameraShake = parsed.cameraShake;
        if (parsed.fovScale != previous.fovScale) next.fovScale = parsed.fovScale;
        if (parsed.audioMaster != previous.audioMaster) next.audioMaster = parsed.audioMaster;
        if (parsed.audioSfx != previous.audioSfx) next.audioSfx = parsed.audioSfx;
        if (parsed.audioMusic != previous.audioMusic) next.audioMusic = parsed.audioMusic;
        if (parsed.audioDialog != previous.audioDialog) next.audioDialog = parsed.audioDialog;
        if (parsed.audioMovie != previous.audioMovie) next.audioMovie = parsed.audioMovie;
        if (parsed.filmGrain != previous.filmGrain) next.filmGrain = parsed.filmGrain;
        if (parsed.chromaticAberration != previous.chromaticAberration) next.chromaticAberration = parsed.chromaticAberration;
        if (parsed.lensDirt != previous.lensDirt) next.lensDirt = parsed.lensDirt;
        for (size_t i = 0; i < next.render.size(); ++i)
            if (parsed.render[i] != previous.render[i]) next.render[i] = parsed.render[i];
        if ((jackson || graphics::canRefreshDlss()) && parsed.model != previous.model)
            next.model = parsed.model;
        if (graphics::canRefreshDlss()) {
            if (parsed.dlaa != previous.dlaa) next.dlaa = parsed.dlaa;
            if (parsed.scale != previous.scale) next.scale = parsed.scale;
        }
        if (parsed.mfg != previous.mfg) next.mfg = parsed.mfg;
        if (parsed.mfgHz != previous.mfgHz) next.mfgHz = parsed.mfgHz;
        if (parsed.neural != previous.neural) next.neural = parsed.neural;
        if (parsed.neuralOriginal != previous.neuralOriginal) next.neuralOriginal = parsed.neuralOriginal;
        if (parsed.neuralLook != previous.neuralLook) next.neuralLook = parsed.neuralLook;
        if (parsed.neuralStyle != previous.neuralStyle) next.neuralStyle = parsed.neuralStyle;
        if (parsed.neuralBlend != previous.neuralBlend) next.neuralBlend = parsed.neuralBlend;
        if (parsed.neuralTone != previous.neuralTone) next.neuralTone = parsed.neuralTone;
        if (parsed.neuralStructure != previous.neuralStructure) next.neuralStructure = parsed.neuralStructure;
        if (parsed.neuralSkin != previous.neuralSkin) next.neuralSkin = parsed.neuralSkin;
    }
    // Remember the raw value so an unsupported edit resets just the scale,
    // once. Later edits to other keys preserve session-only overrides.
    // A stale command in a profile must not trigger a measurement on launch.
    previousAction = action;
    previous = parsed;
    next.enabled = effectiveStereo(next.stereoMode);
    if (!jackson && !latest && (next.dlaa || next.scale == 6)) {
        modLog("Stock DLSS has no DLAA support, returning to the game setting");
        next.dlaa = false;
        next.scale = 0;
    }
    if (next.scale > 33 && next.scale < 50) {
        modLog("Unsupported DLSS scale %d%%, returning to the game setting", next.scale);
        next.scale = 0;
    }
    publish(next, startup ? "settings loaded" : "settings reloaded");
}

void calibrate() {
    static bool down;
    const auto action = pending;
    pending = Calibration::Keep;
    if (action != Calibration::Keep) quiver_changed(sdk, "head.recentre", "keep", 1);
    const auto s = get();
    if (!s.headTracking || !s.enabled || !s.independent || s.separation <= 0) {
        down = false;
        return;
    }
    const bool pressed = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
    DWORD process{};
    if (pressed && !down) GetWindowThreadProcessId(GetForegroundWindow(), &process);
    down = pressed;
    if (action == Calibration::Middle) head::clear();
    else if (action == Calibration::Here || process == GetCurrentProcessId()) head::recenter();

    // Only a deliberate calibration yields a centre. Keep raw eye samples
    // out of telemetry, logs and files. The SDK saves whole millimetres.
    float xyz[3];
    if (!head::takeCentre(xyz)) return;
    if (!(std::abs(xyz[0]) <= 1 && std::abs(xyz[1]) <= 1 &&
          (xyz[2] == 0 || (xyz[2] >= .2f && xyz[2] <= 3)))) return;
    long mm[3];
    for (int i = 0; i < 3; ++i) {
        mm[i] = std::lround(xyz[i] * 1000);
        xyz[i] = mm[i] / 1000.f;
    }
    char text[64];
    std::snprintf(text, sizeof text, "%ld,%ld,%ld", mm[0], mm[1], mm[2]);
    // A "changed" notification need not echo back as a live edit. Publish
    // the saved centre locally so the next manual edit can undo it.
    AcquireSRWLockExclusive(&valueLock);
    std::memcpy(active.headCentre, xyz, sizeof xyz);
    ReleaseSRWLockExclusive(&valueLock);
    if (quiver_connected(sdk)) quiver_changed(sdk, "head.centre", text, 1);
}

const char* trackingStatus(const Settings& s, bool showingPair) {
    if (!s.headTracking) return "Off";
    if (!s.enabled || s.separation <= 0) return "Enable Stereo 3D and eye separation";
    if (!s.independent) return "Choose Independent cameras";
    if (!showingPair) return "Waiting for both cameras";
    switch (head::status()) {
    case head::Status::off: return "Waiting for tracking";
    case head::Status::centred: return "Centred, waiting for viewer";
    case head::Status::tracked: return "Tracking eyes";
    case head::Status::held: return "Tracking lost, holding view";
    case head::Status::measuring: return "Measuring centre, hold still";
    case head::Status::timedOut: return "No stable reading, press F8 to retry";
    case head::Status::missing: return "Check hypxr-eyes on this display";
    }
    return "Unavailable";
}
}

void init() {
    static std::once_flag once;
    std::call_once(once, [] {
        readIni(true);
        refreshAuto();
        sdk = quiver_open(MOD_ID, nullptr, QUIVER_POLL | QUIVER_NO_SNAPSHOT);
        quiver_on_values_cb(sdk, onValues, nullptr);
        for (const char* id : options)
            if (live(id)) quiver_handle_option(sdk, id);
        packing = quiver_metric_declare(sdk, "output", QUIVER_TEXT, R"({"label":"Stereo output"})");
        pairStatus = quiver_metric_declare(sdk, "eyes", QUIVER_TEXT, R"({"label":"Eye pair"})");
        headStatus = quiver_metric_declare(sdk, "head.eyes", QUIVER_TEXT, R"({"label":"Window view follows"})");
        scaling = quiver_metric_declare(sdk, "dlss", QUIVER_TEXT, R"({"label":"DLSS request"})");
        renderSettings = quiver_metric_declare(sdk, "graphics", QUIVER_TEXT, R"({"label":"Graphics hook"})");
        if constexpr (latest) {
            baseViews = quiver_metric_declare(sdk, "base_views", QUIVER_GAUGE,
                R"({"label":"Views per base frame","unit":"count","order":100,"roles":["frame.base.views"]})");
            baseFps = quiver_metric_declare(sdk, "base_fps", QUIVER_GAUGE,
                R"({"label":"Base FPS","unit":"fps","roles":["fps.base"]})");
            generatedFps = quiver_metric_declare(sdk, "generated_fps", QUIVER_GAUGE,
                R"({"label":"Generated FPS","unit":"fps","roles":["fps.generated"]})");
            fgRatio = quiver_metric_declare(sdk, "fg_ratio", QUIVER_GAUGE,
                R"({"label":"FG multiplier","unit":"x","roles":["fg.ratio"]})");
            fgActive = quiver_metric_declare(sdk, "fg_active", QUIVER_STATE,
                R"({"label":"Frame generation","roles":["fg.state"],"values":[{"value":"off","label":"Off","level":"dim"},{"value":"on","label":"On"}]})");
        }
#ifdef LOCAL_DLSSNR
        neural = quiver_metric_declare(sdk, "neural", QUIVER_TEXT, R"({"label":"Neural rendering"})");
#endif
        if constexpr (jackson || latest) {
            frameGeneration = quiver_metric_declare(sdk, "generation", QUIVER_TEXT, R"({"label":"Frame generation request"})");
            presented = quiver_metric_declare(sdk, "presented", QUIVER_GAUGE,
                R"({"label":"Presents per frame/pair","unit":"x","help":"Average presents per rendered frame or complete stereo pair. Zero means unavailable."})");
        }
        modLog(MOD_NAME " " MOD_VERSION " initialized");
    });
}

Settings get() {
    AcquireSRWLockShared(&valueLock);
    Settings snapshot = active;
    ReleaseSRWLockShared(&valueLock);
    return snapshot;
}

void poll() {
    if (!TryAcquireSRWLockExclusive(&pollLock)) return;
    refreshAuto();
    static ULONGLONG nextRead;
    auto now = GetTickCount64();
    if (now >= nextRead) {
        nextRead = now + 250;
        readIni(false);
        audio::report();
    }
    quiver_poll(sdk);
    calibrate();
    ReleaseSRWLockExclusive(&pollLock);
}

void reportSyncOverride(bool applied) {
    if (syncOverridden.exchange(applied) != applied)
        modLog("DLSS-G VSync: %s", applied ? "launch override, interval 1 -> 0" : "using game interval");
}

static void reportFrame(const eyes::Frame* frame, bool packed, const char* pairIssue) {
    const Settings s = get();
    const bool wantsStereo = s.enabled && s.separation > 0;
    const bool fgBlocksStereo = wantsStereo && !dlss::stereoCompatible();
    const char* stereoBlocker = fgBlocksStereo ? "Disable DLSS frame generation" :
        wantsStereo && graphics::fsrFrameGeneration() ? "Disable FSR frame generation" : pairIssue;

    // Present can move between threads. A left eye or suppressed mixed-size
    // pair repeats the last complete pair, including its latched eye order.
    static SRWLOCK outputLock = SRWLOCK_INIT;
    static bool complete, rightFirst;
    static uint64_t pair;
    AcquireSRWLockExclusive(&outputLock);
    if (!packed || !frame || !frame->stereo || frame->eye > 1 || pairIssue) {
        complete = false;
    } else if (frame->eye == 1 && !frame->suppress) {
        complete = true;
        pair = frame->pair;
        rightFirst = frame->swap;
    }
    quiver_set_stereo_eye_order(sdk, complete ? rightFirst : s.swapEyes);
    if (!packed && wantsStereo && stereoBlocker)
        quiver_set_stereo_layout_reason(sdk, "mono", "stereo-blocked", stereoBlocker);
    else
        quiver_set_stereo_layout(sdk, packed ? "hsbs" : "mono");

    if (quiver_connected(sdk)) {
        if constexpr (latest) {
            // One sampler under outputLock, even if deferred flips retire
            // elsewhere. Quiver prefers its own fresh Reflex counts.
            static fg::PresentationRates rates;
            const auto counts = fg::presentationCounts();
            // One completed camera pair can span two application frames.
            // Clear the hint on the first mono, blocked or native FG frame.
            quiver_gauge(sdk, baseViews, complete && counts.stereo && !counts.nativeGeneration ? 2 : 1);
            if (auto sample = rates.update(counts, fg::PresentationRates::Clock::now())) {
                quiver_state(sdk, fgActive, sample->generated > 0 ? "on" : "off");
                if (sample->base > 0) {
                    quiver_gauge(sdk, baseFps, sample->base);
                    quiver_gauge(sdk, generatedFps, sample->generated);
                    quiver_gauge(sdk, fgRatio, sample->ratio);
                }
            }
        }
        const char* output = "Mono";
        const char* status = "Off";
        char pairText[64];
        if (frame && complete) {
            output = "Half SBS, cameras";
            const char* history = !dlss::superResolutionActive() ? ", no DLSS history" :
                                  dlss::independentHistory() ? ", split DLSS history" : ", reset requested";
            std::snprintf(pairText, sizeof pairText, "Pair %llu complete%s",
                          static_cast<unsigned long long>(pair), history);
            status = pairText;
        } else if (frame) {
            output = packed ? "Half SBS, flat" : "Mono";
            status = !wantsStereo ? "Off" : stereoBlocker ? stereoBlocker : "Waiting for both cameras";
        } else if (packed) {
            output = stereo::hasDepth() ? "Half SBS, depth" : "Half SBS, flat";
            status = "Legacy depth reprojection";
        } else if (wantsStereo) {
            status = stereoBlocker ? stereoBlocker : s.independent ? "Waiting for both cameras" : "Waiting for depth output";
        }
        quiver_text(sdk, packing, output);
        quiver_text(sdk, pairStatus, status);
    }
    const bool showingPair = complete;
    ReleaseSRWLockExclusive(&outputLock);

    // The SDK keeps the last value while connected. Format text at HUD
    // cadence, independent of swapchain refresh rate and generated frames.
    static thread_local ULONGLONG nextUpdate;
    auto now = GetTickCount64();
    if (now < nextUpdate || !quiver_connected(sdk)) return;
    nextUpdate = now + 100;
    quiver_text(sdk, headStatus, trackingStatus(s, showingPair));
    quiver_text(sdk, renderSettings, graphics::available() ? "Render snapshot active" : "No render snapshot");
#ifdef LOCAL_DLSSNR
    const char* neuralStatus = !s.neural ? "Off" : neuralBlocker(s);
    char description[80];
    if (!neuralStatus) {
        constexpr const char* looks[] = {"Subtle", "Balanced", "Full"};
        const char* state = s.neuralStrength() == 0 ? "Original" :
                            fg::neuralActive() ? "Active" : "Waiting";
        std::snprintf(description, sizeof description, "%s, %s %c, blend %.0f%%",
                      state, looks[s.neuralLook], 'A' + s.neuralStyle, s.neuralBlend * 100);
        neuralStatus = description;
    }
    quiver_text(sdk, neural, neuralStatus);
#endif

    char text[96];
    const bool percentage = s.requestedMode() >= 33;
    if (!dlss::superResolutionActive()) {
        quiver_text(sdk, scaling, (s.requestedMode() || s.model) ? "Waiting for DLSS" : "Inactive");
    } else {
        const int preset = dlss::appliedModel();
        constexpr const char* modes[] = {"DLSS", "Performance", "Balanced", "Quality",
                                         "Ultra Performance", "Ultra Quality", "DLAA"};
        const auto index = static_cast<unsigned>(dlss::appliedMode());
        const char* mode = index < std::size(modes) ? modes[index] : "DLSS";
        char custom[24];
        if (percentage) {
            std::snprintf(custom, sizeof custom, "DLSS %d%%", s.requestedMode());
            mode = !jackson && !latest && s.requestedMode() == 100 && index == 3 ?
                   "Quality at 100%" : custom;
        }
        if (percentage && dlss::appliedScale() != s.requestedMode()) {
            if (!graphics::fixedDlss()) std::snprintf(text, sizeof text, "Select fixed DLSS quality");
            else if (s.generationBlocksRefresh() || !graphics::nativeFgDisabled() || dlss::gameFrameGenerationEnabled())
                std::snprintf(text, sizeof text, "Disable frame generation");
            else if (dlss::supportsCustomScale(s.requestedMode()))
                std::snprintf(text, sizeof text, "Waiting for %s", mode);
            else std::snprintf(text, sizeof text, "Custom scale unavailable");
        } else if (!percentage && s.requestedMode() && static_cast<unsigned>(s.requestedMode()) != index)
            std::snprintf(text, sizeof text, "Waiting for %s", modes[s.requestedMode()]);
        else if (s.model != preset)
            std::snprintf(text, sizeof text, "%s, waiting for preset change", mode);
        else if (preset == 1)
            std::snprintf(text, sizeof text, "%s, Recommended", mode);
        else if (preset >= 10 && preset <= 13)
            std::snprintf(text, sizeof text, "%s, preset %c", mode, 'A' + preset - 1);
        else
            std::snprintf(text, sizeof text, "%s, game preset", mode);
        quiver_text(sdk, scaling, text);
    }
    if constexpr (jackson || latest) {
        const bool direct = fg::requested();
        const auto limit = frameLimit();
        const char* status = nullptr;
        float ratio = 0;
        if (fgBlocksStereo) status = stereoBlocker;
        else if (s.mfg == 1) status = "Off";
        else if (!s.mfg && direct) {
            status = generationBlocker(s);
            if (!status) status = "Prepared, choose 2x or higher";
        }
        else if (!s.mfg && wantsStereo) status = "Off during stereo";
        else if (!s.mfg) {
            status = "Game setting";
            if (jackson) ratio = dlss::presentationRatio();
        } else if (auto reason = generationBlocker(s)) status = reason;
        else if (!limit) status = "Waiting for runtime capabilities";
        else if (static_cast<unsigned>(s.mfg) > limit) {
            std::snprintf(text, sizeof text, "Unsupported, limit %ux", limit);
            status = text;
        } else if (direct && !dlss::superResolutionActive()) status = "Select fixed DLSS or DLAA";
        else if (direct && dlss::appliedScale() != (percentage ? s.requestedMode() : 0))
            status = "Waiting for DLSS resolution change";
        else if (wantsStereo && !showingPair) status = "Waiting for a complete camera pair";
        else {
            std::snprintf(text, sizeof text, "%dx requested, %s, limit %ux%s", s.mfg,
                          wantsStereo ? "stereo pairs" : direct ? "mono" : "in-game", limit,
                          syncOverridden.load() ? ", VSync off" : "");
            status = text;
            ratio = direct ? fg::presentationRatio() : dlss::presentationRatio();
        }
        quiver_text(sdk, frameGeneration, status);
        quiver_gauge(sdk, presented, ratio);
    }
}

void report(bool stereoActive) {
    reportFrame(nullptr, stereoActive, nullptr);
}

void reportPair(const eyes::Frame& frame, bool packed, const char* issue) {
    reportFrame(&frame, packed, issue);
}
}
