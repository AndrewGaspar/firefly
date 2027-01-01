#pragma once

#include <windows.h>
#include "eyes.h"
#include "settings.h"
#include <cassert>
#include <initializer_list>
#include <string>

namespace {
HANDLE pipeHandle;
void (*poll)();

void openPeer(void (*onTick)()) {
    poll = onTick;
    const char* pipeName = R"(\\.\pipe\firefly-sdk-test)";
    pipeHandle = CreateNamedPipeA(pipeName, PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE, 1, 65536, 65536, 0, nullptr);
    assert(pipeHandle != INVALID_HANDLE_VALUE);
    assert(SetEnvironmentVariableA("QUIVER_MODS_PIPE", pipeName));
}

void send(const std::string& json) {
    DWORD len = json.size(), n;
    assert(WriteFile(pipeHandle, &len, sizeof len, &n, nullptr) && n == sizeof len);
    assert(WriteFile(pipeHandle, json.data(), len, &n, nullptr) && n == len);
}

std::string receive() {
    DWORD len, n;
    ULONGLONG start = GetTickCount64();
    do {
        assert(GetTickCount64() - start < 3000);
        Sleep(5);
        poll();
        assert(PeekNamedPipe(pipeHandle, nullptr, 0, nullptr, &n, nullptr));
    } while (n < sizeof len);
    assert(ReadFile(pipeHandle, &len, sizeof len, &n, nullptr) && n == sizeof len);
    assert(len > 0 && len < 65536);
    std::string json(len, '\0');
    assert(ReadFile(pipeHandle, json.data(), len, &n, nullptr) && n == len);
    return json;
}

// The SDK coalesces metrics independently of layouts and acknowledgments.
void expect(std::initializer_list<const char*> parts) {
    std::string all;
    for (int i = 0; i < 8; ++i) {
        all += receive();
        bool seen = true;
        for (auto text : parts) seen &= all.find(text) != std::string::npos;
        if (seen) return;
    }
    assert(false && "missing SDK report");
}

void checkPairs(const std::string& mod, decltype(&settings::reportPair) reportPair,
                decltype(&settings::report) report) {
    send("{\"t\":\"metrics_ok\",\"ids\":{\"" + mod + ".output\":1,\"" + mod + ".eyes\":2}}");
    expect({"Half SBS, flat", "Legacy depth reprojection"});
    send(R"({"t":"set","seq":60,"values":{"stereo.method":{"text":"cameras"},"stereo.swap_eyes":{"text":"0"}}})");
    expect({"\"seq\":60"});
    eyes::Frame eye{};
    eye.stereo = true;
    eye.pair = 12;
    reportPair(eye, true, "Waiting for matching eyes");
    expect({"Waiting for matching eyes"});
    eye.eye = 1;
    reportPair(eye, true, nullptr);
    expect({"Half SBS, cameras", "Pair 12 complete"});
    send(R"({"t":"set","seq":61,"values":{"stereo.swap_eyes":{"text":"1"}}})");
    expect({"\"seq\":61"});
    eye.eye = 0;
    eye.swap = true;
    eye.pair = 13;
    reportPair(eye, true, nullptr);
    // The next left eye repeats the previous pair. Do not change the
    // reported order until the new right eye has completed the pair.
    expect({"Pair 12 complete"});
    eye.eye = 1;
    reportPair(eye, true, nullptr);
    expect({"\"right_first\":true", "Pair 13 complete"});
    reportPair({}, false, "Camera hook unavailable");
    expect({"\"layout\":\"mono\"", "stereo-blocked", "Camera hook unavailable", "\"1\":\"Mono\""});
    send(R"({"t":"set","seq":62,"values":{"stereo.method":{"text":"depth"}}})");
    expect({"\"seq\":62"});
    report(true);
    expect({"\"layout\":\"hsbs\"", "Half SBS, flat", "Legacy depth reprojection"});
}
}
