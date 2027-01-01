// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <vector>
namespace nx::nvn {
struct ShaderInfo;
// Publish validated, already-translated native stages. Their owner keeps the
// ShaderInfo objects alive for the program's lifetime (offline cache or producer).
void set_program_stages(uint64_t,std::vector<const ShaderInfo*>);
}
