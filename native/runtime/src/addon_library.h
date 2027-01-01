// SPDX-License-Identifier: GPL-3.0-or-later
// Add-on content the user really has: a private manifest (NX_ADDON_MANIFEST, written by tools/extract_addon.py) names
// RomFS images beside it. A title counts only while its image opens and matches the recorded size and SHA-256;
// anything else is left out, so aoc:u and nn::fs can never report content that is not there.
#pragma once
#include "native_readonly_storage.h"
#include "verified_services/services/addon_content.h"
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
namespace nx {
class AddOnLibrary {
public:
    struct Entry { uint64_t title{}; uint32_t version{}; std::shared_ptr<NativeReadonlyStorage> data; };
    AddOnLibrary() = default;
    AddOnLibrary(uint64_t program, const std::filesystem::path& manifest) : program_(program) {
        std::ifstream f(manifest);
        std::string line;
        if (!f || !std::getline(f, line) || line != "mk8-addons 1") {
            problems_.push_back("manifest missing or not version 1");
            return;
        }
        std::vector<native_services::MountedAddOnEntry> mounted;
        while (std::getline(f, line)) {
            if (line.empty()) continue;
            try {
                if (entries_.size() >= 256) throw std::invalid_argument("too many titles");
                std::istringstream in(line);
                std::string title, digest, name, extra;
                uint64_t bytes = 0;
                Entry e;
                if (!(in >> title >> e.version >> bytes >> digest >> name) || in >> extra || title.size() != 16 ||
                    title.find_first_not_of("0123456789abcdef") != std::string::npos)
                    throw std::invalid_argument("malformed line");
                e.title = std::stoull(title, nullptr, 16);
                if (!index_of(e.title)) throw std::invalid_argument("title does not belong to this program");
                if (name.find_first_of("/\\:") != std::string::npos || name == "..")
                    throw std::invalid_argument("image must be beside the manifest");
                e.data = std::make_shared<NativeReadonlyStorage>(manifest.parent_path() / std::filesystem::u8path(name), digest);
                if (e.data->size() != bytes) throw std::invalid_argument("image size mismatch");
                if (!entries_.emplace(index_of(e.title), e).second) throw std::invalid_argument("duplicate title");
                mounted.push_back({e.title, native_services::MountedContentKind::AddOnData, true});
            } catch (const std::exception& error) {
                problems_.push_back(line.substr(0, 16) + ": " + error.what());
            }
        }
        catalog_ = native_services::MountedAddOnCatalog(std::move(mounted));
    }
    // The base id is the usual program + 0x1000; an index is the title's distance from it.
    uint64_t base_id() const {
        return native_services::AddOnBaseFallback(program_, native_services::AddOnControlState::NotMounted).value_or(0);
    }
    uint32_t count() const { return program_ ? native_services::CountMountedAddOns(program_, catalog_, {}) : 0; }
    // Up to `max` indices from `offset`, ascending; empty past the end.
    std::vector<uint32_t> list(int32_t offset, int32_t max) const {
        std::vector<uint32_t> out;
        if (offset < 0 || max <= 0) return out;
        for (const auto& [index, e] : entries_) {
            if (offset > 0) { --offset; continue; }
            if (out.size() == size_t(max)) break;
            out.push_back(index);
        }
        return out;
    }
    const Entry* find(int32_t index) const {
        auto it = index > 0 ? entries_.find(uint32_t(index)) : entries_.end();
        return it == entries_.end() ? nullptr : &it->second;
    }
    const std::map<uint32_t, Entry>& entries() const { return entries_; }
    const std::vector<std::string>& problems() const { return problems_; }

private:
    uint32_t index_of(uint64_t title) const {  // 0: not an add-on of this program
        const uint64_t base = base_id();
        return base && title > base && title - base < 0x1000 ? uint32_t(title - base) : 0;
    }
    uint64_t program_ = 0;
    native_services::MountedAddOnCatalog catalog_{std::vector<native_services::MountedAddOnEntry>{}};
    std::map<uint32_t, Entry> entries_;
    std::vector<std::string> problems_;
};
// The process-wide library; empty without NX_ADDON_MANIFEST (hle_fs.cpp).
const AddOnLibrary& addon_library();
}  // namespace nx