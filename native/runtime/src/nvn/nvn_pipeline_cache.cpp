#include "native_measurement.h"
// A VkPipelineCache kept on disk (<data root>/pipelines_<vendor>_<device>.bin), and the cost of what the replay
// creates on the fly. Pipelines are compiled the first time a draw needs them, inside the replay: the course's
// stutters when new objects come in (16-42 ms replays on the RTX 3050). The driver checks the cache header itself
// (vendor, device, driver build): a stale file is ignored. Saved every 600 presents when it grew.
// NX_PIPELINE_CACHE_DIR=<existing directory>: retain the locally generated driver
// cache across build/test data roots. No game assets or pipeline code are bundled.
// The default remains the current data root; the driver checks compatibility.
// NX_PIPELINE_CACHE=0: no cache (bisecting, or to measure first-run stutter).
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

#include "nvn_pipeline_recipes.h"
#include "nvn_vk.h"
#include "platform.h"
#include "native_exit_hooks.h"
#include "native_frame_attribution.h"

namespace nx::nvn {

using namespace nx::vk;

namespace {

VkPipelineCache g_cache = VK_NULL_HANDLE;
bool g_tried = false;
size_t g_saved_size = 0;
std::string g_path;
uint64_t g_pipelines = 0, g_pipeline_ns = 0, g_astc = 0, g_astc_ns = 0;

}  // namespace

static VkPipelineCache open_pipeline_cache();

// The driver cache, opened by the first pipeline made; then the recipes (nvn_pipeline_recipes.h) start, when on.
VkPipelineCache pipeline_cache() {
    if (g_tried) return g_cache;
    g_tried = true;
    g_cache = open_pipeline_cache();
    recipes::start();
    return g_cache;
}

static VkPipelineCache open_pipeline_cache() {
    if (const char* e = std::getenv("NX_PIPELINE_CACHE"); e && e[0] == '0') return VK_NULL_HANDLE;
    VkPhysicalDeviceProperties p{};
    p_vkGetPhysicalDeviceProperties(vk_physical(), &p);
    char name[64];
    std::snprintf(name, sizeof name, "/pipelines_%04x_%04x.bin", p.vendorID, p.deviceID);
    const char* directory = std::getenv("NX_PIPELINE_CACHE_DIR");
    g_path = (directory && *directory ? std::string(directory) : plat::data_root()) + name;
    std::vector<uint8_t> data;
    if (FILE* f = plat::fopen_utf8(g_path, "rb")) {
        plat::fseek64(f, 0, SEEK_END);
        int64_t n = plat::ftell64(f);
        plat::fseek64(f, 0, SEEK_SET);
        if (n > 0) data.resize(size_t(n)), data.resize(std::fread(data.data(), 1, data.size(), f));
        std::fclose(f);
    }
    VkPipelineCache cache = VK_NULL_HANDLE;
    VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    ci.initialDataSize = data.size();
    ci.pInitialData = data.empty() ? nullptr : data.data();
    if (p_vkCreatePipelineCache(vk_device(), &ci, nullptr, &cache) != VK_SUCCESS) {
        ci.initialDataSize = 0, ci.pInitialData = nullptr;  // a cache the driver refuses: start empty
        p_vkCreatePipelineCache(vk_device(), &ci, nullptr, &cache);
    }
    g_saved_size = data.size();
    log("nvn/vk: pipeline cache %s (%zu bytes loaded)", g_path.c_str(), data.size());
    return cache;
}

static void write_pipeline_cache() {
    measurement::Scope measured_save("pipeline-cache-save");
    size_t n = 0;
    std::string data;
    VkResult status = VK_INCOMPLETE;
    // The replay thread may add pipelines between the two calls: ask again when the data no longer fits.
    for (int attempt = 0; attempt < 4 && status == VK_INCOMPLETE; attempt++) {
        if (p_vkGetPipelineCacheData(vk_device(), g_cache, &n, nullptr) != VK_SUCCESS || n <= g_saved_size) return;
        data.resize(n);
        measurement::Scope measured("pipeline-cache-copy",0,n);
        status = p_vkGetPipelineCacheData(vk_device(), g_cache, &n, data.data());
    }
    if (status != VK_SUCCESS) return;
    data.resize(n);
    measurement::Scope measured_write("pipeline-cache-write",0,n);
    std::string why;
    if (recipes::write_atomic(g_path, data, &why)) g_saved_size = n;
    else log("nvn/vk: pipeline cache not saved: %s", why.c_str());
}

// Off the replay thread: copying and writing ~25 MB there held up one frame in 600 by ~50 ms. Vulkan lets the cache be
// read while pipelines are made with it. One write at a time; g_saved_size belongs to the writer.
static std::atomic<bool> g_saving{false};

// The process must not end while the writer is inside the driver: no new save, and up to 2 s for the one under way.
static void finish_cache_save() {
    for (int n = 0; n < 200 && g_saving.exchange(true); n++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

void pipeline_cache_save() {
    if (!g_cache || g_saving.exchange(true)) return;
    static const bool hooked = [] { add_exit_hook(finish_cache_save); return true; }();
    (void)hooked;
    std::thread([] {
        write_pipeline_cache();
        g_saving.store(false);
    }).detach();
}

void note_pipeline_created(uint64_t ns) {
    if(measurement::events_on()){const auto now=plat::monotonic_ns();measurement::event("pipeline-create",0,now>=ns?now-ns:0,now);}
    g_pipelines++, g_pipeline_ns += ns;
    if (frame_attribution_on()) attribution_add(worker_totals().pipelines, 1), attribution_add(worker_totals().pipeline_ns, ns);
}
void note_astc_decoded(uint64_t ns) {
    if(measurement::events_on()){const auto now=plat::monotonic_ns();measurement::event("astc-convert",0,now>=ns?now-ns:0,now);}
    g_astc++, g_astc_ns += ns;
    if (frame_attribution_on()) attribution_add(worker_totals().astc, 1), attribution_add(worker_totals().astc_ns, ns);
}

// One line per timing window (nvn_vk.cpp log_timing): what the replay created, and the time it took.
void creation_log(uint64_t frames) {
    if (g_pipelines || g_astc)
        log("nvn/vk: created over %llu frames: %llu pipelines (%.1f ms), %llu ASTC textures decoded (%.1f ms)",
            (unsigned long long)frames, (unsigned long long)g_pipelines, double(g_pipeline_ns) / 1e6,
            (unsigned long long)g_astc, double(g_astc_ns) / 1e6);
    g_pipelines = g_pipeline_ns = g_astc = g_astc_ns = 0;
    recipes::window_log(frames);
    static uint64_t windows = 0;
    if (++windows % 10 == 0) pipeline_cache_save(), recipes::save_async();
}

}  // namespace nx::nvn
