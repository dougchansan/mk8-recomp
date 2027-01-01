// SPDX-License-Identifier: GPL-3.0-or-later
#include "native_shaders.h"
#include "shader_recompiler/backend/spirv/emit_spirv.h"
#include "shader_recompiler/frontend/maxwell/translate_program.h"
#include "shader_recompiler/host_translate_info.h"
#include <bit>
#include <cstring>
#include <limits>
#include <sstream>
#include <stdexcept>
namespace native_shaders {
namespace {
struct Reader {
  std::span<const std::byte> data;
  size_t at = 0;
  void Bytes(void *out, size_t size) {
    if (size > data.size() - at)
      throw std::runtime_error("Truncated snapshot cache");
    std::memcpy(out, data.data() + at, size);
    at += size;
  }
  template <class T> T Read() {
    T result;
    Bytes(&result, sizeof(result));
    return result;
  }
  void Count(u64 count, size_t size) {
    if (count > 65536 || count > (data.size() - at) / size)
      throw std::runtime_error("Snapshot metadata count out of bounds");
  }
};
template <class M>
auto Required(M &map, typename M::key_type key, const char *operation) {
  auto i = map.find(key);
  if (i == map.end())
    throw std::runtime_error(std::string(operation) +
                             " missing shader metadata key " +
                             std::to_string(key));
  return i->second;
}
u64 Key(u32 index, u32 offset) { return (u64(index) << 32) | offset; }
} // namespace
Snapshot Snapshot::FromNativeInput(const NativeInput &input) {
  static_assert(sizeof(Shader::ProgramHeader) == 80);
  if constexpr (std::endian::native != std::endian::little)
    throw std::runtime_error("Native shader input requires little-endian host");
  auto required = [](bool present, const char *field) {
    if (!present)
      throw std::runtime_error(std::string("Native shader input missing ") +
                               field);
  };
  required(input.stage.has_value(), "stage");
  required(input.start_address.has_value(), "start_address");
  required(input.local_memory_size.has_value(), "local_memory_size");
  required(input.viewport_transform.has_value(), "viewport_transform");
  required(input.texture_bound_bank.has_value(), "texture_bound_bank");
  required(input.proprietary_driver.has_value(), "proprietary_driver");
  Shader::Stage shader_stage;
  switch (*input.stage) {
  case NativeStage::VertexB:
    shader_stage = Shader::Stage::VertexB;
    break;
  case NativeStage::Fragment:
    shader_stage = Shader::Stage::Fragment;
    break;
  default:
    throw std::runtime_error("Unsupported native shader stage");
  }
  const auto start = *input.start_address;
  const auto size = input.source.size();
  if (size < 88 || size > 0x100008 || size % 8 || start % 8 ||
      start > UINT32_MAX || size - 8 > UINT32_MAX - start)
    throw std::runtime_error("Invalid native shader source extent/address");
  if (*input.local_memory_size > UINT32_MAX || *input.viewport_transform > 1 ||
      *input.texture_bound_bank >= Shader::Info::MAX_CBUFS ||
      *input.proprietary_driver != (*input.texture_bound_bank == 2))
    throw std::runtime_error(
        "Invalid native shader local/viewport/bank/driver metadata");
  constexpr size_t cap = 65536;
  if (input.cbuf_words.size() > cap || input.textures.size() > cap ||
      input.replacements.size() > cap ||
      input.cbuf_words.size() + input.textures.size() +
              input.replacements.size() >
          cap)
    throw std::runtime_error("Native shader metadata count exceeds 65536");
  auto cbuf_key = [](u64 bank, u64 offset) {
    if (bank >= Shader::Info::MAX_CBUFS || offset % 4 || offset > 65536 - 4)
      throw std::runtime_error(
          "Invalid native cbuf bank/offset: " + std::to_string(bank) + ":" +
          std::to_string(offset));
    return Key(static_cast<u32>(bank), static_cast<u32>(offset));
  };
  auto format = [](NativePixelFormat value) {
    using F = Shader::TexturePixelFormat;
    switch (value) {
    case NativePixelFormat::RGBA8Unorm:
      return F::A8B8G8R8_UNORM;
    case NativePixelFormat::RGBA8Snorm:
      return F::A8B8G8R8_SNORM;
    case NativePixelFormat::RGBA8Sint:
      return F::A8B8G8R8_SINT;
    case NativePixelFormat::RGBA8Uint:
      return F::A8B8G8R8_UINT;
    case NativePixelFormat::BGRA8Unorm:
      return F::B8G8R8A8_UNORM;
    case NativePixelFormat::R32Float:
      return F::R32_FLOAT;
    case NativePixelFormat::R32Sint:
      return F::R32_SINT;
    case NativePixelFormat::R32Uint:
      return F::R32_UINT;
    case NativePixelFormat::RGBA32Float:
      return F::R32G32B32A32_FLOAT;
    case NativePixelFormat::RGBA32Sint:
      return F::R32G32B32A32_SINT;
    case NativePixelFormat::RGBA32Uint:
      return F::R32G32B32A32_UINT;
    default:
      throw std::runtime_error("Unsupported native semantic pixel format");
    }
  };
  // Complete bounded preflight precedes all owned storage allocation/copies.
  for (const auto &word : input.cbuf_words)
    (void)cbuf_key(word.bank, word.offset);
  for (const auto &entry : input.replacements) {
    (void)cbuf_key(entry.bank, entry.offset);
    if (static_cast<u32>(entry.value) > 2)
      throw std::runtime_error("Invalid native replacement enum");
  }
  for (const auto &texture : input.textures) {
    if (texture.handle > UINT32_MAX ||
        static_cast<u32>(texture.type) >= Shader::NUM_TEXTURE_TYPES)
      throw std::runtime_error("Invalid native texture handle/type");
    if (texture.format)
      (void)format(*texture.format);
  }
  Shader::ProgramHeader header;
  std::memcpy(&header, input.source.data(), sizeof(header));
  if (header.common0.shader_type != static_cast<u32>(shader_stage) + 1)
    throw std::runtime_error("Native SPH stage differs from named stage");
  Snapshot out;
  out.stage = shader_stage;
  out.start_address = static_cast<u32>(start);
  out.lowest = out.start_address;
  out.highest = static_cast<u32>(start + size - 8);
  out.local_size = static_cast<u32>(*input.local_memory_size);
  out.viewport = *input.viewport_transform;
  out.texture_bound = *input.texture_bound_bank;
  out.is_proprietary_driver = *input.proprietary_driver;
  out.sph = header;
  for (const auto &word : input.cbuf_words)
    if (!out.cbufs.emplace(cbuf_key(word.bank, word.offset), word.value).second)
      throw std::runtime_error("Duplicate native cbuf bank/offset");
  for (const auto &entry : input.replacements)
    if (!out.replacements
             .emplace(cbuf_key(entry.bank, entry.offset), entry.value)
             .second)
      throw std::runtime_error("Duplicate native replacement bank/offset");
  for (const auto &texture : input.textures) {
    const auto handle = static_cast<u32>(texture.handle);
    if (!out.types.emplace(handle, texture.type).second)
      throw std::runtime_error("Duplicate native texture handle");
    if (texture.format)
      out.formats.emplace(handle, format(*texture.format));
  }
  out.code.resize(size / 8);
  std::memcpy(out.code.data(), input.source.data(), size);
  return out;
}
std::vector<Snapshot>
Snapshot::ReadFirstPair(std::span<const std::byte> bytes) {
  static_assert(sizeof(Shader::ProgramHeader) == 80);
  if (bytes.size() > 64 * 1024 * 1024)
    throw std::runtime_error("Snapshot cache exceeds 64MiB");
  Reader r{bytes};
  char magic[8];
  r.Bytes(magic, 8);
  if (std::memcmp(magic, "yuzucach", 8) || r.Read<u32>() != 18)
    throw std::runtime_error(
        "Unsupported shader cache magic/version (requires18)");
  if (r.Read<u32>() != 2)
    throw std::runtime_error(
        "First pipeline must contain exactly vertexB+fragment environments");
  std::vector<Snapshot> out;
  for (unsigned i = 0; i < 2; ++i) {
    auto snapshot = ReadEnvironment(bytes, r.at);
    if (snapshot.ShaderStage() !=
        (i == 0 ? Shader::Stage::VertexB : Shader::Stage::Fragment))
      throw std::runtime_error("First pair stage mismatch");
    out.push_back(std::move(snapshot));
  }
  return out;
}
Snapshot Snapshot::ReadEnvironment(std::span<const std::byte> bytes,
                                   size_t &offset) {
  Reader r{bytes, offset};
  Snapshot s;
  const auto size = r.Read<u64>(), nt = r.Read<u64>(), nf = r.Read<u64>(),
             nc = r.Read<u64>(), nr = r.Read<u64>();
  s.local_size = r.Read<u32>();
  s.texture_bound = r.Read<u32>();
  s.start_address = r.Read<u32>();
  s.lowest = r.Read<u32>();
  s.highest = r.Read<u32>();
  s.viewport = r.Read<u32>();
  s.stage = r.Read<Shader::Stage>();
  if (size < (s.stage == Shader::Stage::Compute ? 8 : 80) || size > 0x100008 ||
      size % 8 || s.highest < s.lowest || s.lowest != s.start_address ||
      size != u64(s.highest) - s.lowest + 8 ||
      s.start_address > UINT32_MAX - 80)
    throw std::runtime_error("Invalid graphics shader snapshot range/stage");
  s.code.resize(size / 8);
  r.Bytes(s.code.data(), size);
  r.Count(nt, 8);
  for (u64 j = 0; j < nt; ++j) {
    auto key = r.Read<u32>();
    auto value = r.Read<u32>();
    if (value >= Shader::NUM_TEXTURE_TYPES ||
        !s.types.emplace(key, static_cast<Shader::TextureType>(value)).second)
      throw std::runtime_error("Invalid/duplicate texture type");
  }
  r.Count(nf, 8);
  for (u64 j = 0; j < nf; ++j) {
    auto key = r.Read<u32>();
    auto value = r.Read<u32>();
    if (value > 111u /* version18 Surface::PixelFormat serialized maximum, not
                        the older shader enum */
        ||
        !s.formats.emplace(key, static_cast<Shader::TexturePixelFormat>(value))
             .second)
      throw std::runtime_error("Invalid/duplicate texture format");
  }
  r.Count(nc, 12);
  for (u64 j = 0; j < nc; ++j) {
    auto key = r.Read<u64>();
    auto value = r.Read<u32>();
    if (!s.cbufs.emplace(key, value).second)
      throw std::runtime_error("Duplicate cbuf metadata");
  }
  r.Count(nr, 12);
  for (u64 j = 0; j < nr; ++j) {
    auto key = r.Read<u64>();
    auto value = r.Read<u32>();
    if (value > 2 ||
        !s.replacements
             .emplace(key, static_cast<Shader::ReplaceConstant>(value))
             .second)
      throw std::runtime_error("Invalid cbuf replacement");
  }
  if (static_cast<u32>(s.stage) > 6)
    throw std::runtime_error("Invalid shader stage");
  if (s.stage == Shader::Stage::Compute) {
    for (auto &dim : s.workgroup)
      dim = r.Read<u32>();
    s.shared_size = r.Read<u32>();
    if (!s.workgroup[0] || !s.workgroup[1] || !s.workgroup[2])
      throw std::runtime_error("Missing compute workgroup metadata");
  } else {
    r.Bytes(&s.sph, sizeof(s.sph));
    if (s.stage == Shader::Stage::Geometry)
      r.Bytes(s.gp_passthrough_mask.data(), sizeof(s.gp_passthrough_mask));
  }
  if (s.stage != Shader::Stage::Compute &&
      std::memcmp(&s.sph, s.code.data(), sizeof(s.sph)))
    throw std::runtime_error("Snapshot SPH metadata differs from code header");
  s.is_proprietary_driver = s.texture_bound == 2;
  offset = r.at;
  return s;
}
u64 Snapshot::ReadInstruction(u32 address) {
  if (address < lowest || address > highest || (address - lowest) % 8)
    throw std::runtime_error("Shader instruction read out of bounds/alignment");
  return code[(address - lowest) / 8];
}
u32 Snapshot::ReadCbufValue(u32 index, u32 offset) {
  return Required(cbufs, Key(index, offset), "ReadCbufValue(bank<<32|offset)");
}
Shader::TextureType Snapshot::ReadTextureType(u32 h) {
  return Required(types, h, "ReadTextureType(handle)");
}
Shader::TexturePixelFormat Snapshot::ReadTexturePixelFormat(u32 h) {
  auto value = Required(formats, h, "ReadTexturePixelFormat(handle)");
  if (pixel_format_queries.size() >= 65536)
    throw std::runtime_error("Pixel format query cap");
  pixel_format_queries.push_back(static_cast<u32>(value));
  if (static_cast<u32>(value) >= 95)
    throw std::runtime_error(
        "Unsupported shifted Surface pixel-format ordinal at shader boundary");
  return value;
}
bool Snapshot::IsTexturePixelFormatInteger(u32 h) {
  using F = Shader::TexturePixelFormat;
  switch (ReadTexturePixelFormat(h)) {
  case F::A8B8G8R8_SINT:
  case F::A8B8G8R8_UINT:
  case F::A2B10G10R10_UINT:
  case F::R8_SINT:
  case F::R8_UINT:
  case F::R16G16B16A16_SINT:
  case F::R16G16B16A16_UINT:
  case F::R32G32B32A32_UINT:
  case F::R32G32B32A32_SINT:
  case F::R32G32_SINT:
  case F::R16_UINT:
  case F::R16_SINT:
  case F::R16G16_UINT:
  case F::R16G16_SINT:
  case F::R8G8_SINT:
  case F::R8G8_UINT:
  case F::R32G32_UINT:
  case F::R32_UINT:
  case F::R32_SINT:
    return true;
  default:
    return false;
  }
}
std::array<u32, 3> Snapshot::WorkgroupSize() const {
  if (stage != Shader::Stage::Compute)
    throw std::runtime_error(
        "Compute metadata unavailable in graphics snapshot");
  return workgroup;
}
std::optional<Shader::ReplaceConstant>
Snapshot::GetReplaceConstBuffer(u32 bank, u32 offset) {
  auto i = replacements.find(Key(bank, offset));
  return i == replacements.end() ? std::nullopt : std::optional(i->second);
}
CompiledPair TranslatePair(std::vector<Snapshot> &snapshots) {
  if (snapshots.size() != 2 ||
      snapshots[0].ShaderStage() != Shader::Stage::VertexB ||
      snapshots[1].ShaderStage() != Shader::Stage::Fragment)
    throw std::runtime_error("Requires checked vertexB/fragment pair");
  Shader::ObjectPool<Shader::IR::Inst> inst;
  Shader::ObjectPool<Shader::IR::Block> blocks;
  Shader::ObjectPool<Shader::Maxwell::Flow::Block> flow;
  Shader::HostTranslateInfo host{};
  host.ApplyDescriptorLimitPolicy();
  Shader::Profile profile{};
  profile.unified_descriptor_binding = true;
  profile.need_fastmath_off = true;
  Shader::Backend::Bindings bindings{};
  CompiledPair out;
  Shader::VaryingState previous;
  previous.mask.set();
  std::map<Shader::IR::Attribute, Shader::IR::Attribute> previous_legacy;
  std::ostringstream plan;
  plan << "{\"profile\":\"conservative SPIRV1.0; float attributes/outputs; "
          "triangle topology\",\"stages\":[";
  for (size_t i = 0; i < 2; ++i) {
    auto &env = snapshots[i];
    Shader::Maxwell::Flow::CFG cfg(env, flow, env.StartAddress() + 80, false);
    auto program =
        Shader::Maxwell::TranslateProgram(inst, blocks, env, cfg, host);
    Shader::RuntimeInfo runtime{};
    runtime.input_topology = Shader::InputTopology::Triangles;
    runtime.generic_input_types.fill(Shader::AttributeType::Float);
    runtime.color_output_types.fill(Shader::AttributeType::Float);
    runtime.previous_stage_stores = previous;
    runtime.previous_stage_legacy_stores_mapping = previous_legacy;
    Shader::Maxwell::ConvertLegacyToGeneric(program, runtime);
    auto binding_begin = bindings.unified;
    auto code =
        Shader::Backend::SPIRV::EmitSPIRV(profile, runtime, program, bindings);
    if (code.size() < 5 || code[0] != 0x07230203)
      throw std::runtime_error("Invalid SPIRV module header");

    if (!program.info.texture_buffer_descriptors.empty() ||
        !program.info.image_buffer_descriptors.empty() ||
        !program.info.image_descriptors.empty())
      throw std::runtime_error(
          "Resource plan for texel/image buffers not implemented");
    if (i)
      plan << ',';
    plan << "{\"stage\":\"" << (i ? "fragment" : "vertex")
         << "\",\"code_bytes\":" << env.CodeBytes()
         << ",\"cbuf_metadata_words\":" << env.CbufWords()
         << ",\"texture_metadata\":" << env.TextureMetadata()
         << ",\"spirv_words\":" << code.size()
         << ",\"binding_begin\":" << binding_begin << ",\"bindings\":[";
    bool comma = false;
    u32 planned_binding = binding_begin;
    for (const auto &cb : program.info.constant_buffer_descriptors) {
      if (comma)
        plan << ',';
      comma = true;
      plan << "{\"kind\":\"uniform_buffer\",\"binding\":" << planned_binding++
           << ",\"guest_cbuf\":" << cb.index << ",\"count\":" << cb.count
           << '}';
    }
    for (const auto &sb : program.info.storage_buffers_descriptors) {
      if (comma)
        plan << ',';
      comma = true;
      plan << "{\"kind\":\"storage_buffer\",\"binding\":" << planned_binding++
           << ",\"guest_cbuf\":" << sb.cbuf_index
           << ",\"guest_offset\":" << sb.cbuf_offset
           << ",\"count\":" << sb.count << '}';
    }
    for (const auto &t : program.info.texture_descriptors) {
      if (comma)
        plan << ',';
      comma = true;
      plan << "{\"kind\":\"combined_image_sampler\",\"binding\":"
           << planned_binding++ << ",\"guest_cbuf\":" << t.cbuf_index
           << ",\"guest_offset\":" << t.cbuf_offset << ",\"count\":" << t.count
           << ",\"texture_type\":" << static_cast<u32>(t.type)
           << ",\"is_depth\":" << (t.is_depth ? "true" : "false") << '}';
    }
    if (planned_binding != bindings.unified)
      throw std::runtime_error("Resource plan binding count mismatch");
    plan << "],\"input_attribute_mask\":\""
         << program.info.loads.mask.to_string()
         << "\",\"output_attribute_mask\":\""
         << program.info.stores.mask.to_string() << "\"}";
    previous = program.info.stores;
    previous_legacy = program.info.legacy_stores_mapping;
    if (i)
      out.fragment = std::move(code);
    else
      out.vertex = std::move(code);
  }
  plan << "],\"unified_binding_end\":" << bindings.unified
       << ",\"execution_validated\":false}";
  out.resource_plan = plan.str();
  return out;
}
} // namespace native_shaders
