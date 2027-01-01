cmake_minimum_required(VERSION 3.25)
project(SwitchGamesRecomp C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The game this build is for: games/<NX_GAME>/ holds what only that game needs (game.cpp: nx/game.h), the shared
# runtime is the rest. One build directory per game.
set(NX_GAME "hades" CACHE STRING "Game to build (a folder under games/)")
set(NX_GAME_DIR "${CMAKE_SOURCE_DIR}/games/${NX_GAME}")
if(NOT EXISTS "${NX_GAME_DIR}/game.cpp")
    message(FATAL_ERROR "games/${NX_GAME}/game.cpp not found")
endif()

# Generated code of the game (python -m recomp <nso> <gen dir>/<module> --name <module> --base ...). Never committed.
# Hades keeps the layout from before there were other games (private/gen); the others use private/<game>/gen.
if(NX_GAME STREQUAL "hades")
    set(NX_GEN_DEFAULT "${CMAKE_SOURCE_DIR}/private/gen")
else()
    set(NX_GEN_DEFAULT "${CMAKE_SOURCE_DIR}/private/${NX_GAME}/gen")
endif()
set(NX_GEN_DIR "${NX_GEN_DEFAULT}" CACHE PATH "Recompiled module sources")

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(-Wno-unused-label -Wno-unused-value -Wno-parentheses-equality -Wno-unused-variable
                        -Wno-unused-but-set-variable -Wno-constant-logical-operand -Wno-unused-function)
endif()
if(MSVC)
    add_compile_options(/arch:AVX2)
endif()
if(WIN32)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

# Unit tests of runtime pieces that build without the game (docs/nvn/WINDOWS-PLAN.md, "Test plan"): ctest.
option(NX_TESTS "Build the standalone unit tests" OFF)
if(NX_TESTS AND NOT ANDROID)
    enable_testing()
    add_executable(native_texture_clear_test tests/native_texture_clear_test.cpp)
    target_include_directories(native_texture_clear_test PRIVATE runtime/src)
    add_test(NAME native_texture_clear COMMAND native_texture_clear_test)
    add_executable(native_mii_defaults_test tests/native_mii_defaults_test.cpp)
    target_include_directories(native_mii_defaults_test PRIVATE runtime/src)
    add_test(NAME native_mii_defaults COMMAND native_mii_defaults_test)
    add_executable(sdk53_sampler_values_test tests/sdk53_sampler_values_test.cpp)
    target_include_directories(sdk53_sampler_values_test PRIVATE runtime/src)
    add_test(NAME sdk53_sampler_values COMMAND sdk53_sampler_values_test)
    add_executable(sdk53_texture_wire_test tests/sdk53_texture_wire_test.cpp)
    target_include_directories(sdk53_texture_wire_test PRIVATE runtime/src)
    add_test(NAME sdk53_texture_wire COMMAND sdk53_texture_wire_test)
    add_executable(native_mii_random_test tests/native_mii_random_test.cpp)
    target_include_directories(native_mii_random_test PRIVATE runtime/src)
    add_test(NAME native_mii_random COMMAND native_mii_random_test)
    add_executable(native_control_metadata_test tests/native_control_metadata_test.cpp)
    target_include_directories(native_control_metadata_test PRIVATE runtime/src)
    add_test(NAME native_control_metadata COMMAND native_control_metadata_test)
    add_executable(native_font_bundle_test tests/native_font_bundle_test.cpp)
    target_include_directories(native_font_bundle_test PRIVATE runtime/src)
    add_test(NAME native_font_bundle COMMAND native_font_bundle_test)
    add_executable(native_audio_sdk_layout_test tests/native_audio_sdk_layout_test.cpp)
    target_include_directories(native_audio_sdk_layout_test PRIVATE runtime/src)
    add_test(NAME native_audio_sdk_layout COMMAND native_audio_sdk_layout_test)
    add_executable(native_volume_profile_test tests/native_volume_profile_test.cpp)
    target_include_directories(native_volume_profile_test PRIVATE runtime/src)
    add_test(NAME native_volume_profile COMMAND native_volume_profile_test)
    add_executable(native_compute_profile_test tests/native_compute_profile_test.cpp)
    target_include_directories(native_compute_profile_test PRIVATE runtime/src)
    add_test(NAME native_compute_profile COMMAND native_compute_profile_test)
    add_executable(native_texture_layers_test tests/native_texture_layers_test.cpp)
    target_include_directories(native_texture_layers_test PRIVATE runtime/src)
    add_test(NAME native_texture_layers COMMAND native_texture_layers_test)
    add_executable(native_perf_test tests/native_perf_test.cpp)
    target_include_directories(native_perf_test PRIVATE runtime/src)
    add_test(NAME native_perf COMMAND native_perf_test)
    add_executable(native_capture_window_test tests/native_capture_window_test.cpp)
    target_include_directories(native_capture_window_test PRIVATE runtime/src)
    add_test(NAME native_capture_window COMMAND native_capture_window_test)
    add_executable(native_pool_lineage_test tests/native_pool_lineage_test.cpp)
    target_include_directories(native_pool_lineage_test PRIVATE runtime/src)
    find_package(Threads REQUIRED)
    target_link_libraries(native_pool_lineage_test PRIVATE Threads::Threads)
    add_test(NAME native_pool_lineage COMMAND native_pool_lineage_test)
    add_executable(native_point_size_patch_test tests/native_point_size_patch_test.cpp)
    target_include_directories(native_point_size_patch_test PRIVATE runtime/src)
    add_test(NAME native_point_size_patch COMMAND native_point_size_patch_test)
    add_executable(native_sampled_profile_test tests/native_sampled_profile_test.cpp)
    target_include_directories(native_sampled_profile_test PRIVATE runtime/src)
    add_test(NAME native_sampled_profile COMMAND native_sampled_profile_test)
    add_executable(sdk53_packaged_texture_test tests/sdk53_packaged_texture_test.cpp)
    target_include_directories(sdk53_packaged_texture_test PRIVATE runtime/src)
    add_test(NAME sdk53_packaged_texture COMMAND sdk53_packaged_texture_test)
    add_executable(sdk53_sampler_descriptor_test tests/sdk53_sampler_descriptor_test.cpp)
    target_include_directories(sdk53_sampler_descriptor_test PRIVATE runtime/src)
    add_test(NAME sdk53_sampler_descriptor COMMAND sdk53_sampler_descriptor_test)
    add_executable(sdk53_texture_descriptor_test tests/sdk53_texture_descriptor_test.cpp)
    target_include_directories(sdk53_texture_descriptor_test PRIVATE runtime/src)
    add_test(NAME sdk53_texture_descriptor COMMAND sdk53_texture_descriptor_test)
    add_executable(native_exit_policy_test tests/native_exit_policy_test.cpp)
    target_include_directories(native_exit_policy_test PRIVATE runtime/src)
    add_test(NAME native_exit_policy COMMAND native_exit_policy_test)
    add_executable(native_touch_policy_test tests/native_touch_policy_test.cpp)
    target_include_directories(native_touch_policy_test PRIVATE runtime/src)
    add_test(NAME native_touch_policy COMMAND native_touch_policy_test)
    add_executable(native_hid_policy_test tests/native_hid_policy_test.cpp)
    target_include_directories(native_hid_policy_test PRIVATE runtime/src)
    add_test(NAME native_hid_policy COMMAND native_hid_policy_test)
    add_executable(sdk53_window_builder_test tests/sdk53_window_builder_test.cpp)
    target_include_directories(sdk53_window_builder_test PRIVATE runtime/src)
    add_test(NAME sdk53_window_builder COMMAND sdk53_window_builder_test)
    add_executable(sdk53_texture_builder_test tests/sdk53_texture_builder_test.cpp)
    target_include_directories(sdk53_texture_builder_test PRIVATE runtime/src)
    add_test(NAME sdk53_texture_builder COMMAND sdk53_texture_builder_test)
    add_executable(texture_format_test tests/texture_format_test.cpp)
    target_include_directories(texture_format_test PRIVATE runtime/src)
    add_test(NAME texture_format COMMAND texture_format_test)
    if(WIN32)  # creates and destroys real Win32 windows
    add_executable(vi_state_test tests/vi_state_test.cpp runtime/src/vi_state.cpp)
    target_include_directories(vi_state_test PRIVATE runtime/include runtime/src)
    add_test(NAME vi_state COMMAND vi_state_test)
    endif()
    add_executable(module_init_test tests/module_init_test.cpp runtime/src/module_init.cpp)
    target_include_directories(module_init_test PRIVATE runtime/include runtime/src)
    add_test(NAME module_init COMMAND module_init_test)
    add_executable(verified_parental_test tests/verified_parental_test.cpp runtime/src/mk8_verified_services.cpp runtime/src/verified_services/event.cpp runtime/src/verified_services/services/addon_content.cpp runtime/src/verified_services/services/parental_control.cpp)
    target_include_directories(verified_parental_test PRIVATE runtime/include runtime/src)
    if(WIN32)
        target_link_libraries(verified_parental_test PRIVATE bcrypt)
    endif()
    target_compile_definitions(verified_parental_test PRIVATE _CRT_SECURE_NO_WARNINGS)
    add_test(NAME verified_parental COMMAND verified_parental_test)
    if(WIN32)  # hides, shows and focuses real Win32 windows
    add_executable(focus_policy_test tests/focus_policy_test.cpp runtime/src/mk8_focus_policy.cpp)
    target_include_directories(focus_policy_test PRIVATE runtime/include runtime/src)
    add_test(NAME focus_policy COMMAND focus_policy_test)
    set_tests_properties(focus_policy PROPERTIES TIMEOUT 10)
    endif()
    add_executable(ipc_domain_test tests/ipc_domain_test.cpp runtime/src/ipc.cpp)
    target_include_directories(ipc_domain_test PRIVATE runtime/include runtime/src)
    add_test(NAME ipc_domain COMMAND ipc_domain_test)
    if(WIN32)  # creates real Win32 windows
    add_executable(window_controller_test tests/window_controller_test.cpp runtime/src/mk8_window_controller.cpp)
    target_include_directories(window_controller_test PRIVATE runtime/include runtime/src)
    add_test(NAME window_controller COMMAND window_controller_test)
    endif()
    add_executable(loader_symbol_test tests/loader_symbol_test.cpp runtime/src/loader.cpp)
    target_include_directories(loader_symbol_test PRIVATE runtime/include runtime/src)
    target_compile_definitions(loader_symbol_test PRIVATE _CRT_SECURE_NO_WARNINGS)
    add_test(NAME loader_symbols COMMAND loader_symbol_test)
    add_executable(romfs_image_probe tests/romfs_image_probe.cpp)
    target_include_directories(romfs_image_probe PRIVATE runtime/src)
    add_executable(romfs_image_test tests/romfs_image_test.cpp)
    target_include_directories(romfs_image_test PRIVATE runtime/src)
    # Small made-up RomFS images: written here, since the repository holds no binary files.
    set(NX_ROMFS_FIXTURES "${CMAKE_BINARY_DIR}/romfs-fixtures" CACHE PATH "Authored RomFS test inputs")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/make_romfs_fixtures.py" "${NX_ROMFS_FIXTURES}" COMMAND_ERROR_IS_FATAL ANY)
    add_test(NAME romfs_image COMMAND romfs_image_test "${NX_ROMFS_FIXTURES}")
    if(WIN32)  # opens its fixtures with the Win32 share-mode API
    add_executable(native_readonly_storage_test tests/native_readonly_storage_test.cpp)
    target_include_directories(native_readonly_storage_test PRIVATE runtime/src)
    target_link_libraries(native_readonly_storage_test PRIVATE bcrypt)
    add_test(NAME native_readonly_storage COMMAND native_readonly_storage_test "${NX_ROMFS_FIXTURES}")
    add_executable(addon_library_test tests/addon_library_test.cpp runtime/src/verified_services/event.cpp runtime/src/verified_services/services/addon_content.cpp)
    target_include_directories(addon_library_test PRIVATE runtime/include runtime/src)
    target_link_libraries(addon_library_test PRIVATE bcrypt)
    add_test(NAME addon_library COMMAND addon_library_test "${NX_ROMFS_FIXTURES}")
    endif()
    add_executable(gpu_pick_test tests/gpu_pick_test.cpp runtime/src/nvn/nvn_gpu_pick.cpp)
    target_compile_definitions(gpu_pick_test PRIVATE NX_GPU_PICK_STANDALONE)
    target_include_directories(gpu_pick_test PRIVATE runtime/src/nvn)
    add_test(NAME gpu_pick COMMAND gpu_pick_test)
    add_executable(tiling_test tests/tiling_test.cpp runtime/src/nvn/nvn_tiling.cpp)
    target_include_directories(tiling_test PRIVATE runtime/src/nvn)
    add_test(NAME tiling COMMAND tiling_test --selftest)
    add_executable(astc_test tests/astc_test.cpp runtime/src/nvn/nvn_astc.cpp)
    target_include_directories(astc_test PRIVATE runtime/src/nvn)
    add_test(NAME astc COMMAND astc_test --selftest)
    add_executable(shader_cache_test tests/shader_cache_test.cpp runtime/src/nvn/nvn_shaders.cpp
                   runtime/src/nvn/nvn_spirv_reflect.cpp)
    target_compile_definitions(shader_cache_test PRIVATE NX_SHADERS_STANDALONE)
    target_include_directories(shader_cache_test PRIVATE runtime/src/nvn)
    if(EXISTS "${CMAKE_SOURCE_DIR}/private/wonder/spirv")  # the game's own shaders: never in the repository
        add_test(NAME shader_cache COMMAND shader_cache_test "${CMAKE_SOURCE_DIR}/private/wonder")
    endif()
    if(WIN32)
        add_executable(memguard_test tests/memguard_test.cpp)
        target_link_libraries(memguard_test PRIVATE psapi)
        add_test(NAME memguard COMMAND memguard_test)
    endif()
endif()

# Without the generated code (a checkout with no game data) only the tests above are built.
file(GLOB NX_GEN_PROBE "${NX_GEN_DIR}/main/*.cpp")
if(NOT NX_GEN_PROBE)
    message(WARNING "No generated code in ${NX_GEN_DIR}/main: building the unit tests only")
    return()
endif()

set(NX_PREBUILT_MODULE_DIR "" CACHE PATH "Previously verified static modules with matching generated code and cpu.h")
set(NX_PREBUILT_MODULES "main;sdk;subsdk0" CACHE STRING "Modules taken from NX_PREBUILT_MODULE_DIR; the rest compile from NX_GEN_DIR")
option(NX_PREBUILT_WIDE "The prebuilt main was built with the two functions NX_ULTRAWIDE stands in for renamed" OFF)
# A patch module (an ExeFS subsdk1 added by a mod) is linked when its generated code exists.
set(NX_GAME_MODULES main sdk subsdk0)
if(EXISTS "${NX_GEN_DIR}/subsdk1/table.cpp")
    list(APPEND NX_GAME_MODULES subsdk1)
    add_compile_definitions(NX_PATCH_MODULE=1)
endif()
set(NX_GAME_LIBS)
foreach(mod ${NX_GAME_MODULES})
    list(APPEND NX_GAME_LIBS game_${mod})
    if(NX_PREBUILT_MODULE_DIR AND mod IN_LIST NX_PREBUILT_MODULES)
        add_library(game_${mod} STATIC IMPORTED)
        set_target_properties(game_${mod} PROPERTIES IMPORTED_LOCATION "${NX_PREBUILT_MODULE_DIR}/game_${mod}.lib")
        if(mod STREQUAL "main" AND NX_PREBUILT_WIDE)
            set_source_files_properties(runtime/src/mk8_wide.cpp PROPERTIES COMPILE_DEFINITIONS NX_WIDE_FLAT)
        endif()
        continue()
    endif()
    file(GLOB src CONFIGURE_DEPENDS "${NX_GEN_DIR}/${mod}/*.cpp")
    add_library(game_${mod} STATIC ${src})
    target_include_directories(game_${mod} PRIVATE runtime/include "${NX_GEN_DIR}/${mod}")
    if(mod STREQUAL "main")
        # NX_ULTRAWIDE (mk8_wide.cpp) stands in for these functions, which others call by name: their own files, where
        # nobody calls them, compile them under another one.
        set(wanted 00629DD4 0059F4F8)
        foreach(file ${src})
            if(NOT wanted)
                break()
            endif()
            if(file MATCHES "/table.cpp$")
                continue()
            endif()
            foreach(name ${wanted})
                file(STRINGS "${file}" found REGEX "^void main_${name}\\(" LIMIT_COUNT 1)
                if(found)
                    set_property(SOURCE "${file}" APPEND PROPERTY COMPILE_DEFINITIONS "main_${name}=game_${name}")
                    list(REMOVE_ITEM wanted ${name})
                endif()
            endforeach()
        endforeach()
        if(NOT wanted)
            set_source_files_properties(runtime/src/mk8_wide.cpp PROPERTIES COMPILE_DEFINITIONS NX_WIDE_FLAT)
        endif()
    endif()
    if(ANDROID)
        # Hidden visibility: calls between recompiled functions are direct, not through the PLT.
        # armv8.2-a+crypto: cpu.h's AES/SHA paths need __ARM_FEATURE_AES/SHA2 (the NDK default armv8-a has neither).
        target_compile_options(game_${mod} PRIVATE -O2 -fPIC -fvisibility=hidden -fno-semantic-interposition
                               -march=armv8.2-a+crypto)
    elseif(APPLE)
        target_compile_options(game_${mod} PRIVATE -O2 -fvisibility=hidden)
    elseif(UNIX)
        # Linux x86-64: AVX2/FMA/BMI as the Windows build (/arch:AVX2); no FMA contraction, so a guest fmul + fadd
        # rounds twice, as on the Switch.
        target_compile_options(game_${mod} PRIVATE -O2 -fvisibility=hidden -march=x86-64-v3 -ffp-contract=off)
    endif()
endforeach()

set(NX_RUNTIME_SOURCES
    runtime/src/module_init.cpp
    runtime/src/main.cpp
    runtime/src/mk8_wide.cpp
    runtime/src/mk8_views.cpp
    runtime/src/sampler.cpp
    runtime/src/loader.cpp
    runtime/src/memory.cpp
    runtime/src/kernel.cpp
    runtime/src/kernel_watch.cpp
    runtime/src/ipc.cpp
    runtime/src/mk8_verified_services.cpp
    runtime/src/verified_services/event.cpp
    runtime/src/verified_services/services/addon_content.cpp
    runtime/src/verified_services/services/parental_control.cpp
    runtime/src/mk8_focus_policy.cpp
    runtime/src/mk8_window_controller.cpp
    runtime/src/svc_am.cpp
    runtime/src/svc_applets.cpp
    runtime/src/svc_set.cpp
    runtime/src/svc_misc.cpp
    runtime/src/svc_time.cpp
    runtime/src/svc_process.cpp
    runtime/src/hle_fs.cpp
    runtime/src/svc_account.cpp
    runtime/src/hle_ro.cpp
    runtime/src/vi_state.cpp
    runtime/src/hle_vi.cpp
    runtime/src/hle_hid.cpp
    runtime/src/hle_net.cpp
    runtime/src/hle_audio.cpp
    runtime/src/hle_pl.cpp
    runtime/src/input_script.cpp
    runtime/src/touch_layout.cpp
    runtime/src/perf_hint.cpp
    runtime/src/frame_stats.cpp
    runtime/src/write_watch.cpp
    runtime/src/nvn/nvn_caps.cpp
    runtime/src/nvn/nvn_renderpass.cpp
    runtime/src/nvn/nvn_gpu_busy.cpp
    runtime/src/nvn/native_counters.cpp
    runtime/src/nvn/nvn_janitor.cpp
    runtime/src/nvn/nvn_trace.cpp
    runtime/src/nvn/nvn_device.cpp
    runtime/src/nvn/nvn_objects.cpp
    runtime/src/nvn/nvn_incarnation.cpp
    runtime/src/nvn/nvn_texture_layout.cpp
    runtime/src/nvn/nvn_program.cpp
    runtime/src/nvn/nvn_queue.cpp
    runtime/src/nvn/nvn_cmd.cpp
    runtime/src/nvn/nvn_state.cpp
    runtime/src/nvn/nvn_format.cpp
    runtime/src/nvn/nvn_enums.cpp
    runtime/src/nvn/nvn_sampler.cpp
    runtime/src/nvn/nvn_sampler_objects.cpp
    runtime/src/nvn/nvn_draw_state.cpp
    runtime/src/nvn/nvn_raster.cpp
    runtime/src/nvn/nvn_worker.cpp
    runtime/src/nvn/nvn_shaders.cpp
    runtime/src/nvn/nvn_spirv_reflect.cpp
    runtime/src/nvn/nvn_tiling.cpp
    runtime/src/nvn/nvn_vk.cpp
    runtime/src/nvn/nvn_gpu_pick.cpp
    runtime/src/nvn/nvn_image.cpp
    runtime/src/nvn/nvn_res_scale.cpp runtime/src/nvn/nvn_res_trace.cpp
    runtime/src/nvn/nvn_frames.cpp
    runtime/src/nvn/nvn_parallel.cpp
    runtime/src/nvn/nvn_tween.cpp runtime/src/nvn/nvn_pacer.cpp runtime/src/nvn/nvn_dedup.cpp
    runtime/src/nvn/nvn_replay_counts.cpp
    runtime/src/nvn/nvn_written.cpp
    runtime/src/nvn/nvn_replay.cpp
    runtime/src/nvn/nvn_debug.cpp
    runtime/src/nvn/nvn_binds.cpp
    runtime/src/nvn/nvn_copy.cpp
    runtime/src/nvn/nvn_pipeline.cpp
    runtime/src/nvn/nvn_dummy.cpp
    runtime/src/nvn/nvn_pipeline_cache.cpp
    runtime/src/nvn/nvn_pipeline_prewarm.cpp
    runtime/src/nvn/nvn_pipeline_recipes.cpp
    runtime/src/native_overlay.cpp
    runtime/src/nvn/nvn_upload.cpp
    runtime/src/nvn/nvn_astc.cpp
    runtime/src/nvn/nvn_spirv_patch.cpp
    runtime/src/nvn/nvn_spirv_clip.cpp
    runtime/src/nvn/nvn_ultrawide.cpp
    runtime/src/nvn/nvn_present.cpp
    runtime/src/nvn/nvn_bc.cpp
    runtime/src/nvn/nvn_draw.cpp
    runtime/src/nvn/nvn_sets.cpp
    runtime/src/nvn/nvn_clears.cpp
    runtime/src/nvn/nvn_mask_clear.cpp
    runtime/src/nvn/nvn_draw_trace.cpp
    runtime/src/vk_bridge.cpp
    runtime/src/vk_swapchain.cpp
    runtime/src/vk_gen.cpp
    runtime/src/vk_present.cpp
)
file(GLOB NX_GAME_SOURCES CONFIGURE_DEPENDS "${NX_GAME_DIR}/*.cpp")
list(APPEND NX_RUNTIME_SOURCES ${NX_GAME_SOURCES})

# Vulkan headers (the same registry version tools/gen_vk.py generated from). The loader comes with the GPU driver.
if(DEFINED ENV{VULKAN_SDK})
    set(NX_VULKAN_SDK "$ENV{VULKAN_SDK}" CACHE PATH "Vulkan SDK")
else()
    set(NX_VULKAN_SDK "" CACHE PATH "Vulkan SDK, or a checkout of Vulkan-Headers")
endif()

if(ANDROID)
    # NativeActivity app: lib<game>.so, entry android_main (android_native_app_glue).
    set(GLUE "${ANDROID_NDK}/sources/android/native_app_glue")
    add_library(${NX_GAME} SHARED ${NX_RUNTIME_SOURCES} runtime/src/platform_android.cpp
        runtime/src/platform_android_input.cpp runtime/src/platform_android_audio.cpp runtime/src/memguard_android.cpp
        "${GLUE}/android_native_app_glue.c")
    target_include_directories(${NX_GAME} PRIVATE runtime/include runtime/src "${NX_GAME_DIR}" "${NX_VULKAN_SDK}/include" "${GLUE}")
    # Our ANativeActivity_onCreate (platform_android.cpp) runs first, on the UI thread, then calls the glue's.
    set_source_files_properties("${GLUE}/android_native_app_glue.c" PROPERTIES
        COMPILE_DEFINITIONS "ANativeActivity_onCreate=glue_ANativeActivity_onCreate")
    target_link_libraries(${NX_GAME} PRIVATE ${NX_GAME_LIBS} android log aaudio)
    target_compile_options(${NX_GAME} PRIVATE -fvisibility=hidden -fno-semantic-interposition -march=armv8.2-a+crypto)
    # The glue's ANativeActivity_onCreate must be exported. 16 KB page alignment: Android 15+ devices with 16 KB pages.
    target_link_options(${NX_GAME} PRIVATE -u ANativeActivity_onCreate -Wl,-z,max-page-size=16384)
elseif(APPLE)
    # macOS: SDL3 (window, input, audio) and the Vulkan loader + MoltenVK from Homebrew
    # (brew install sdl3 vulkan-headers vulkan-loader molten-vk).
    find_package(SDL3 REQUIRED CONFIG)
    find_path(NX_VULKAN_INCLUDE vulkan/vulkan.h HINTS /opt/homebrew/include /usr/local/include)
    add_executable(${NX_GAME} ${NX_RUNTIME_SOURCES} runtime/src/platform_mac.cpp runtime/src/memguard_mac.cpp)
    target_include_directories(${NX_GAME} PRIVATE runtime/include runtime/src "${NX_GAME_DIR}" "${NX_VULKAN_INCLUDE}")
    target_link_libraries(${NX_GAME} PRIVATE ${NX_GAME_LIBS} SDL3::SDL3)
    target_compile_options(${NX_GAME} PRIVATE -fvisibility=hidden)
    # The menus' AVC movies: libavcodec (brew install ffmpeg pkgconf) stands in for Media Foundation.
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(NX_LIBAVCODEC REQUIRED IMPORTED_TARGET libavcodec libavutil)
    target_link_libraries(${NX_GAME} PRIVATE PkgConfig::NX_LIBAVCODEC)
    target_compile_definitions(${NX_GAME} PRIVATE NX_AVC_FFMPEG)
    # The executable loads near 0x1_0000_0000, below the guest ranges (0x40_0000_0000 and up). The game runs on its
    # own thread with a 64 MiB stack (platform_mac.cpp), so the main thread's stack size does not matter.
elseif(UNIX)
    # Linux: SDL3 (window, input, audio) and the system Vulkan loader, as on macOS. SDL3 from the distribution or a
    # local build (-DCMAKE_PREFIX_PATH=<its install prefix>).
    find_package(SDL3 REQUIRED CONFIG)
    find_package(Threads REQUIRED)
    find_path(NX_VULKAN_INCLUDE vulkan/vulkan.h HINTS "${NX_VULKAN_SDK}/include" /usr/include /usr/local/include)
    add_executable(${NX_GAME} ${NX_RUNTIME_SOURCES} runtime/src/platform_linux.cpp runtime/src/memguard_linux.cpp)
    target_include_directories(${NX_GAME} PRIVATE runtime/include runtime/src "${NX_GAME_DIR}" "${NX_VULKAN_INCLUDE}")
    target_link_libraries(${NX_GAME} PRIVATE ${NX_GAME_LIBS} SDL3::SDL3 Threads::Threads ${CMAKE_DL_LIBS})
    # The menus' AVC movies: the system libavcodec stands in for Media Foundation (native_avc_bridge.h).
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(NX_LIBAVCODEC REQUIRED IMPORTED_TARGET libavcodec libavutil)
    target_link_libraries(${NX_GAME} PRIVATE PkgConfig::NX_LIBAVCODEC)
    target_compile_definitions(${NX_GAME} PRIVATE NX_AVC_FFMPEG)
    target_compile_options(${NX_GAME} PRIVATE -fvisibility=hidden -march=x86-64-v3 -ffp-contract=off)
    # The executable (PIE) loads near 0x55_5555_0000_0000, far above the guest ranges (0x40_0000_0000 and up). The
    # game runs on its own thread with a 64 MiB stack (platform_linux.cpp).
else()
    # Controllers for all eight players: SDL3, linked in (-DSDL3_DIR=<install>/cmake). Without it: XInput, four at most.
    find_package(SDL3 CONFIG QUIET COMPONENTS SDL3-static)
    if(TARGET SDL3::SDL3-static)
        set(NX_PAD_LIBS SDL3::SDL3-static)
        set(NX_PAD_DEFINITIONS NX_SDL_PADS)
    else()
        message(STATUS "SDL3 not found: controllers through XInput, four at most")
    endif()
    set(NX_RUNTIME_OBJECT_DIR "" CACHE PATH "Verified native runtime object directory; requires identical production sources and headers")
    if(NX_RUNTIME_OBJECT_DIR)
        file(GLOB_RECURSE NX_RUNTIME_OBJECTS "${NX_RUNTIME_OBJECT_DIR}/*.obj")
        add_library(nx_runtime_objects OBJECT IMPORTED)
        set_target_properties(nx_runtime_objects PROPERTIES IMPORTED_OBJECTS "${NX_RUNTIME_OBJECTS}")
    else()
    add_library(nx_runtime_objects OBJECT ${NX_RUNTIME_SOURCES} runtime/src/platform_win.cpp runtime/src/pads_sdl.cpp runtime/src/memguard_win.cpp)
    target_compile_definitions(nx_runtime_objects PRIVATE ${NX_PAD_DEFINITIONS})
    target_link_libraries(nx_runtime_objects PRIVATE ${NX_PAD_LIBS})
    endif()
    # How the runtime itself is optimized (BUILD-SPEED.md). NX_PGO: "generate" for a build that writes a profile while
    # it runs, or the merged profile to build with. NX_LTO: across its files; needs -DCMAKE_LINKER=<lld-link>.
    set(NX_PGO "" CACHE STRING "generate, or a .profdata file")
    option(NX_LTO "ThinLTO of the runtime (lld-link)" OFF)
    if(NOT NX_RUNTIME_OBJECT_DIR)
        if(NX_PGO STREQUAL "generate")
            target_compile_options(nx_runtime_objects PRIVATE -fprofile-generate)
            target_compile_definitions(nx_runtime_objects PRIVATE NX_PGO_GENERATE=1)
            file(GLOB_RECURSE NX_PROFILE_RUNTIME "$ENV{ProgramFiles}/LLVM/lib/clang/*/clang_rt.profile-x86_64.lib")
            if(NOT NX_PROFILE_RUNTIME)
                message(FATAL_ERROR "NX_PGO=generate: no clang_rt.profile-x86_64.lib under Program Files/LLVM")
            endif()
        elseif(NX_PGO)
            target_compile_options(nx_runtime_objects PRIVATE "-fprofile-use=${NX_PGO}" -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date)
            set_property(TARGET nx_runtime_objects APPEND PROPERTY OBJECT_DEPENDS "${NX_PGO}")
        endif()
        if(NX_LTO)
            target_compile_options(nx_runtime_objects PRIVATE -flto=thin)
        endif()
    endif()
    # The manifest asks for the segment heap (no measurable difference: BUILD-SPEED.md).
    add_executable(${NX_GAME} runtime/src/entry_win.cpp runtime/src/heap.manifest $<TARGET_OBJECTS:nx_runtime_objects>)
    if(NX_PROFILE_RUNTIME)
        target_link_libraries(${NX_GAME} PRIVATE ${NX_PROFILE_RUNTIME})
    endif()
    if(NOT NX_RUNTIME_OBJECT_DIR)
        target_include_directories(nx_runtime_objects PRIVATE runtime/include runtime/src "${NX_GAME_DIR}" "${NX_VULKAN_SDK}/include")
    endif()
    target_link_libraries(${NX_GAME} PRIVATE ${NX_GAME_LIBS} ${NX_PAD_LIBS} xinput xaudio2 ole32 psapi bcrypt mfplat mfuuid wmcodecdspuuid)
    if(NX_TESTS)
        add_executable(native_device_fixture tests/native_device_fixture.cpp $<TARGET_OBJECTS:nx_runtime_objects>)
        target_compile_definitions(native_device_fixture PRIVATE NX_AUTHORED_IMAGE_PATH="${NX_ROMFS_FIXTURES}/valid.bin")
        target_include_directories(native_device_fixture PRIVATE runtime/include runtime/src "${NX_VULKAN_SDK}/include")
        target_link_libraries(native_device_fixture PRIVATE ${NX_GAME_LIBS} ${NX_PAD_LIBS} xinput xaudio2 ole32 psapi bcrypt mfplat mfuuid wmcodecdspuuid mfreadwrite)
        target_link_options(native_device_fixture PRIVATE /STACK:67108864 /HIGHENTROPYVA:NO /MAP)
        add_test(NAME native_device_cpu COMMAND native_device_fixture)
        add_test(NAME native_wait_timeout_cancel_cpu COMMAND native_device_fixture --wait-timeout-cancel-race)
        add_test(NAME native_call_phase_cpu COMMAND native_device_fixture --call-phase)
        set_tests_properties(native_call_phase_cpu PROPERTIES ENVIRONMENT "NX_LOG=${CMAKE_BINARY_DIR}/call-phase-test.log")
        add_test(NAME native_call_phase_callbacks_cpu COMMAND native_device_fixture --call-phase-callbacks)
        set_tests_properties(native_call_phase_callbacks_cpu PROPERTIES ENVIRONMENT "NX_LOG=${CMAKE_BINARY_DIR}/call-phase-callback-test.log")
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        add_test(NAME native_buffer_lineage_cpu COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_SOURCE_DIR}/tests/native_buffer_lineage_stream.py" $<TARGET_FILE:native_device_fixture>)
        add_test(NAME native_worker_inventory_cpu COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_SOURCE_DIR}/tests/native_worker_inventory_stream.py" $<TARGET_FILE:native_device_fixture>)
        add_test(NAME native_worker_context_cpu COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_SOURCE_DIR}/tests/native_worker_inventory_stream.py" $<TARGET_FILE:native_device_fixture> filtered)
        add_test(NAME native_worker_context_invalid_cpu COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_SOURCE_DIR}/tests/native_worker_inventory_stream.py" $<TARGET_FILE:native_device_fixture> invalid)
        add_test(NAME native_callback_state_cpu COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_SOURCE_DIR}/tests/native_callback_state_stream.py" $<TARGET_FILE:native_device_fixture>)
        add_test(NAME native_frame_context_cpu COMMAND native_device_fixture --frame-context)
        set_tests_properties(native_frame_context_cpu PROPERTIES ENVIRONMENT
            "NX_LOG=${CMAKE_BINARY_DIR}/frame-context-test.log;NX_FRAME_CONTEXT=1;NX_FRAME_CONTEXT_START=0;NX_FRAME_CONTEXT_STOP=2;NX_FRAME_CONTEXT_EVERY=1;NX_FRAME_CONTEXT_LIMIT=6")
        add_test(NAME native_frame_mutex_cpu COMMAND native_device_fixture --frame-context-mutex)
        set_tests_properties(native_frame_mutex_cpu PROPERTIES ENVIRONMENT
            "NX_LOG=${CMAKE_BINARY_DIR}/frame-context-mutex-test.log;NX_FRAME_CONTEXT=1;NX_FRAME_CONTEXT_START=0;NX_FRAME_CONTEXT_STOP=0;NX_FRAME_CONTEXT_EVERY=1;NX_FRAME_CONTEXT_LIMIT=8"
            TIMEOUT 10)
        add_test(NAME native_pipeline_recipes COMMAND native_device_fixture --pipeline-recipes)
        add_test(NAME native_overlay COMMAND native_device_fixture --overlay)
        add_test(NAME native_thread_host_default COMMAND native_device_fixture --thread-policy)
        set_tests_properties(native_thread_host_default PROPERTIES ENVIRONMENT "NX_NATIVE_THREAD_PRIORITY=0" TIMEOUT 15)
        add_test(NAME native_thread_host_priorities COMMAND native_device_fixture --thread-policy)
        set_tests_properties(native_thread_host_priorities PROPERTIES ENVIRONMENT "NX_NATIVE_THREAD_PRIORITY=1" TIMEOUT 15)
        # NX_PARALLEL_REPLAY: the same submits replayed serially and by workers, on this machine's Vulkan device.
        add_test(NAME native_parallel_replay COMMAND native_device_fixture --parallel-replay)
        add_test(NAME native_parallel_replay_live COMMAND native_device_fixture --parallel-replay)
        add_test(NAME native_parallel_race COMMAND native_device_fixture --parallel-race)
        set_tests_properties(native_parallel_replay native_parallel_replay_live native_parallel_race PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600 RUN_SERIAL TRUE)
        set_tests_properties(native_parallel_replay_live PROPERTIES ENVIRONMENT
            "NX_SUBMIT_CHUNK_DRAWS=600;NX_COUNTER_DEFER=1;NX_GPU_TIME_SCALE=16")
        add_executable(native_sdk_mii_probe tests/native_sdk_mii_probe.cpp $<TARGET_OBJECTS:nx_runtime_objects>)
        target_include_directories(native_sdk_mii_probe PRIVATE runtime/include runtime/src "${NX_VULKAN_SDK}/include")
        target_link_libraries(native_sdk_mii_probe PRIVATE ${NX_GAME_LIBS} ${NX_PAD_LIBS} xinput xaudio2 ole32 psapi bcrypt mfplat mfuuid wmcodecdspuuid)
        target_link_options(native_sdk_mii_probe PRIVATE /STACK:67108864 /HIGHENTROPYVA:NO /MAP)

    endif()
    # The runtime uses the portable C library (getenv, fopen, ...) on every host: no "_s" variants.
    if(NOT NX_RUNTIME_OBJECT_DIR)
        target_compile_definitions(nx_runtime_objects PRIVATE _CRT_SECURE_NO_WARNINGS _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING)
    endif()
    if(MSVC)
        # Keep host allocations low so the guest ranges (0x40_0000_0000..0x70_0000_0000) are always free; a big
        # main-thread stack (recompiled calls nest deeply); a link map for tools/symbolize.py.
        target_link_options(${NX_GAME} PRIVATE /STACK:67108864 /HIGHENTROPYVA:NO /MAP)
    endif()
endif()

if(NX_TESTS)
    add_executable(native_counter_clock_test tests/native_counter_clock_test.cpp)
    target_include_directories(native_counter_clock_test PRIVATE runtime/src)
    add_test(NAME native_counter_clock COMMAND native_counter_clock_test)
    add_executable(native_avc_sps_test tests/native_avc_sps_test.cpp)
    target_include_directories(native_avc_sps_test PRIVATE runtime/src)
    add_test(NAME native_avc_sps COMMAND native_avc_sps_test)
endif()

if(NX_TESTS)
    add_executable(native_upload_dedup_arena_test tests/native_upload_dedup_arena_test.cpp)
    target_include_directories(native_upload_dedup_arena_test PRIVATE runtime/src)
    add_test(NAME native_upload_dedup_arena COMMAND native_upload_dedup_arena_test)
endif()

if(NX_TESTS)
    add_executable(native_yuv_layout_test tests/native_yuv_layout_test.cpp)
    target_include_directories(native_yuv_layout_test PRIVATE runtime/src)
    add_test(NAME native_yuv_layout COMMAND native_yuv_layout_test)
endif()

if(NX_TESTS)
    add_executable(native_replay_counts_test tests/native_replay_counts_test.cpp)
    target_include_directories(native_replay_counts_test PRIVATE runtime/src)
    add_test(NAME native_replay_counts COMMAND native_replay_counts_test)
    add_executable(native_conditions_test tests/native_conditions_test.cpp)
    target_include_directories(native_conditions_test PRIVATE runtime/src)
    add_test(NAME native_conditions COMMAND native_conditions_test)
    # The replay's reads against a model of guest memory, with its caches and without them.
    add_executable(native_replay_reads_test tests/native_replay_reads_test.cpp runtime/src/nvn/nvn_tween.cpp runtime/src/nvn/nvn_dedup.cpp runtime/src/nvn/nvn_written.cpp)
    target_include_directories(native_replay_reads_test PRIVATE runtime/include runtime/src "${NX_VULKAN_SDK}/include")
    target_compile_definitions(native_replay_reads_test PRIVATE _CRT_SECURE_NO_WARNINGS)
    add_test(NAME native_replay_reads COMMAND native_replay_reads_test)
    add_test(NAME native_replay_reads_uncached COMMAND native_replay_reads_test)
    set_tests_properties(native_replay_reads_uncached PROPERTIES ENVIRONMENT "NX_COMPOSE_CACHE=0;NX_RANGE_CACHE=0")
    add_test(NAME native_replay_reads_plan_slow COMMAND native_replay_reads_test)
    set_tests_properties(native_replay_reads_plan_slow PROPERTIES ENVIRONMENT "NX_PLAN_SLOW=1")
    # In-between frames: the blend of one uniform block.
    add_executable(native_tween_test tests/native_tween_test.cpp runtime/src/nvn/nvn_tween.cpp)
    target_include_directories(native_tween_test PRIVATE runtime/include runtime/src "${NX_VULKAN_SDK}/include")
    target_compile_definitions(native_tween_test PRIVATE _CRT_SECURE_NO_WARNINGS)
    add_test(NAME native_tween COMMAND native_tween_test)
    add_executable(native_sphere_test_test tests/native_sphere_test_test.cpp)
    target_include_directories(native_sphere_test_test PRIVATE runtime/include runtime/src "${NX_VULKAN_SDK}/include")
    target_compile_definitions(native_sphere_test_test PRIVATE _CRT_SECURE_NO_WARNINGS)
    add_test(NAME native_sphere_test COMMAND native_sphere_test_test)
    add_executable(mk8_views_test tests/mk8_views_test.cpp)
    add_test(NAME mk8_views COMMAND mk8_views_test)
    add_executable(native_fit_test tests/native_fit_test.cpp)
    target_include_directories(native_fit_test PRIVATE runtime/src)
    add_test(NAME native_fit COMMAND native_fit_test)
    add_executable(native_res_scale_test tests/native_res_scale_test.cpp)
    target_include_directories(native_res_scale_test PRIVATE runtime/src)
    target_compile_definitions(native_res_scale_test PRIVATE _CRT_SECURE_NO_WARNINGS)
    add_test(NAME native_res_scale COMMAND native_res_scale_test)
    add_executable(native_wide_test tests/native_wide_test.cpp)
    target_include_directories(native_wide_test PRIVATE runtime/src)
    target_compile_definitions(native_wide_test PRIVATE _CRT_SECURE_NO_WARNINGS)
    add_test(NAME native_wide COMMAND native_wide_test)
    add_executable(native_pads_test tests/native_pads_test.cpp runtime/src/pads_sdl.cpp)
    target_include_directories(native_pads_test PRIVATE runtime/include runtime/src)
    target_compile_definitions(native_pads_test PRIVATE _CRT_SECURE_NO_WARNINGS ${NX_PAD_DEFINITIONS})
    target_link_libraries(native_pads_test PRIVATE ${NX_PAD_LIBS})
    add_test(NAME native_pads COMMAND native_pads_test)
endif()
