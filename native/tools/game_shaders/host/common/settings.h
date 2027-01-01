// SPDX-License-Identifier: GPL-3.0-or-later
// The few emulator settings the shader recompiler reads, at their defaults: found before suyu's own header.
#pragma once
#include "common/common_types.h"
namespace Settings {
struct Fixed {
    bool value{};
    bool GetValue() const { return value; }
    operator bool() const { return value; }
};
struct ResolutionScalingInfo {
    u32 up_scale{1}, down_shift{0};
    f32 up_factor{1.0f}, down_factor{1.0f};
    bool active{};
};
struct Values {
    ResolutionScalingInfo resolution_info;
    Fixed fix_bloom_effects, rescale_hack, renderer_debug, disable_shader_loop_safety_checks;
};
inline const Values values{};
} // namespace Settings
