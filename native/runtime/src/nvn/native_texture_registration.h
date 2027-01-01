// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn.h"
namespace nx::nvn {
// Pins the descriptor while SDK view getters run outside the registry lock.
class NativeTextureRegistration {
    uint64_t source_, snapshot_;
    bool pending_ = true;
    NativeTextureRegistration(uint64_t source, uint64_t snapshot) : source_(source), snapshot_(snapshot) {}
public:
    static NativeTextureRegistration capture(uint64_t descriptor);
    NativeTextureRegistration(const NativeTextureRegistration&) = delete;
    NativeTextureRegistration& operator=(const NativeTextureRegistration&) = delete;
    ~NativeTextureRegistration();
    uint64_t source_key() const { return source_; }
    uint64_t snapshot_key() const { return snapshot_; }
    void register_slot(uint64_t pool, uint32_t id, const ViewInfo& view);
};
}
