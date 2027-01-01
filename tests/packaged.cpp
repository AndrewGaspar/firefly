// Load a byte-identical copy of the packaged DXGI proxy without starting
// either game. The test driver acts as its frame loop and its Quiver peer.
#include "settings.h"
#include "sdk_peer.h"

#include <cstdlib>
#include <cstdio>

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
    for (int i = 6; i < argc; ++i) {
        if (options.find(std::string("\"") + argv[i] + "\"") == std::string::npos) {
            std::fprintf(stderr, "Missing live option %s in %s\n", argv[i], mod.c_str());
            return 1;
        }
    }
    auto metrics = receive();
    assert(metrics.find(mod + ".output") != std::string::npos);
    // The DLL must take a valid edit and reject invalid values independently.
    if (reportPair) {
        send(R"({"t":"set","seq":40,"values":{"stereo.method":{"text":"depth"}}})");
        assert(receive().find("rejected") == std::string::npos);
    }
    send(R"({"t":"set","seq":1,"values":{"stereo.enabled":{"text":"1"},"stereo.swap_eyes":{"text":"1"},"stereo.convergence":{"text":"-2"}}})");
    auto ack = receive();
    assert(ack.find("\"rejected\":{\"stereo.convergence\"") != std::string::npos);
    report(true);
    auto layout = receive();
    assert(layout.find("hsbs") != std::string::npos && layout.find("\"right_first\":true") != std::string::npos);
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
