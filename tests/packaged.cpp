// Load a byte-identical copy of the packaged DXGI proxy without starting
// either game. The test driver acts as its frame loop and its Quiver peer.
#include "settings.h"
#include "sdk_peer.h"

#include <cstdlib>
#include <cstdio>

static void checkHeadTracking() {
    // Exercise the live protocol without opening a game or polling a sensor.
    send(R"({"t":"set","seq":90,"values":{"head.mode":{"text":"miniature"},"head.aim":{"text":"move"}}})");
    auto ack = receive();
    assert(ack.find("\"seq\":90") != std::string::npos && ack.find("rejected") == std::string::npos);
    send(R"({"t":"set","seq":91,"values":{"head.mode":{"text":"invalid"}}})");
    ack = receive();
    assert(ack.find("\"seq\":91") != std::string::npos && ack.find("\"rejected\":{\"head.mode\"") != std::string::npos);
    send(R"({"t":"set","seq":92,"values":{"head.mode":{"text":"off"},"head.aim":{"text":"hold"}}})");
    ack = receive();
    assert(ack.find("\"seq\":92") != std::string::npos && ack.find("rejected") == std::string::npos);
}

static void checkStereoMode(const std::string& mod, decltype(&settings::reportPair) reportPair, bool stereoDisplay) {
    // A missing camera always produces mono output. Only a stereo request
    // should tell Quiver that the camera blocked it. Alternate active and
    // inactive probes because the SDK coalesces identical layout reports.
    auto probe = [&](bool requested) {
        reportPair({}, false, "Camera hook unavailable");
        auto layout = receive();
        assert(layout.find("\"layout\":\"mono\"") != std::string::npos);
        assert((layout.find("stereo-blocked") != std::string::npos) == requested);
    };
    int seq = 80;
    auto setMode = [&](const char* value, bool invalid = false) {
        char msg[160];
        std::snprintf(msg, sizeof msg, R"({"t":"set","seq":%d,"values":{"stereo.enabled":{"text":"%s"}}})", seq, value);
        send(msg);
        auto ack = receive();
        assert(ack.find("\"seq\":" + std::to_string(seq)) != std::string::npos);
        assert((ack.find("\"rejected\":{\"stereo.enabled\"") != std::string::npos) == invalid);
        ++seq;
    };
    probe(stereoDisplay);
    setMode(stereoDisplay ? "false" : "true");
    setMode("invalid", true);
    probe(!stereoDisplay); // Rejection must preserve the explicit override.
    setMode("auto");
    probe(stereoDisplay);
    if (!stereoDisplay) {
        setMode("true");
        probe(true);
    }

    // The harness runs on a disposable copy of the package INI.
    for (int legacy : {0, 1}) {
        FILE* file = std::fopen((mod + ".ini").c_str(), "wb");
        assert(file);
        assert(std::fprintf(file, "[stereo]\nenabled=%d\n", legacy) > 0);
        assert(!std::fclose(file));
        Sleep(300);
        poll();
        probe(legacy != 0);
    }
}

int main(int argc, char** argv) {
    assert(argc > 6);
    const std::string mod = argv[1];
    HMODULE dll = LoadLibraryW(L".\\packaged.dll");
    assert(dll);
    // The test runner resolves the C++ entry points from this build's
    // own symbol table, so production exports stay limited to DXGI.
    const auto symbol = [dll](const char* rva) {
        return reinterpret_cast<unsigned char*>(dll) + std::strtoul(rva, nullptr, 16);
    };
    auto init = reinterpret_cast<decltype(&settings::init)>(symbol(argv[2]));
    auto tick = reinterpret_cast<decltype(&settings::poll)>(symbol(argv[3]));
    auto report = reinterpret_cast<decltype(&settings::report)>(symbol(argv[4]));
    auto reportPair = std::string(argv[5]) == "0" ? nullptr :
        reinterpret_cast<decltype(&settings::reportPair)>(symbol(argv[5]));
    openPeer(tick);
    init();
    assert(ConnectNamedPipe(pipeHandle, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED);
    assert(receive().find("\"mod\":\"" + mod + "\"") != std::string::npos);
    send(R"({"t":"welcome","proto":3,"caps":["options","metrics"],"values":{}})");
    auto options = receive();
    const std::string hint = argv[6];
    const bool autoStereo = hint == "--auto-hsbs" || hint == "--auto-mono";
    for (int i = autoStereo ? 7 : 6; i < argc; ++i) {
        if (options.find(std::string("\"") + argv[i] + "\"") == std::string::npos) {
            std::fprintf(stderr, "Missing live option %s in %s\n", argv[i], mod.c_str());
            return 1;
        }
    }
    auto metrics = receive();
    assert(metrics.find(mod + ".output") != std::string::npos);
    if (options.find("\"head.mode\"") != std::string::npos) {
        assert(metrics.find(mod + ".head.eyes") != std::string::npos);
        checkHeadTracking();
    }
    if (autoStereo) {
        assert(reportPair);
        checkStereoMode(mod, reportPair, hint == "--auto-hsbs");
    }
    // The DLL must take a valid edit and reject invalid values independently.
    if (reportPair) {
        send(R"({"t":"set","seq":40,"values":{"stereo.method":{"text":"depth"}}})");
        assert(receive().find("rejected") == std::string::npos);
    }
    send(R"({"t":"set","seq":1,"values":{"stereo.enabled":{"text":"1"},"stereo.swap_eyes":{"text":"1"},"stereo.convergence":{"text":"-2"}}})");
    auto ack = receive();
    assert(ack.find("\"rejected\":{\"stereo.convergence\"") != std::string::npos);
    report(true);
    const auto started = GetTickCount64();
    auto layout = receive();
    // Eye order and packing have separate SDK setters. The writer can
    // publish the new order with the final blocked Auto probe's old layout.
    if (autoStereo && layout == R"({"t":"stereo","layout":"mono","code":"stereo-blocked","text":"Camera hook unavailable","right_first":true})")
        layout = receive();
    assert(GetTickCount64() - started < 3000);
    assert(layout == R"({"t":"stereo","layout":"hsbs","right_first":true})");
    send(R"({"t":"set","seq":2,"values":{"stereo.swap_eyes":{"text":"0"}}})");
    assert(receive().find("rejected") == std::string::npos);
    report(true);
    assert(receive().find("\"right_first\":false") != std::string::npos);
    // There is no game hooked in this process. A native effect must fail.
    send(R"({"t":"set","seq":3,"values":{"graphics.film_grain":{"text":"0"}}})");
    assert(receive().find("\"rejected\":{\"graphics.film_grain\"") != std::string::npos);
    if (reportPair) checkPairs(mod, reportPair, report);
    else {
        send("{\"t\":\"metrics_ok\",\"ids\":{\"" + mod + ".output\":1}}");
        assert(receive().find("Half SBS, flat") != std::string::npos);
    }
    std::printf("%s packaged DLL SDK passed\n", mod.c_str());
}
