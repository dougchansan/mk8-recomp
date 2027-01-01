#include "native_measurement.h"
#include "native_perf.h"
// NVN's GPU side on Vulkan (docs/NVN.md, N3): the host device, a VkImage per NVN texture the GPU touches, the
// replay of recorded command lists, and presenting a window texture on the host swapchain.
//
// First version: every submit is recorded into one Vulkan command buffer and waited for (NX_PIPELINED, NX_ASYNC_GPU:
// into a slot's, not waited for, nvn_frames.cpp); image layouts are tracked per image, in submission order. The image
// behind a texture is nvn_image.cpp. On macOS this is MoltenVK: the instance enumerates portability drivers and the
// device enables VK_KHR_portability_subset.
#if !defined(_WIN32)
#include <unistd.h>  // _exit (stdlib.h on Windows)
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "../mk8_wide.h"
#include "../mk8_views.h"
#include "nvn_fit.h"
#include "nvn_pacer.h"
#include "nvn_res_scale.h"
#include "nvn_tween.h"
#include "nvn_vk.h"
#include "native_counters.h"
#include "native_guest_span.h"
#include "native_buffer_texture_copy.h"
#include "nvn_parallel.h"
#include "nvn_pipeline.h"
#include <stdexcept>
#include "platform.h"
#include "native_frame_attribution.h"
#include "native_overlay.h"
#include "vi_state.h"

#include <nx/game.h>

namespace nx::nvn {
void texture_identity_log(uint64_t frames);  // NX_NATIVE_PERF: descriptor lookups that walked (nvn_objects.cpp)

using namespace nx::vk;


namespace {

std::recursive_mutex g_gpu;  // the whole GPU side: one submitting thread at a time
bool g_ready = false, g_failed = false;
VkInstance g_instance = VK_NULL_HANDLE;
VkPhysicalDevice g_physical = VK_NULL_HANDLE;
VkDevice g_device = VK_NULL_HANDLE;
VkQueue g_queue = VK_NULL_HANDLE;
uint32_t g_family = 0;
VkPhysicalDeviceMemoryProperties g_memory{};
VkCommandPool g_pool = VK_NULL_HANDLE;
VkCommandBuffer g_cb = VK_NULL_HANDLE;
VkFence g_fence = VK_NULL_HANDLE;

VkSurfaceKHR g_surface = VK_NULL_HANDLE;
VkSwapchainKHR g_swapchain = VK_NULL_HANDLE;
std::vector<VkImage> g_sc_images;
VkExtent2D g_sc_extent{};
VkExtent2D g_sc_current{};  // the surface's currentExtent when the swapchain was made (SUBOPTIMAL: did it change?)
VkSurfaceTransformFlagBitsKHR g_sc_transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
VkFormat g_sc_format = VK_FORMAT_B8G8R8A8_UNORM;
VkSemaphore g_acquired = VK_NULL_HANDLE, g_rendered = VK_NULL_HANDLE;
VkBool32 g_depth_clip_control = VK_FALSE;
VkBool32 g_conditional_rendering = VK_FALSE;
VkBool32 g_null_descriptors = VK_FALSE;
int g_calibrated_clock = 0; // 1 KHR, 2 EXT; device-domain ticks, never a CPU-clock estimate.
bool g_integrated = false;
bool g_require_sg32 = false;  // compute pipelines are made with a required subgroup size of 32 (Maxwell's warp)  // the chosen GPU is an integrated one (unified memory, the GPU is the long side)
VkPhysicalDeviceFeatures g_features{};  // the core features enabled (vk_features())
VkDescriptorPool g_descriptors = VK_NULL_HANDLE;

// The per-submit upload buffer (nvn_vk.h): one host-visible buffer, bump-allocated, reset at every submit.
VkBuffer g_upload = VK_NULL_HANDLE;
VkDeviceMemory g_upload_memory = VK_NULL_HANDLE;
uint8_t* g_upload_ptr = nullptr;
uint64_t g_upload_size = 0, g_upload_used = 0;
void make_upload_buffer(uint64_t size);

// Commands the Hades bridge intercepts are not in the generated table: ours are loaded here.
PFN_vkEnumerateInstanceExtensionProperties p_enum_instance_ext = nullptr;
PFN_vkCreateInstance p_create_instance = nullptr;
PFN_vkEnumeratePhysicalDevices p_enum_physical = nullptr;
PFN_vkCreateDevice p_create_device = nullptr;

}  // namespace

// A lost device means the GPU hung (a shader looping for ever): the process ends at once. Submitting more work, or
// waiting, keeps the GPU stuck, and on macOS that froze WindowServer and restarted the machine.
bool g_device_fault = false;
struct AddressBinding { uint64_t base, size, object; int type; bool bound; uint64_t serial; };
std::mutex g_binding_lock;
std::vector<AddressBinding> g_bindings;
uint64_t g_binding_serial = 0;

VKAPI_ATTR VkBool32 VKAPI_CALL binding_report(VkDebugUtilsMessageSeverityFlagBitsEXT,
    VkDebugUtilsMessageTypeFlagsEXT type, const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    if (!(type & VK_DEBUG_UTILS_MESSAGE_TYPE_DEVICE_ADDRESS_BINDING_BIT_EXT)) return VK_FALSE;
    for (auto* n = static_cast<const VkBaseInStructure*>(data->pNext); n; n = n->pNext) {
        if (n->sType != VK_STRUCTURE_TYPE_DEVICE_ADDRESS_BINDING_CALLBACK_DATA_EXT) continue;
        auto* b = reinterpret_cast<const VkDeviceAddressBindingCallbackDataEXT*>(n);
        AddressBinding r{b->baseAddress, b->size, data->objectCount ? data->pObjects[0].objectHandle : 0,
                         data->objectCount ? int(data->pObjects[0].objectType) : 0,
                         b->bindingType == VK_DEVICE_ADDRESS_BINDING_TYPE_BIND_EXT, 0};
        std::lock_guard lock(g_binding_lock);
        r.serial = ++g_binding_serial;
        g_bindings.push_back(r);
    }
    return VK_FALSE;
}

void log_fault_bindings(uint64_t address) {
    std::lock_guard lock(g_binding_lock);
    log("nvn/vk: %zu address binding events recorded", g_bindings.size());
    const AddressBinding* below = nullptr; const AddressBinding* above = nullptr;
    for (auto& b : g_bindings) {
        if (b.base <= address && (!below || b.base + b.size > below->base + below->size)) below = &b;
        if (b.base > address && (!above || b.base < above->base)) above = &b;
    }
    for (auto* b : {below, above})
        if (b) log("nvn/vk: nearest binding #%llu %s base %llx end %llx type %d handle %llx",
            (unsigned long long)b->serial, b->bound ? "bind" : "unbind", (unsigned long long)b->base,
            (unsigned long long)(b->base + b->size), b->type, (unsigned long long)b->object);
    unsigned shown = 0;
    for (auto it = g_bindings.rbegin(); it != g_bindings.rend() && shown < 24; ++it) {
        if (address + 0x10000 < it->base || address >= it->base + it->size + 0x10000) continue;
        ++shown;
        log("nvn/vk: binding #%llu %s base %llx size %llx end %llx object type %d handle %llx%s",
            (unsigned long long)it->serial, it->bound ? "bind" : "unbind", (unsigned long long)it->base,
            (unsigned long long)it->size, (unsigned long long)(it->base + it->size), it->type,
            (unsigned long long)it->object,
            address >= it->base && address < it->base + it->size ? " CONTAINS" : " near");
    }
}

void log_device_fault() {
    if (!g_device_fault || !p_vkGetDeviceFaultInfoEXT) return;
    VkDeviceFaultCountsEXT counts{VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT};
    if (p_vkGetDeviceFaultInfoEXT(g_device, &counts, nullptr) < 0) { log("nvn/vk: device fault: no counts"); return; }
    std::vector<VkDeviceFaultAddressInfoEXT> addresses(counts.addressInfoCount);
    std::vector<VkDeviceFaultVendorInfoEXT> vendor(counts.vendorInfoCount);
    VkDeviceFaultInfoEXT info{VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT};
    info.pAddressInfos = addresses.data();
    info.pVendorInfos = vendor.data();
    counts.vendorBinarySize = 0;
    const VkResult r = p_vkGetDeviceFaultInfoEXT(g_device, &counts, &info);
    log("nvn/vk: device fault (%d): %s; %u addresses, %u vendor records", int(r), info.description,
        counts.addressInfoCount, counts.vendorInfoCount);
    for (const auto& a : addresses) {
        log("nvn/vk: fault address type %d address %llx precision %llx", int(a.addressType),
            (unsigned long long)a.reportedAddress, (unsigned long long)a.addressPrecision);
        log_fault_bindings(a.reportedAddress);
    }
    for (const auto& v : vendor)
        log("nvn/vk: fault vendor %s code %llx data %llx", v.description, (unsigned long long)v.vendorFaultCode,
            (unsigned long long)v.vendorFaultData);
}

[[noreturn]] void gpu_hung(const char* why) {
    log("nvn/vk: GPU hang (%s): stopping", why);
    log_device_fault();
    std::fprintf(stderr, "nvn/vk: GPU hang (%s): stopping\n", why);
    _exit(4);
}

namespace {

bool check(VkResult r, const char* what) {
    if (r >= 0) return true;
    log("nvn/vk: %s failed (%d)", what, int(r));
    if (r == VK_ERROR_DEVICE_LOST) gpu_hung(what);
    return false;
}

bool has_extension(const std::vector<VkExtensionProperties>& list, const char* name) {
    for (auto& e : list)
        if (std::strcmp(e.extensionName, name) == 0) return true;
    return false;
}

void* g_gipa = nullptr;  // vkGetInstanceProcAddr, for surfaces made later (make_surface)
bool make_surface();

bool init() {
    if (g_ready || g_failed) return g_ready;
    g_failed = true;  // until everything below succeeds
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(plat::vulkan_get_instance_proc_addr());
    if (!gipa) {
        log("nvn/vk: no Vulkan loader");
        return false;
    }
    for (size_t k = 0; k < g_entry_count; k++) *g_entries[k].pfn = gipa(nullptr, g_entries[k].name);
    p_enum_instance_ext = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
        gipa(nullptr, "vkEnumerateInstanceExtensionProperties"));
    p_create_instance = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));

    uint32_t n = 0;
    p_enum_instance_ext(nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> iext(n);
    p_enum_instance_ext(nullptr, &n, iext.data());
    std::vector<const char*> exts = {VK_KHR_SURFACE_EXTENSION_NAME, plat::vulkan_surface_extension()};
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    if (has_extension(iext, "VK_KHR_portability_enumeration")) {
        exts.push_back("VK_KHR_portability_enumeration");
        ici.flags |= 0x00000001;  // VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR
    }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = nx::game::kInfo.title;
    app.apiVersion = VK_API_VERSION_1_3;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = uint32_t(exts.size());
    ici.ppEnabledExtensionNames = exts.data();
    const char* fault_env = std::getenv("NX_DEVICE_FAULT");
    const bool fault_diag = fault_env && fault_env[0] == '1' && has_extension(iext, "VK_EXT_debug_utils");
    if (fault_diag) {
        exts.push_back("VK_EXT_debug_utils");
        ici.enabledExtensionCount = uint32_t(exts.size());
        ici.ppEnabledExtensionNames = exts.data();
    }
    if (!check(p_create_instance(&ici, nullptr, &g_instance), "vkCreateInstance")) return false;
    if (fault_diag) {
        auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(gipa(g_instance, "vkCreateDebugUtilsMessengerEXT"));
        VkDebugUtilsMessengerCreateInfoEXT mci{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        mci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT |
                              VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        mci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_DEVICE_ADDRESS_BINDING_BIT_EXT;
        mci.pfnUserCallback = binding_report;
        VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
        log("nvn/vk: address binding messenger %d", create ? int(create(g_instance, &mci, nullptr, &messenger)) : -999);
    }
    for (size_t k = 0; k < g_entry_count; k++)
        if (auto p = gipa(g_instance, g_entries[k].name)) *g_entries[k].pfn = p;
    p_enum_physical = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(g_instance, "vkEnumeratePhysicalDevices"));
    p_create_device = reinterpret_cast<PFN_vkCreateDevice>(gipa(g_instance, "vkCreateDevice"));

    n = 0;
    p_enum_physical(g_instance, &n, nullptr);
    std::vector<VkPhysicalDevice> gpus(n);
    p_enum_physical(g_instance, &n, gpus.data());
    gpus.resize(n);
    g_physical = pick_physical_device(gpus);  // NX_GPU, default: the first discrete GPU (nvn_gpu_pick.cpp)
    if (!g_physical) {
        log("nvn/vk: no GPU");
        return false;
    }
    VkPhysicalDeviceProperties props{};
    p_vkGetPhysicalDeviceProperties(g_physical, &props);
    p_vkGetPhysicalDeviceMemoryProperties(g_physical, &g_memory);
    g_integrated = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
    if (g_integrated) plat::memory_guard_shared_gpu_memory();
    // An integrated GPU shares the package's power budget with the CPU: ask the desktop for its performance profile
    // (NX_POWER_PROFILE=1: also with a discrete GPU; 0: never). frame_stats.cpp.
    if (g_integrated || (std::getenv("NX_POWER_PROFILE") && std::getenv("NX_POWER_PROFILE")[0] == '1'))
        plat::request_performance_profile();

    g_gipa = reinterpret_cast<void*>(gipa);
    if (!make_surface()) return false;

    p_vkGetPhysicalDeviceQueueFamilyProperties(g_physical, &n, nullptr);
    std::vector<VkQueueFamilyProperties> families(n);
    p_vkGetPhysicalDeviceQueueFamilyProperties(g_physical, &n, families.data());
    g_family = UINT32_MAX;
    for (uint32_t k = 0; k < n; k++) {
        VkBool32 present = VK_FALSE;
        p_vkGetPhysicalDeviceSurfaceSupportKHR(g_physical, k, g_surface, &present);
        if ((families[k].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
            g_family = k;
            break;
        }
    }
    if (g_family == UINT32_MAX) {
        log("nvn/vk: no graphics + present queue");
        return false;
    }

    p_vkEnumerateDeviceExtensionProperties(g_physical, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> dext(n);
    p_vkEnumerateDeviceExtensionProperties(g_physical, nullptr, &n, dext.data());
    std::vector<const char*> dexts = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    const auto* clock_mode = std::getenv("NX_GPU_CLOCK");
    if (!clock_mode || std::strcmp(clock_mode, "submitted") != 0) {
        const bool khr = has_extension(dext, "VK_KHR_calibrated_timestamps");
        const bool ext = has_extension(dext, "VK_EXT_calibrated_timestamps");
        auto domains = khr ? p_vkGetPhysicalDeviceCalibrateableTimeDomainsKHR
                           : p_vkGetPhysicalDeviceCalibrateableTimeDomainsEXT;
        if ((khr || ext) && domains) {
            uint32_t count = 0;
            if (domains(g_physical, &count, nullptr) == VK_SUCCESS && count) {
                std::vector<VkTimeDomainKHR> available(count);
                if (domains(g_physical, &count, available.data()) == VK_SUCCESS &&
                    std::find(available.begin(), available.end(), VK_TIME_DOMAIN_DEVICE_KHR) != available.end()) {
                    dexts.push_back(khr ? "VK_KHR_calibrated_timestamps" : "VK_EXT_calibrated_timestamps");
                    g_calibrated_clock = khr ? 1 : 2;
                }
            }
        }
    }
    // Features: everything core the GPU has, dynamic rendering (1.3), 8-bit indices (NVN has them), clip-space
    // depth -1..1 (NVN's default depth mode, what Wonder uses), and on MoltenVK the portability subset's own
    // features, which must be enabled to be used.
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceIndexTypeUint8FeaturesEXT fu8{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INDEX_TYPE_UINT8_FEATURES_EXT};
    VkPhysicalDeviceDepthClipControlFeaturesEXT fclip{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_CONTROL_FEATURES_EXT};
    VkPhysicalDeviceConditionalRenderingFeaturesEXT fconditional{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CONDITIONAL_RENDERING_FEATURES_EXT};
    VkPhysicalDeviceRobustness2FeaturesEXT fnull{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT};
    struct {  // VkPhysicalDevicePortabilitySubsetFeaturesKHR, without its header (beta extensions)
        VkStructureType sType = VkStructureType(1000163000);
        void* pNext = nullptr;
        VkBool32 fields[15] = {};
    } fport;
    features.pNext = &f13;
    void** tail = &f13.pNext;
    if (has_extension(dext, "VK_EXT_index_type_uint8")) {
        dexts.push_back("VK_EXT_index_type_uint8");
        *tail = &fu8, tail = &fu8.pNext;
    }
    if (has_extension(dext, "VK_EXT_depth_clip_control")) {
        dexts.push_back("VK_EXT_depth_clip_control");
        *tail = &fclip, tail = &fclip.pNext;
    }
    if (has_extension(dext, "VK_EXT_conditional_rendering")) {
        dexts.push_back("VK_EXT_conditional_rendering");
        *tail = &fconditional, tail = &fconditional.pNext;
    }
    if(has_extension(dext,"VK_EXT_robustness2")){
        dexts.push_back("VK_EXT_robustness2");*tail=&fnull;tail=&fnull.pNext;
    }
    VkPhysicalDeviceFaultFeaturesEXT ffault{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT};
    VkPhysicalDeviceAddressBindingReportFeaturesEXT fbinding{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ADDRESS_BINDING_REPORT_FEATURES_EXT};
    if (const char* e = std::getenv("NX_DEVICE_FAULT"); e && e[0] == '1' && has_extension(dext, "VK_EXT_device_fault")) {
        dexts.push_back("VK_EXT_device_fault");
        *tail = &ffault, tail = &ffault.pNext;
        g_device_fault = true;
        if (has_extension(dext, "VK_EXT_device_address_binding_report")) {
            dexts.push_back("VK_EXT_device_address_binding_report");
            *tail = &fbinding, tail = &fbinding.pNext;
        }
    }
    if (has_extension(dext, "VK_KHR_portability_subset")) {
        dexts.push_back("VK_KHR_portability_subset");
        *tail = &fport;
    }
    p_vkGetPhysicalDeviceFeatures2(g_physical, &features);
    const auto* null_policy=std::getenv("NX_NATIVE_NULL_DESCRIPTORS");
    g_null_descriptors=fnull.nullDescriptor&&(!null_policy||null_policy[0]!='0');
    // Enable only native null descriptors, not unrelated robustness2 modes.
    fnull.robustBufferAccess2=VK_FALSE;fnull.robustImageAccess2=VK_FALSE;fnull.nullDescriptor=g_null_descriptors;
    log("nvn/vk: native null descriptors %u",g_null_descriptors);
    {   // The translated shaders assume Maxwell's warp of 32 (TRANSLATOR.md). Intel runs subgroups of 8, 16 or 32 as its
        // compiler chooses; where the size can be pinned (core 1.3 subgroup size control), compute pipelines pin 32.
        VkPhysicalDeviceSubgroupSizeControlProperties sgc{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES};
        VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        p2.pNext = &sgc;
        p_vkGetPhysicalDeviceProperties2(g_physical, &p2);
        const char* e = std::getenv("NX_SUBGROUP32");
        bool can = f13.subgroupSizeControl && sgc.minSubgroupSize <= 32 && sgc.maxSubgroupSize >= 32 &&
                   (sgc.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT);
        g_require_sg32 = can && e && e[0] == '1';  // experimental, off by default: no visible effect on the Intel silhouettes
        log("nvn/vk: subgroup sizes %u..%u, compute subgroup size %s", sgc.minSubgroupSize, sgc.maxSubgroupSize,
            g_require_sg32 ? "pinned to 32" : "left to the driver");
    }
    g_depth_clip_control = fclip.depthClipControl;
    g_conditional_rendering = fconditional.conditionalRendering;
    log("nvn/vk: conditional rendering feature %u", g_conditional_rendering);
    g_features = features.features;
    // NX_ASTC_DECODE=1|linear|srgb: the CPU decoder even where the GPU has ASTC (to compare the two on one GPU).
    set_astc_native(g_features.textureCompressionASTC_LDR);
    log("nvn/vk: ASTC %s", astc_native() ? "native" : "decoded to RGBA8 at upload (no textureCompressionASTC_LDR)");
    log("nvn/vk: depthClamp %u, depthBiasClamp %u, depthBounds %u, depth clip control %u (extension %u)",
        g_features.depthClamp, g_features.depthBiasClamp, g_features.depthBounds, g_depth_clip_control,
        has_extension(dext, "VK_EXT_depth_clip_control") ? 1u : 0u);
    log("nvn/vk: portability: format reinterpretation %u, format swizzle %u", fport.fields[2], fport.fields[3]);
    log_device_caps(g_physical, dext);  // nvn_caps.cpp
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = g_family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = uint32_t(dexts.size());
    dci.ppEnabledExtensionNames = dexts.data();
    dci.pNext = &features;
    if (!check(p_create_device(g_physical, &dci, nullptr, &g_device), "vkCreateDevice")) return false;
    p_vkGetDeviceQueue(g_device, g_family, 0, &g_queue);
    if (tween::enabled()) pacer::install();

    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = g_family;
    p_vkCreateCommandPool(g_device, &pci, nullptr, &g_pool);
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = g_pool;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    p_vkAllocateCommandBuffers(g_device, &cai, &g_cb);
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    p_vkCreateFence(g_device, &fci, nullptr, &g_fence);
    VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    p_vkCreateSemaphore(g_device, &sci, nullptr, &g_acquired);
    p_vkCreateSemaphore(g_device, &sci, nullptr, &g_rendered);

    // A busy submit reached 67 MB (uniforms padded to 4 KB, storage to 64 KB). Android: 128 MB, half, for an 8 GB
    // phone (docs/nvn/android-perf/MEMORY.md: the phone never filled it; big uploads have staging buffers, #72).
#if defined(__ANDROID__)
    make_upload_buffer(128ull << 20);
#else
    make_upload_buffer(256ull << 20);
#endif
    if (async_gpu())
        frame_init(g_pool, g_family, g_upload, g_upload_ptr, g_upload_size);  // the upload buffer: the slots' ring
    else
        g_descriptors = make_descriptor_pool();
    log("nvn/vk: %s, Vulkan %u.%u, queue family %u", props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion),
        VK_API_VERSION_MINOR(props.apiVersion), g_family);
    g_failed = false;
    g_ready = true;
    return true;
}

// The window's surface, and the swapchain format from what the surface offers: B8G8R8A8_UNORM (the Mac), else
// R8G8B8A8_UNORM (Android surfaces offer no BGRA: a swapchain made with it showed nothing on a Galaxy S23), else the
// first. A new Android window (the app back from home or the lock screen) needs a new surface (gpu_present).
void* g_window = nullptr;
uint64_t g_window_gen = 0;
bool make_surface() {
    if (g_surface) p_vkDestroySurfaceKHR(g_instance, g_surface, nullptr);
    if (g_window) plat::release_window(g_window);
    g_surface = VK_NULL_HANDLE;
    g_window = plat::create_window();  // waits for a window (Android); the generation is read once it is there
    g_window_gen = plat::window_generation();
    uint64_t surface = 0;
    if (!check(VkResult(plat::vulkan_create_surface(g_instance, g_window, &surface, g_gipa)), "surface")) return false;
    g_surface = reinterpret_cast<VkSurfaceKHR>(surface);
    uint32_t n = 0;
    p_vkGetPhysicalDeviceSurfaceFormatsKHR(g_physical, g_surface, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(n);
    p_vkGetPhysicalDeviceSurfaceFormatsKHR(g_physical, g_surface, &n, formats.data());
    auto offered = [&](VkFormat f) {
        for (const VkSurfaceFormatKHR& x : formats)
            if (x.format == f) return true;
        return false;
    };
    g_sc_format = offered(VK_FORMAT_B8G8R8A8_UNORM)   ? VK_FORMAT_B8G8R8A8_UNORM
                  : offered(VK_FORMAT_R8G8B8A8_UNORM) ? VK_FORMAT_R8G8B8A8_UNORM
                  : n                                  ? formats[0].format
                                                       : VK_FORMAT_B8G8R8A8_UNORM;
    log("nvn/vk: surface: %u formats offered, swapchain format %d", n, int(g_sc_format));
    return true;
}

bool make_swapchain() {
    if (tween::enabled()) pacer::drain();
    if (g_swapchain) {
        if (async_gpu()) frame_wait_all();
        p_vkDeviceWaitIdle(g_device);
        present_pass_release();
        p_vkDestroySwapchainKHR(g_device, g_swapchain, nullptr);
        g_swapchain = VK_NULL_HANDLE;
    }
    VkSurfaceCapabilitiesKHR caps{};
    p_vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_physical, g_surface, &caps);
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) {
        uint32_t w = 0, h = 0;
        plat::window_size(w, h);
        extent = {w ? w : 1280, h ? h : 720};
    }
    if (!extent.width || !extent.height) return false;  // minimized
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = g_surface;
    ci.minImageCount = std::max(caps.minImageCount, 3u);
    if (tween::enabled()) ci.minImageCount = std::max(caps.minImageCount + std::max(tween::most(), pacer::most_waiting()), 3u);  // a step's pictures wait for their time
    if (caps.maxImageCount) ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
    ci.imageFormat = g_sc_format;
    ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    ci.imageExtent = extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    // The present pass (nvn_present.cpp) draws the picture pre-rotated: the images are in the display's own
    // orientation (portrait on a phone held sideways). Without it the images stay upright (the Mac: identity).
    bool sideways = caps.currentTransform & (VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR | VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR);
    bool pass = present_pass_wanted() && !present_pass_failed();
    g_sc_current = caps.currentExtent;
    if (pass && sideways && extent.width > extent.height) std::swap(extent.width, extent.height);
    if (!pass && (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR))
        ci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    // Some drivers report maxImageExtent in the other orientation: the larger side bounds both.
    uint32_t most = std::max(caps.maxImageExtent.width, caps.maxImageExtent.height);
    if (most) extent.width = std::min(extent.width, most), extent.height = std::min(extent.height, most);
    ci.imageExtent = extent;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & ci.compositeAlpha))
        for (VkCompositeAlphaFlagBitsKHR a : {VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                                              VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR})
            if (caps.supportedCompositeAlpha & a) {
                ci.compositeAlpha = a;
                break;
            }
    log("nvn/vk: surface %ux%u (current %ux%u), transform %u of %#x, composite alpha %#x of %#x, usage %#x",
        extent.width, extent.height, caps.currentExtent.width, caps.currentExtent.height, unsigned(caps.currentTransform),
        caps.supportedTransforms, unsigned(ci.compositeAlpha), caps.supportedCompositeAlpha,
        caps.supportedUsageFlags);
    // The game paces itself on its vsync event (hle_vi.cpp, 60 Hz): a FIFO present also waited for the display's own
    // refresh, two clocks drifting against each other (stutter near 60 fps, docs/nvn/DEBUG.md #33). MAILBOX never
    // blocks and shows the newest frame at each refresh; else IMMEDIATE (MoltenVK: no display sync in the Metal
    // layer, the macOS compositor still shows whole frames at its refresh), FIFO last. NX_FIFO=1: FIFO (DEBUG.md #62).
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    uint32_t modes_n = 0;
    p_vkGetPhysicalDeviceSurfacePresentModesKHR(g_physical, g_surface, &modes_n, nullptr);
    std::vector<VkPresentModeKHR> modes(modes_n);
    p_vkGetPhysicalDeviceSurfacePresentModesKHR(g_physical, g_surface, &modes_n, modes.data());
    auto has = [&](VkPresentModeKHR m) { return std::find(modes.begin(), modes.end(), m) != modes.end(); };
    if (!std::getenv("NX_FIFO")) {
        if (has(VK_PRESENT_MODE_MAILBOX_KHR))
            ci.presentMode = VK_PRESENT_MODE_MAILBOX_KHR;
        else if (has(VK_PRESENT_MODE_IMMEDIATE_KHR))
            ci.presentMode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }
    static const char* const mode_names[] = {"IMMEDIATE", "MAILBOX", "FIFO", "FIFO_RELAXED"};
    log("nvn/vk: present mode %s (%u modes offered)", ci.presentMode <= 3 ? mode_names[ci.presentMode] : "?", modes_n);
    ci.clipped = VK_TRUE;
    if (!check(p_vkCreateSwapchainKHR(g_device, &ci, nullptr, &g_swapchain), "vkCreateSwapchainKHR")) return false;
    uint32_t n = 0;
    p_vkGetSwapchainImagesKHR(g_device, g_swapchain, &n, nullptr);
    g_sc_images.resize(n);
    p_vkGetSwapchainImagesKHR(g_device, g_swapchain, &n, g_sc_images.data());
    g_sc_extent = extent;
    g_sc_transform = ci.preTransform;
    if (n > kFrameSlots) log("nvn/vk: %u swapchain images: more than the present semaphores (nvn_frames.cpp)", n);
    bool drawn = pass && present_pass_targets(g_sc_format, g_sc_images, extent, ci.preTransform);
    if (pass && !drawn && present_pass_failed()) {  // the pass is out: an upright swapchain for the blit
        log("nvn/vk: present pass failed: swapchain made again for the blit");
        return make_swapchain();
    }
    log("nvn/vk: swapchain %ux%u, %u images, transform %u, %s", extent.width, extent.height, n,
        unsigned(ci.preTransform), drawn ? "drawn by the present pass" : "blitted");
    return true;
}

}  // namespace

std::recursive_mutex& gpu_lock() { return g_gpu; }
bool initialize_backend(){std::lock_guard guard(g_gpu);return init();}
VkDevice vk_device() { return g_device; }
VkPhysicalDevice vk_physical() { return g_physical; }
VkQueue vk_queue() { return g_queue; }
uint32_t vk_queue_family() { return g_family; }
bool vk_depth_clip_control() { return g_depth_clip_control; }
bool vk_conditional_rendering() { return g_conditional_rendering && vk::p_vkCmdBeginConditionalRenderingEXT && vk::p_vkCmdEndConditionalRenderingEXT; }
bool vk_null_descriptors(){return g_null_descriptors!=VK_FALSE;}
bool vk_calibrated_timestamp(uint64_t& ticks, uint64_t& deviation) {
    auto query = g_calibrated_clock == 1 ? p_vkGetCalibratedTimestampsKHR
               : g_calibrated_clock == 2 ? p_vkGetCalibratedTimestampsEXT : nullptr;
    if (!query) return false;
    VkCalibratedTimestampInfoKHR info{VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR};
    info.timeDomain = VK_TIME_DOMAIN_DEVICE_KHR;
    // A poor calibration retains the exact submitted-query implementation.
    return query(g_device, 1, &info, &ticks, &deviation) == VK_SUCCESS && deviation <= 1000000;
}
const VkPhysicalDeviceFeatures& vk_features() { return g_features; }
bool gpu_is_integrated() { return g_integrated; }
bool gpu_require_subgroup32() { return g_require_sg32; }

uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t k = 0; k < g_memory.memoryTypeCount; k++)
        if ((bits >> k) & 1 && (g_memory.memoryTypes[k].propertyFlags & want) == want) return k;
    return 0;
}

Upload upload_alloc(uint64_t size, uint64_t align) {
    if (async_gpu()) return frame_upload_alloc(size, align);
    uint64_t at = (g_upload_used + align - 1) & ~(align - 1);
    if (at + size > g_upload_size) {
        log("nvn/vk: upload buffer full (%llu + %llu bytes)", (unsigned long long)at, (unsigned long long)size);
        at = 0;  // wraps: this submit's earlier data may be overwritten (grow the buffer when this shows)
        replay::dedup_reset();  // shared copies may be among them
    }
    g_upload_used = at + size;
    return {g_upload, at, g_upload_ptr + at};
}

Upload upload(const void* data, uint64_t size, uint64_t align) {
    Upload u = upload_alloc(size, align);
    if (data && size) std::memcpy(u.ptr, data, size);
    return u;
}

VkDescriptorSet descriptor_set(VkDescriptorSetLayout layout) {
    if (async_gpu()) return frame_descriptor_set(layout);
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = g_descriptors;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (p_vkAllocateDescriptorSets(g_device, &ai, &set) != VK_SUCCESS) log("nvn/vk: descriptor pool exhausted");
    return set;
}

VkDescriptorPool make_descriptor_pool() {
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 65536}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16384},
                                    {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 65536}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 4096},
                                    {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1024}, {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1024},
                                    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 65536}};
    VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = 32768;
    dpi.poolSizeCount = uint32_t(sizeof sizes / sizeof sizes[0]);
    dpi.pPoolSizes = sizes;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    p_vkCreateDescriptorPool(g_device, &dpi, nullptr, &pool);
    return pool;
}

namespace {

void make_upload_buffer(uint64_t size) {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = kUploadUsage;
    p_vkCreateBuffer(g_device, &bi, nullptr, &g_upload);
    VkMemoryRequirements req{};
    p_vkGetBufferMemoryRequirements(g_device, g_upload, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = upload_memory_type(req.memoryTypeBits);  // nvn_caps.cpp (NX_RING_CACHED)
    if (p_vkAllocateMemory(g_device, &ai, nullptr, &g_upload_memory) != VK_SUCCESS) {  // the GPU's memory may be full
        ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(p_vkAllocateMemory(g_device, &ai, nullptr, &g_upload_memory), "vkAllocateMemory (upload ring)");
    }
    p_vkBindBufferMemory(g_device, g_upload, g_upload_memory, 0);
    void* p = nullptr;
    p_vkMapMemory(g_device, g_upload_memory, 0, VK_WHOLE_SIZE, 0, &p);
    g_upload_ptr = static_cast<uint8_t*>(p);
    g_upload_size = size;
}

bool begin(bool replay = false) {
    if (async_gpu()) return (g_cb = frame_begin(replay)) != VK_NULL_HANDLE;
    p_vkResetCommandBuffer(g_cb, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    const bool ready=check(p_vkBeginCommandBuffer(g_cb, &bi), "vkBeginCommandBuffer");
    if(ready)native_counter_frame_begin(0,g_cb);
    return ready;
}

// Where the submitting thread's time goes, logged with the draw stats, per presented frame: the replay (recording
// into Vulkan), vkQueueSubmit (Metal encoding happens inside it), fences waited for, the rest of gpu_submit (object
// drain, image frees, write-backs), and gpu_present as a whole; bytes through the upload buffer.
struct Timing {
    uint64_t submits = 0, replay_ns = 0, encode_ns = 0, fence_ns = 0, submit_ns = 0, present_ns = 0, upload_bytes = 0;
} g_timing;

void end_and_wait(VkSemaphore wait, VkSemaphore signal) {
    uint64_t t0 = plat::monotonic_ns();
    native_counter_part_end(g_cb);
    p_vkEndCommandBuffer(g_cb);
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &g_cb;
    if (wait) {
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &wait;
        si.pWaitDstStageMask = &stage;
    }
    if (signal) {
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &signal;
    }
    p_vkResetFences(g_device, 1, &g_fence);
    bool queued = check(p_vkQueueSubmit(g_queue, 1, &si, g_fence), "vkQueueSubmit");
    uint64_t t1 = plat::monotonic_ns();
    // 2 s at most: a frame's work takes milliseconds; longer is a shader that does not end.
    if (queued) {
        VkResult w = p_vkWaitForFences(g_device, 1, &g_fence, VK_TRUE, 2'000'000'000ull);
        if (w == VK_TIMEOUT) gpu_hung("a submit did not finish in 2 s");
        check(w, "vkWaitForFences");
    }
    frame_times().encode_ns += t1 - t0, frame_times().fence_ns += plat::monotonic_ns() - t1;
}

void log_timing(uint64_t frames) {
    auto ms = [&](uint64_t ns) { return double(ns) / 1e6 / double(frames); };
    static uint64_t last = 0;  // wall clock: the real frame rate
    uint64_t now = plat::monotonic_ns();
    double fps = last ? double(frames) * 1e9 / double(now - last) : 0.0;
    last = now;
    const Timing& t = g_timing;
    uint64_t known = t.replay_ns + t.encode_ns + t.fence_ns;
    log("nvn/vk: per frame over %llu: %.1f fps, %.1f submits, replay %.2f ms, submit (encode) %.2f ms, fence wait "
        "%.2f ms, other %.2f ms, present %.2f ms, upload %.2f MB",
        (unsigned long long)frames, fps, double(t.submits) / double(frames), ms(t.replay_ns), ms(t.encode_ns),
        ms(t.fence_ns), ms(t.submit_ns > known ? t.submit_ns - known : 0), ms(t.present_ns),
        double(t.upload_bytes) / 1e6 / double(frames));
    texture_identity_log(frames);
    frame_log(frames);
    creation_log(frames);  // pipelines and ASTC decodes of the window; saves the pipeline cache now and then
    g_timing = {};
    if (perf::enabled()) {
        for (size_t k = 0; k < perf::names.size(); ++k) {
            const auto sample = perf::take(perf::Region(k));
            if (sample.calls) log("native perf over %llu: %s calls=%llu inclusive=%.3f ms/frame exclusive=%.3f ms/frame",
                (unsigned long long)frames, perf::names[k], (unsigned long long)sample.calls,
                double(sample.inclusive_ns)/1e6/double(frames), double(sample.exclusive_ns)/1e6/double(frames));
        }
    }
}

// gpu_present's time, whatever way it returns.
struct PresentTimer {
    uint64_t t0 = plat::monotonic_ns();
    ~PresentTimer() {
        const uint64_t dt = plat::monotonic_ns() - t0;
        g_timing.present_ns += dt;
        if (frame_attribution_on()) attribution_add(worker_totals().present_ns, dt);
    }
};

}  // namespace

uint64_t draw_take_dump_request();          // nvn_draw.cpp

namespace {
std::shared_ptr<const DeferredValues> g_deferred;  // the submit being replayed (replay thread only)
}
const DeferredValues* current_deferred() { return g_deferred.get(); }

void gpu_submit(const std::vector<std::shared_ptr<CmdList>>& lists, std::shared_ptr<const DeferredValues> deferred) {
    g_deferred = std::move(deferred);
    const auto measured_lock_from=measurement::events_on()?plat::monotonic_ns():0;
    std::lock_guard lk(g_gpu);
    if(measured_lock_from)measurement::event("gpu-submit-lock",measurement::submit_id,measured_lock_from,plat::monotonic_ns());
    measurement::Scope measured_body("gpu-submit-body",measurement::submit_id);
    uint64_t t_in = plat::monotonic_ns();
    const FrameTimes f_in = frame_times();
    const Timing timing_in = g_timing;  // NX_SLOW_FRAME_LOG: this submit's share, below
    uint64_t lists_epoch = 0;
    for (auto& l : lists) lists_epoch = std::max(lists_epoch, l->epoch);
    ReplayScope replay(lists_epoch);  // the texture mark (#55, #57), then drain_objects (under the GPU lock, #50)
    if (!init()) return;
    bool async = async_gpu();
    if (!async) {  // the previous submit was waited for: all of it is free
        free_retired_images(UINT64_MAX);
        p_vkResetDescriptorPool(g_device, g_descriptors, 0);
        g_upload_used = 0;
    } else if (pipelined()) {  // what the retired submits were the last to use (they free nothing themselves)
        free_retired_images(frame_completed());
    }
    if (!begin(true)) return;
    draw_begin_submit();
    gpu_profile_begin(g_cb);
    zero_draws_begin_submit(g_cb);
    // Pipelined: the part up to the last dispatch is queued as soon as it is recorded (nvn_frames.cpp). Not with the
    // profile or the zero-draw queries: they span the submit, which is then waited for whole.
    size_t split_after = gpu_profile_on() || zero_draws_on() ? SIZE_MAX : frame_plan_split(lists);
    uint64_t t0 = plat::monotonic_ns();
    const FrameTimes f0 = frame_times();
    Targets st;
    ReplaySubmitLists ahead(lists);
    for (size_t k = 0; k < lists.size(); k++) {
        ahead.next(k + 1);
        replay_list(g_cb, st, *lists[k], 0);
        // After the last list with a dispatch, unless nothing follows it (replay_list may have split inside a list).
        g_cb = k == split_after && k + 1 < lists.size() ? frame_split(g_cb) : frame_cb(g_cb);
    }
    draw_end_rendering(g_cb);
    parallel::drain();  // NX_PARALLEL_REPLAY: what the workers still record is replay time
    const FrameTimes f1 = frame_times();  // the first part's submit and ring waits are not replay time
    g_timing.submits++;
    g_timing.replay_ns += plat::monotonic_ns() - t0 - (f1.encode_ns - f0.encode_ns) - (f1.fence_ns - f0.fence_ns);
    g_timing.upload_bytes += async ? frame_upload_used() : g_upload_used;
    gpu_profile_mark(g_cb, "end");
    if (async)  // the profile, zero-draw queries and snapshots read this submit's results right below: waited for
        frame_submit(VK_NULL_HANDLE, VK_NULL_HANDLE, draw_take_write_backs(),
                     gpu_profile_on() || zero_draws_on() || debug_snapshots_pending());
    else
        end_and_wait(VK_NULL_HANDLE, VK_NULL_HANDLE);
    draw_end_submit();  // not waited for: snapshots only (the write-backs went with the submit)
    gpu_profile_collect(), zero_draws_collect();
    debug_dump_requested(draw_take_dump_request());  // reads back in a submit of its own, which it waits for
    const FrameTimes f2 = frame_times();
    g_timing.encode_ns += f2.encode_ns - f_in.encode_ns, g_timing.fence_ns += f2.fence_ns - f_in.fence_ns;
    g_timing.submit_ns += plat::monotonic_ns() - t_in;
    if(measurement::events_on()&&measurement::admit())
        log("measure render: submit %llu replay %llu encode %llu fence %llu upload %llu",
            (unsigned long long)measurement::submit_id,
            (unsigned long long)(g_timing.replay_ns-timing_in.replay_ns),
            (unsigned long long)(g_timing.encode_ns-timing_in.encode_ns),
            (unsigned long long)(g_timing.fence_ns-timing_in.fence_ns),
            (unsigned long long)(g_timing.upload_bytes-timing_in.upload_bytes));
    if (frame_attribution_on()) {
        WorkerTotals& w = worker_totals();
        attribution_add(w.submits, g_timing.submits - timing_in.submits);
        attribution_add(w.replay_ns, g_timing.replay_ns - timing_in.replay_ns);
        attribution_add(w.encode_ns, g_timing.encode_ns - timing_in.encode_ns);
        attribution_add(w.fence_ns, g_timing.fence_ns - timing_in.fence_ns);
        attribution_add(w.submit_ns, g_timing.submit_ns - timing_in.submit_ns);
        attribution_add(w.upload_bytes, g_timing.upload_bytes - timing_in.upload_bytes);
    }
}

bool gpu_run_again(double back) {
    std::lock_guard lk(g_gpu);
    const uint64_t t0 = plat::monotonic_ns();
    const FrameTimes f0 = frame_times();
    const bool ran = frame_run_again(back);
    const FrameTimes f1 = frame_times();
    g_timing.encode_ns += f1.encode_ns - f0.encode_ns, g_timing.fence_ns += f1.fence_ns - f0.fence_ns;
    g_timing.submit_ns += plat::monotonic_ns() - t0;
    return ran;
}

// Headless: the presented texture is only counted, logged and dumped (no swapchain). Nothing is submitted unless a
// frame dump is due: the empty submit was a Metal command buffer and a fence wait per frame.
void present_headless(uint64_t texture) {
    GpuImage* src = image_of(texture);  // made here if new, as before (the targets rendered into it share it, #44)
    static uint64_t presents = 0;
    presents++;
    if (presents % (presents < 300 ? 60 : 300) == 0) draw_log_stats();
    if (presents % 60 == 0) log_timing(60), gpu_profile_log(60);
    if (presents % 300 == 0) zero_draws_log();
    // NX_PRESENT_TEST_ALL=1 (with NX_PRESENT_TEST): the present pass runs for every frame, and its submit is timed.
    static const bool every = std::getenv("NX_PRESENT_TEST_ALL") != nullptr;
    bool due = frame_dump_due(presents);
    if (!due && !every) return;
    static uint64_t timed_ns = 0, timed = 0;
    const uint64_t t0 = plat::monotonic_ns();
    if (src && src->layout != VK_IMAGE_LAYOUT_UNDEFINED && begin()) {
        GpuImage* shown = src;  // NX_PRESENT_TEST: what the present pass would put on a display (nvn_present.cpp)
        if (GpuImage* test = present_pass_test_target(); test && present_pass_record(g_cb, *src, nullptr, 0))
            test->layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, shown = test;
        transition(g_cb, *shown, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        bool dump = due && frame_dump_record(g_cb, *shown);
        if (async_gpu())
            frame_submit(VK_NULL_HANDLE, VK_NULL_HANDLE, {}, dump);  // a dumped frame is waited for
        else
            end_and_wait(VK_NULL_HANDLE, VK_NULL_HANDLE);
        if (dump) frame_dump_write(*shown, presents);
        if (every && !due && ++timed % 120 == 0) {
            log("nvn/vk: present test: pass + wait %.2f ms/frame over the last %llu", double(timed_ns) / 1e6 / 120, 120ull);
            timed_ns = 0;
        } else if (every && !due) {
            timed_ns += plat::monotonic_ns() - t0;
        }
    }
    debug_dump_textures(presents);
}

void gpu_present(uint64_t texture, const int32_t* crop) {
    perf::Scope perf_scope(perf::Region::Present);
    if(native_vi::scaling_mode()!=2)fatal("native presentation lacks the required VI scaling policy");
    plat::perf_hint_thread();  // the thread that presents takes part in the frame (perf_hint.cpp)
    std::lock_guard lk(g_gpu);
    PresentTimer timer;
    drain_objects();  // under the GPU lock, as in gpu_submit
    if (!tween::g_presenting) views::every_step();
    if (!init()) return;
    if (!async_gpu() || pipelined()) free_retired_images(async_gpu() ? frame_completed() : UINT64_MAX);
    if (plat::headless()) return present_headless(texture);
    if (plat::window_minimized()) return;
    if (plat::window_generation() != g_window_gen) {  // Android: a new window after home or the lock screen
        if (tween::enabled()) pacer::drain();
        if (async_gpu()) frame_wait_all();
        p_vkDeviceWaitIdle(g_device);
        present_pass_release();
        if (g_swapchain) p_vkDestroySwapchainKHR(g_device, g_swapchain, nullptr);
        g_swapchain = VK_NULL_HANDLE;
        log("nvn/vk: new window: surface and swapchain re-made");
        if (!make_surface()) return;
    }
    if (!g_swapchain && !make_swapchain()) return;
    uint32_t index = 0;
    VkSemaphore acquired = async_gpu() ? frame_acquire_semaphore() : g_acquired;
    VkResult r = tween::enabled() ? pacer::acquire(g_device, g_swapchain, acquired, &index)
                                  : p_vkAcquireNextImageKHR(g_device, g_swapchain, UINT64_MAX, acquired, VK_NULL_HANDLE, &index);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        make_swapchain();
        return;
    }
    if (r == VK_NOT_READY || r == VK_TIMEOUT) return;  // no image: this picture is not shown
    if (!check(r, "vkAcquireNextImageKHR") || !begin()) return;
    GpuImage* src = image_of(texture);
    GpuImage dst;
    dst.image = g_sc_images[index];
    dst.format = g_sc_format;
    if (src) {
        if (src->layout == VK_IMAGE_LAYOUT_UNDEFINED) {  // never rendered: dark grey, to tell it from a failure
            transition(g_cb, *src, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkClearColorValue v{{0.08f, 0.08f, 0.1f, 1.0f}};
            VkImageSubresourceRange rr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            p_vkCmdClearColorImage(g_cb, src->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &v, 1, &rr);
        }
    }
    int32_t shown[4];
    if (src && src->guest_w && crop) {  // NX_RES_SCALE: the crop is in the game's pixels
        std::copy_n(crop, 4, shown);
        res::span(shown[0], shown[2], src->guest_w, src->width), res::span(shown[1], shown[3], src->guest_h, src->height);
        crop = shown;
    }
    // NX_PRESENT_TEST: the pass draws at that size instead of the window's, which is shown a reduced copy; dumps take it.
    if (GpuImage* test = src ? present_pass_test_target() : nullptr; test && present_pass_record(g_cb, *src, crop, 0))
        test->layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, src = test, crop = nullptr;
    // nvn_present.cpp: leaves dst PRESENT_SRC
    bool drawn = src && !present_pass_test_target() && present_pass_record(g_cb, *src, crop, index);
    if (src && !drawn) transition(g_cb, *src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    if (!drawn) transition(g_cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (src && !drawn) {
        VkImageBlit blit{};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.srcOffsets[1] = {int32_t(src->width), int32_t(src->height), 1};
        if (crop && crop[2] > 0 && crop[3] > 0 && crop[0] + crop[2] <= int32_t(src->width) &&
            crop[1] + crop[3] <= int32_t(src->height))  // nvnWindowSetCrop
            blit.srcOffsets[0] = {crop[0], crop[1], 0}, blit.srcOffsets[1] = {crop[0] + crop[2], crop[1] + crop[3], 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        wide::shown_in(g_sc_extent.width, g_sc_extent.height, tween::g_presenting);
        const PictureRect fit = fit_picture(uint32_t(float(blit.srcOffsets[1].x - blit.srcOffsets[0].x) * wide::factor() + 0.5f),
                                            uint32_t(blit.srcOffsets[1].y - blit.srcOffsets[0].y), g_sc_extent.width, g_sc_extent.height);
        if (fit.w != int32_t(g_sc_extent.width) || fit.h != int32_t(g_sc_extent.height)) {  // black bars
            VkClearColorValue black{{0.0f, 0.0f, 0.0f, 1.0f}};
            VkImageSubresourceRange whole{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            p_vkCmdClearColorImage(g_cb, dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &whole);
            VkMemoryBarrier written{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
            p_vkCmdPipelineBarrier(g_cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &written, 0, nullptr, 0, nullptr);
        }
        blit.dstOffsets[0] = {fit.x, fit.y, 0};
        blit.dstOffsets[1] = {fit.x + fit.w, fit.y + fit.h, 1};
        p_vkCmdBlitImage(g_cb, src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst.image,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
    }
    if (src && overlay_on()) {  // NX_OVERLAY (native_overlay.h): the metrics panel over the top-left corner
        overlay_note_shown(plat::monotonic_ns(), src->width, src->height);
        const bool four_bytes = g_sc_format == VK_FORMAT_B8G8R8A8_UNORM || g_sc_format == VK_FORMAT_B8G8R8A8_SRGB ||
                                g_sc_format == VK_FORMAT_R8G8B8A8_UNORM || g_sc_format == VK_FORMAT_R8G8B8A8_SRGB;
        std::vector<uint32_t> pixels;  // grey and green: the same in RGBA and BGRA byte order
        uint32_t ow = 0, oh = 0;
        overlay_raster(overlay_lines(), g_sc_extent.height >= 1440 ? 3 : 2, pixels, ow, oh);
        const uint32_t margin = 16, cw = g_sc_extent.width > margin ? std::min(ow, g_sc_extent.width - margin) : 0,
                       ch = g_sc_extent.height > margin ? std::min(oh, g_sc_extent.height - margin) : 0;
        if (four_bytes && cw && ch) {
            if (drawn) dst.layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, transition(g_cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            Upload u = upload_alloc(pixels.size() * 4, 16);
            std::memcpy(u.ptr, pixels.data(), pixels.size() * 4);
            VkBufferImageCopy copy{};
            copy.bufferOffset = u.offset, copy.bufferRowLength = ow, copy.bufferImageHeight = oh;
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.imageOffset = {int32_t(margin), int32_t(margin), 0}, copy.imageExtent = {cw, ch, 1};
            p_vkCmdCopyBufferToImage(g_cb, u.buffer, dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
            if (drawn) transition(g_cb, dst, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        }
    }
    if (!drawn) transition(g_cb, dst, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    static uint64_t presents = 0;
    presents++;
    if (presents % (presents < 300 ? 60 : 300) == 0) draw_log_stats();
    if (presents % 60 == 0) log_timing(60), gpu_profile_log(60);
    if (presents % 300 == 0) zero_draws_log();
    frame_sig_flush(presents);
    const bool due = frame_dump_due(presents);
    if (due && std::getenv("NX_FLASH_DRAW_PROBE"))
        log("flash-present frame=%llu present=%llu texture=%llx",
            (unsigned long long)g_frame.load(), (unsigned long long)presents, (unsigned long long)texture);
    bool dump = src && due;
    if (dump) transition(g_cb, *src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);  // the present pass left it sampled
    dump = dump && frame_dump_record(g_cb, *src);
    VkSemaphore rendered = async_gpu() ? frame_rendered_semaphore(index) : g_rendered;
    if (async_gpu())  // the blit's fence is not waited for (vkQueuePresentKHR waits on `rendered`); a dumped frame is
        frame_submit(acquired, rendered, {}, dump);
    else
        end_and_wait(acquired, rendered);
    if (dump) frame_dump_write(*src, presents);
    if (due) debug_dump_textures(presents);
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &rendered;
    pi.swapchainCount = 1;
    pi.pSwapchains = &g_swapchain;
    pi.pImageIndices = &index;
    if (tween::enabled()) {
        pacer::present(g_queue, g_swapchain, index, rendered, tween::g_picture_step);
        r = pacer::take_result();  // of the pictures shown so far
    } else {
        r = p_vkQueuePresentKHR(g_queue, &pi);
        plat::frame_presented();  // cores, CPU time, present intervals (frame_stats.cpp)
    }
    // SUBOPTIMAL re-makes the swapchain only when the surface size changed: Android returns it for every present when
    // the swapchain's transform is not the display's (a Galaxy S23 did for Hades), a rebuild per frame.
    bool remake = r == VK_ERROR_OUT_OF_DATE_KHR;
    if (r == VK_SUBOPTIMAL_KHR) {  // compared with what the swapchain was made from (its extent may be turned)
        VkSurfaceCapabilitiesKHR caps{};
        p_vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_physical, g_surface, &caps);
        remake = caps.currentExtent.width != g_sc_current.width || caps.currentExtent.height != g_sc_current.height ||
                 (present_pass_wanted() && !present_pass_failed() && caps.currentTransform != g_sc_transform);
    }
    if (remake) make_swapchain();
}


uint64_t native_texture_identity_locked(uint64_t);

namespace {
// NVN's CPU read API returns tightly packed original texels, after preceding
// GPU writes complete. It cannot read stale guest backing memory instead.
void read_native_texels(CPU& c,bool strided) {
    const auto descriptor=c.x[0],view_address=c.x[1],region_address=c.x[2],output=c.x[3];
    uint64_t row_stride=strided?c.x[4]:0,image_stride=strided?c.x[5]:0;
    constexpr uint64_t limit=256ull<<20;
    if(!native_guest_span(region_address,24,1)||!output||row_stride>limit||image_stride>limit)
        throw std::invalid_argument("native texture readback input/stride");
    std::array<int32_t,6> region;std::memcpy(region.data(),reinterpret_cast<const void*>(region_address),24);
    const auto view=read_view(c,view_address);
    wait_submits_so_far(kWaitFinish);worker_finish();
    std::lock_guard gpu_guard(g_gpu);
    if(!init())throw std::runtime_error("native texture readback GPU unavailable");
    if(async_gpu())frame_wait_all();
    uint64_t texture;
    {std::shared_lock registry(objects_lock());texture=native_texture_identity_locked(descriptor);}
    const auto* source=get<Texture>(texture);
    if(!source)throw std::invalid_argument("native texture readback lost source");
    static std::atomic<unsigned> requests{0};
    if(++requests<=12)log("native texture readback request key=%llx source=%llx target=%u format=%u size=%ux%ux%u levels=%u samples=%u region=%d,%d,%d/%d,%d,%d mip=%u row=%llu image=%llu",
        (unsigned long long)descriptor,(unsigned long long)texture,source->target,source->format,source->width,source->height,source->depth,source->levels,source->samples,
        region[0],region[1],region[2],region[3],region[4],region[5],view.base_level,(unsigned long long)row_stride,(unsigned long long)image_stride);
    if(source->target!=1||source->depth!=1||format_aspect(source->format))
        throw std::invalid_argument("native texture readback requires uncompressed 2D color");
    const auto bytes=native_buffer_texture_bytes(source->width,source->height,source->levels,source->format,source->samples,view,region,0);
    const auto rows=uint64_t(region[4]),row_bytes=bytes/rows;
    if(!row_stride)row_stride=row_bytes;
    if(row_stride<row_bytes||(rows-1)>(limit-row_bytes)/row_stride)
        throw std::invalid_argument("native texture readback output row extent");
    const auto span=(rows-1)*row_stride+row_bytes;
    if(!native_guest_span(output,span,2))throw std::invalid_argument("native texture readback output is not writable");
    auto* image=image_of(texture);
    if(!image||image->aspect!=VK_IMAGE_ASPECT_COLOR_BIT||image->format!=vk_format(source->format)||
       image->alpha_from_r||guest_extent(*image,0).width!=source->width||guest_extent(*image,0).height!=source->height||image->layers!=1||image->depth!=1||
       vk_block_bytes(image->format)!=native_texture_block(source->format).bytes)
        throw std::invalid_argument("native texture readback converted/native image profile");
    if(!async_gpu())g_upload_used=0; // All prior synchronous work has completed.
    if(!begin())throw std::runtime_error("native texture readback command begin failed");
    image=ensure_contents(g_cb,texture);
    if(!image)throw std::runtime_error("native texture readback image unavailable");
    if(image->guest_w){scaled_to_plain(g_cb,*image);image=&plain_image(g_cb,*image);}  // NX_RES_SCALE
    const auto old_layout=image->layout;
    auto staging=upload_alloc(bytes,16);
    if(!staging.ptr||!staging.buffer)throw std::runtime_error("native texture readback staging unavailable");
    transition(g_cb,*image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy copy{};copy.bufferOffset=staging.offset;copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,view.base_level,0,1};
    copy.imageOffset={region[0],region[1],0};copy.imageExtent={uint32_t(region[3]),uint32_t(region[4]),1};
    p_vkCmdCopyImageToBuffer(g_cb,image->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,staging.buffer,1,&copy);
    VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=staging.buffer;barrier.offset=staging.offset;barrier.size=bytes;
    p_vkCmdPipelineBarrier(g_cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);
    if(old_layout!=VK_IMAGE_LAYOUT_UNDEFINED)transition(g_cb,*image,old_layout);
    if(async_gpu()) {
        const auto before=frame_completed();frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
        if(frame_completed()<=before)throw std::runtime_error("native texture readback did not complete submission");
    } else {
        native_counter_part_end(g_cb);
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&g_cb;
        if(p_vkEndCommandBuffer(g_cb)!=VK_SUCCESS||p_vkResetFences(g_device,1,&g_fence)!=VK_SUCCESS||
           p_vkQueueSubmit(g_queue,1,&submit,g_fence)!=VK_SUCCESS||p_vkWaitForFences(g_device,1,&g_fence,VK_TRUE,2'000'000'000ull)!=VK_SUCCESS)
            throw std::runtime_error("native texture readback synchronous submission failed");
    }
    if(!native_guest_span(output,span,2))throw std::invalid_argument("native texture readback output revoked");
    for(uint64_t row=0;row<rows;++row)std::memcpy(reinterpret_cast<void*>(output+row*row_stride),staging.ptr+row*row_bytes,row_bytes);
    static std::atomic<unsigned> completed{0};
    if(++completed<=12)log("native texture readback completed bytes=%llu destination-span=%llu GPU-fence=1",(unsigned long long)bytes,(unsigned long long)span);
}
void TextureReadTexelsNative(CPU& c){read_native_texels(c,false);}
void TextureReadTexelsStridedNative(CPU& c){read_native_texels(c,true);}
}
NX_HLE("nvnTextureReadTexels",TextureReadTexelsNative);
NX_HLE("nvnTextureReadTexelsStrided",TextureReadTexelsStridedNative);

}  // namespace nx::nvn
