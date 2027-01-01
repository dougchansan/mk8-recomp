// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>
namespace nx::nvn {
// SDK53 TextureInitialize clears0xb0 bytes, stores device at8 and address at0x80.
struct Sdk53TextureWire {uint64_t device{},gpu{},pool{},offset{},stride{};std::array<uint32_t,13> fields{};uint32_t aspect{};};
inline std::array<uint8_t,0xb0> sdk53_texture_wire(const Sdk53TextureWire& value){
 if(!value.device||value.aspect>3)throw std::invalid_argument("SDK53 texture wire identity/aspect");
 std::array<uint8_t,0xb0> bytes{};auto put=[&](size_t offset,auto data){std::memcpy(bytes.data()+offset,&data,sizeof data);};
 put(8,value.device);put(0x10,value.pool);put(0x18,value.offset);put(0x60,value.stride);put(0x80,value.gpu);
 for(size_t i=0;i<value.fields.size();++i)put(0x20+i*4,value.fields[i]);put(0x54,value.aspect);return bytes;
}
}
