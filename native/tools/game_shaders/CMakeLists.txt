# SPDX-License-Identifier: GPL-3.0-or-later
# The tools make_shaders.py runs: Mario Kart 8 Deluxe's own shaders (Maxwell code in your dump) -> Vulkan SPIR-V.
# They use the shader recompiler of suyu (GPL-3.0-or-later). Everything is fetched at a fixed version.
cmake_minimum_required(VERSION 3.24)
project(mk8_game_shaders LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)
set(BOOST_INCLUDE_LIBRARIES container intrusive)
set(BOOST_ENABLE_CMAKE ON)
FetchContent_Declare(boost EXCLUDE_FROM_ALL
    URL https://github.com/boostorg/boost/releases/download/boost-1.90.0/boost-1.90.0-cmake.tar.xz
    URL_HASH SHA512=6ae6e94664fe7f2fb01976b59b276ac5df8085c7503fa829d810fbfe495960cfec44fa2c36e2cb23480bc19c956ed199d4952b02639a00a6c07625d4e7130c2d)
FetchContent_Declare(fmt EXCLUDE_FROM_ALL GIT_REPOSITORY https://github.com/fmtlib/fmt GIT_TAG 407c905e45ad75fc29bf0f9bb7c5c2fd3475976f)
# sirit looks for this one with find_package.
FetchContent_Declare(SPIRV-Headers EXCLUDE_FROM_ALL GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Headers GIT_TAG 04f10f650d514df88b76d25e83db360142c7b174
    OVERRIDE_FIND_PACKAGE)
set(SIRIT_USE_SYSTEM_SPIRV_HEADERS ON CACHE BOOL "" FORCE)
set(SIRIT_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(sirit EXCLUDE_FROM_ALL GIT_REPOSITORY https://github.com/eden-emulator/sirit GIT_TAG b870b062998244231a4f08004d3b25151732c5c5)
FetchContent_Declare(unordered_dense EXCLUDE_FROM_ALL GIT_REPOSITORY https://github.com/martinus/unordered_dense GIT_TAG 7b55cab8418da1603496462ce3ccdb4cb1dc3368)
# Only its sources are used, none of its build files or submodules.
FetchContent_Declare(suyu GIT_REPOSITORY https://github.com/dougchansan/suyu-v0.0.4 GIT_TAG 5949cab3ba93233ddd1c319bfc6f010f6cfa910a
    GIT_SUBMODULES "" SOURCE_SUBDIR none)
FetchContent_MakeAvailable(boost fmt SPIRV-Headers sirit unordered_dense suyu)
if(NOT TARGET sirit::sirit)
    add_library(sirit::sirit ALIAS sirit)
endif()

# suyu's own list of files, without its other backends (its folder also holds files it does not build).
file(STRINGS ${suyu_SOURCE_DIR}/src/shader_recompiler/CMakeLists.txt LISTED REGEX "^ +(frontend|ir_opt|backend/spirv)/[a-z0-9_/]+\\.cpp$")
set(SOURCES)
foreach(file IN LISTS LISTED)
    string(STRIP "${file}" file)
    list(APPEND SOURCES "${suyu_SOURCE_DIR}/src/shader_recompiler/${file}")
endforeach()
add_library(shader_recompiler STATIC ${SOURCES} native_shaders.cpp host/host.cpp)
target_include_directories(shader_recompiler PUBLIC host ${suyu_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(shader_recompiler PUBLIC fmt::fmt sirit::sirit Boost::container Boost::intrusive unordered_dense::unordered_dense)
if(MSVC)
    target_compile_definitions(shader_recompiler PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN ARCHITECTURE_x86_64=1)
    target_compile_options(shader_recompiler PUBLIC /utf-8 /EHsc /bigobj /Zc:preprocessor /Zc:__cplusplus)
elseif(CMAKE_CXX_COMPILER_ID MATCHES Clang)
    target_compile_options(shader_recompiler PRIVATE -fbracket-depth=1024)
endif()
add_executable(offline_nvn_shader offline_nvn_shader.cpp)
target_link_libraries(offline_nvn_shader PRIVATE shader_recompiler)
add_executable(offline_compute offline_compute.cpp)
target_link_libraries(offline_compute PRIVATE shader_recompiler)
add_executable(yaz0_decode yaz0_decode.cpp)
