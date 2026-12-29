#pragma once
#include "stretch.hpp"

namespace whr {
// WHR-Native 0.4.0 audio pipeline profile:
// - Balanced latency and underrun protection across 15-60 fps.
// - Caps stretching at 4x instead of 14x so brief loading hitches are masked
//   without turning slow moments into extreme slow-motion audio.
inline ps2sound::PipeConfig audio_config() {
    ps2sound::PipeConfig c;
    c.max_ratio = 4.0;
    c.target_ms = 64.0;
    c.restart_ms = 56.0;
    c.pace_ms = 90.0;
    c.pace_stretch_ms = 125.0;
    return c;
}
}  // namespace whr
