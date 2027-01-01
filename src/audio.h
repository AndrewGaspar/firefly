#pragma once

namespace audio {
void init();
bool available();
void setGains(float master, float sfx, float music, float dialog, float movie);
void report();
}
