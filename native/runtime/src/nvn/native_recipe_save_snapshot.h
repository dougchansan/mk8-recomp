// SPDX-License-Identifier: GPL-3.0-or-later
// Owned save inputs: captured under the engine lock, processed by the saver.
#pragma once
#include <unordered_set>
#include "nvn_pipeline_recipes.h"

namespace nx::nvn::recipes {
struct SaveSnapshot {
    std::vector<Recipe> used, older;
    std::unordered_set<std::string> rejected;

    std::vector<Recipe> finish(size_t cap = kMaxRecipes) const {
        std::vector<Recipe> accepted;
        accepted.reserve(older.size());
        for (const Recipe& r : older)
            if (!rejected.count(value_key(r.vs.digest, r.fs.hash.empty() ? nullptr : &r.fs.digest, r.state)))
                accepted.push_back(r);
        return merge_for_save(used, accepted, cap);
    }
};
}  // namespace nx::nvn::recipes
