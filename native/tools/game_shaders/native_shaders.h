// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "shader_recompiler/environment.h"
#include <filesystem>
#include <map>
#include <span>
#include <vector>
namespace native_shaders {
class CacheIndex;
// Offline tooling input. Source begins with the complete 80-byte SPH; the
// caller is responsible for proving complete extent/provenance. No runtime
// raster-specialization claim is implied by constructing a snapshot.
enum class NativeStage { VertexB, Fragment };
enum class NativePixelFormat {
  RGBA8Unorm,
  RGBA8Snorm,
  RGBA8Sint,
  RGBA8Uint,
  BGRA8Unorm,
  R32Float,
  R32Sint,
  R32Uint,
  RGBA32Float,
  RGBA32Sint,
  RGBA32Uint
};
struct NativeCbufWord {
  u64 bank, offset;
  u32 value;
};
struct NativeTexture {
  u64 handle;
  Shader::TextureType type;
  std::optional<NativePixelFormat> format;
};
struct NativeReplacement {
  u64 bank, offset;
  Shader::ReplaceConstant value;
};
struct NativeInput {
  std::optional<NativeStage> stage;
  std::span<const std::byte> source;
  std::optional<u64> start_address, local_memory_size;
  std::optional<u32> viewport_transform, texture_bound_bank;
  std::optional<bool> proprietary_driver;
  std::span<const NativeCbufWord> cbuf_words;
  std::span<const NativeTexture> textures;
  std::span<const NativeReplacement> replacements;
};
// Native-owned snapshot, independent of VideoCommon and guest memory.
class Snapshot final : public Shader::Environment {
public:
  static Snapshot FromNativeInput(const NativeInput &input);
  static std::vector<Snapshot> ReadFirstPair(std::span<const std::byte> bytes);
  u64 ReadInstruction(u32 address) override;
  u32 ReadCbufValue(u32 index, u32 offset) override;
  Shader::TextureType ReadTextureType(u32 handle) override;
  Shader::TexturePixelFormat ReadTexturePixelFormat(u32 handle) override;
  bool IsTexturePixelFormatInteger(u32 handle) override;
  u32 ReadViewportTransformState() override { return viewport; }
  u32 TextureBoundBuffer() const override { return texture_bound; }
  u32 LocalMemorySize() const override { return local_size; }
  u32 SharedMemorySize() const override { return shared_size; }
  std::array<u32, 3> WorkgroupSize() const override;
  bool HasHLEMacroState() const override { return !replacements.empty(); }
  std::optional<Shader::ReplaceConstant>
  GetReplaceConstBuffer(u32 bank, u32 offset) override;
  void Dump(u64, u64) override {}
  size_t CodeBytes() const { return code.size() * 8; }
  size_t CbufWords() const { return cbufs.size(); }
  size_t TextureMetadata() const { return types.size(); }
  const std::vector<u32> &PixelFormatQueries() const {
    return pixel_format_queries;
  }

private:
  friend class CacheIndex;
  static Snapshot ReadEnvironment(std::span<const std::byte> bytes,
                                  size_t &offset);
  std::vector<u64> code;
  std::vector<u32> pixel_format_queries;
  std::map<u32, Shader::TextureType> types;
  std::map<u32, Shader::TexturePixelFormat> formats;
  std::map<u64, u32> cbufs;
  std::map<u64, Shader::ReplaceConstant> replacements;
  u32 lowest = 0, highest = 0, local_size = 0, texture_bound = 0, viewport = 0;
  u32 shared_size = 0;
  std::array<u32, 3> workgroup{};
};
struct CompiledPair {
  std::vector<u32> vertex, fragment;
  std::string resource_plan;
};
CompiledPair TranslatePair(std::vector<Snapshot> &snapshots);
} // namespace native_shaders
