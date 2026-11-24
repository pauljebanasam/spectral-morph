// The eight reference presets from the supervp.cross~ help patch (spec.md section 3.3). A preset sets the
// mixing coefficients and phasesync only; it leaves window size, FFT oversampling, overlap and transients at
// whatever the user currently has (DECISION, PROVENANCE.md) so recalling one never triggers an engine reinit.
#pragma once

#include <array>

namespace Presets {

struct Preset {
    const char* name;
    float X, Y, x, y, q, e, phaseSync;
};

inline constexpr std::array<Preset, 8> kPresets{{
    {"1: Left only (identity)", 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.5f, 0.5f},
    {"2: Right only", 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.5f, 0.5f},
    {"3: Left amp, right freq", 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.5f, 0.5f},
    {"4: Right amp, left freq", 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.5f, 0.5f},
    {"5: 1 + product", 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.75f, 0.75f},
    {"6: 2 + product", 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.75f, 0.75f},
    {"7: 3 + product", 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.75f, 0.75f},
    {"8: 4 + product", 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 0.75f, 0.75f},
}};

}  // namespace Presets
