// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
namespace nx::nvn {
struct Texture;
bool native_volume_ready_for_sample(const Texture&);
inline bool native_volume_sampler_shape(uint32_t dim,bool arrayed,bool depth,bool multisampled){return dim==2&&!arrayed&&!depth&&!multisampled;}
struct NativeVolumeExtent {uint32_t width,height,depth,levels,format,samples;};
struct NativeVolumeWrite {uint32_t level,x,y,z,width,height,depth;uint64_t bytes;};
// 8x8 packed RGB11F occupies one XY GOB per slice. Its z offset is
// z*512 for every legal block depth, so no unrecorded depth-layout choice is needed.
inline bool native_small_r11_volume(const NativeVolumeExtent& image,uint32_t flags,uint32_t stride,uint32_t block_height,uint64_t storage){
 return image.width==8&&image.height==8&&image.depth==8&&image.levels==1&&image.format==0x3f&&image.samples<=1&&!(flags&8)&&stride==0&&(block_height==0||block_height==1)&&storage>=4096;
}

inline bool native_volume_full_write(const NativeVolumeExtent& image,const NativeVolumeWrite& write) {
    if(!image.width||!image.height||!image.depth||image.levels!=1||image.format!=0x25||image.samples>1)return false;
    const uint64_t plane=uint64_t(image.width)*image.height;
    if(plane>(64ull<<20)/image.depth)return false;
    return !write.level&&!write.x&&!write.y&&!write.z&&write.width==image.width&&write.height==image.height&&write.depth==image.depth&&write.bytes==plane*image.depth*4;
}
}
