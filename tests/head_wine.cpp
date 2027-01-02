// Driven by tests/head-wine. No SDK or real viewer required.
#include "../src/head.h"
#include "../src/settings.h"
#include <windows.h>
#include <cmath>
#include <cstdio>

namespace settings {
bool enabled = true;
Settings get() {
    Settings s;
    s.headTracking = enabled;
    s.independent = s.enabled = true;
    s.headMotion = 1;
    s.headReach = .2f;
    s.panelWidth = .597f;
    s.seatDistance = .6f;
    return s;
}
} // namespace settings

int main(int argc, char** argv) {
    if (argc != 2 || !SetEnvironmentVariableA("XDG_RUNTIME_DIR", argv[1])) return 2;
    unsigned pair = 0;
    auto poll = [&](DWORD duration) {
        head::Shift view{};
        const auto start = GetTickCount();
        do {
            view = head::sample(++pair, false, 16.f / 9, false);
            Sleep(10);
        } while (GetTickCount() - start < duration);
        return view;
    };
    auto signal = [](const char* message) {
        std::puts(message);
        std::fflush(stdout);
    };
    signal("START");
    poll(300);
    signal("EXISTING");
    auto view = poll(2100);
    if (head::status() != head::Status::tracked || std::abs(view.x - .12f / .597f) > .001f ||
        std::abs(view.scale - 1.1f) > .001f)
        return 10;
    head::recenter();
    view = poll(820);
    float xyz[3]{};
    if (!head::takeCentre(xyz) || std::abs(view.x) > .001f || std::abs(xyz[2] - .66f) > .001f) return 11;
    head::clear();
    view = poll(50);
    if (!head::takeCentre(xyz) || xyz[2] || std::abs(view.x - .12f / .597f) > .001f) return 12;
    signal("STOP");
    view = poll(1100);
    if (head::status() != head::Status::held || std::abs(view.x - .12f / .597f) > .001f) return 13;
    signal("HELD");
    view = poll(2600);
    if (head::status() != head::Status::missing || view.x != 0 || view.scale != 1) return 14;
    signal("RESTART");
    view = poll(2100);
    if (head::status() != head::Status::tracked || !(view.x < -.10f)) return 15;
    settings::enabled = false;
    view = poll(40);
    if (head::status() != head::Status::off || view.x != 0 || view.scale != 1) return 16;
    signal("PASS");
}
