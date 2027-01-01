// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
namespace nx {
inline uint32_t sdk53_audio_u32_getter_offset(uint32_t instruction,uint32_t ret){if((instruction&0xffc003ffu)!=0xb9400000u||ret!=0xd65f03c0u)throw std::invalid_argument("unsupported audio getter code");return ((instruction>>10)&0xfff)*4;}
inline uint32_t sdk53_audio_system_offset(uint32_t instruction){if((instruction&0xffc003ffu)!=0x91000013u)throw std::invalid_argument("unsupported audio render-system code");return (instruction>>10)&0xfff;}
struct Sdk53AudioCommand {uint16_t size,id;bool enabled;};
inline Sdk53AudioCommand sdk53_audio_command(std::span<const uint8_t> bytes){if(bytes.size()<0x14)throw std::invalid_argument("audio command header truncated");uint32_t magic;uint16_t size,id;std::memcpy(&magic,bytes.data(),4);std::memcpy(&size,bytes.data()+4,2);std::memcpy(&id,bytes.data()+6,2);if(magic!=0xcafebabe||size<0x14||size>bytes.size())throw std::invalid_argument("audio command range/magic");return {size,id,bytes[0x10]!=0};}
}
