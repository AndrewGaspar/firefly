#pragma once

#include <windows.h>
#include <cassert>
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
}
