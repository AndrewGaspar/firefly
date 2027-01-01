#pragma once

namespace settings {
struct Settings {
    bool enabled = false;
    float separation = 0.02f;
    float convergence = 3.0f;
    bool swapEyes = false;
    bool dlaa = false;
    int model = 0;
    int mfg = 0;
};

// init once at mod startup. poll before rendering, report the submitted
// packing afterward. get returns a consistent snapshot on any thread.
void init();
void poll();
Settings get();
void report(bool stereoActive);
}
