// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <vector>
#include <span>
#include <stdexcept>
#include <array>
namespace native_video {
struct AvcInfo {uint32_t profile=0,width=0,height=0,range=0,matrix=2,par_width=1,par_height=1,crop=0,left=0,crop_width=0,top=0,crop_height=0;};
class AvcBits {
 std::vector<uint8_t> bytes_;size_t position_=0;
 public:
 explicit AvcBits(std::span<const uint8_t> nal){unsigned zeros=0;for(auto byte:nal){if(zeros>=2&&byte==3){zeros=0;continue;}bytes_.push_back(byte);zeros=byte==0?zeros+1:0;}}
 uint32_t bits(unsigned count){if(count>32||position_+count>bytes_.size()*8)throw std::invalid_argument("Truncated AVC parameter set");uint32_t value=0;for(unsigned n=0;n<count;++n){value=(value<<1)|((bytes_[position_/8]>>(7-position_%8))&1);++position_;}return value;}
 uint32_t ue(){unsigned zeros=0;while(!bits(1)){if(++zeros>30)throw std::invalid_argument("AVC Golomb extent");}return ((1u<<zeros)-1)+bits(zeros);}
 int32_t se(){const auto n=ue();return n&1?int32_t((n+1)/2):-int32_t(n/2);}
};
inline AvcInfo avc_info(std::span<const uint8_t> nal){
 if(nal.empty()||(nal[0]&31)!=7)throw std::invalid_argument("AVC SPS required");AvcBits b(nal.subspan(1));AvcInfo info;info.profile=b.bits(8);b.bits(8);b.bits(8);if(b.ue()>31)throw std::invalid_argument("AVC SPS id");
 if(info.profile!=66&&info.profile!=77&&info.profile!=88)throw std::invalid_argument("Native AVC SPS profile not yet admitted");
 if(b.ue()>12)throw std::invalid_argument("AVC frame number width");const auto order=b.ue();if(order==0){if(b.ue()>12)throw std::invalid_argument("AVC POC width");}else if(order==1){b.bits(1);b.se();b.se();const auto count=b.ue();if(count>255)throw std::invalid_argument("AVC POC cycle");for(uint32_t n=0;n<count;++n)b.se();}else if(order!=2)throw std::invalid_argument("AVC POC type");
 if(b.ue()>16)throw std::invalid_argument("AVC reference count");b.bits(1);const uint64_t columns=uint64_t(b.ue())+1,rows=uint64_t(b.ue())+1;const auto progressive=b.bits(1);if(!progressive)b.bits(1);b.bits(1);const auto crop=b.bits(1);uint64_t left=0,right=0,top=0,bottom=0;if(crop){left=b.ue();right=b.ue();top=b.ue();bottom=b.ue();}
 const uint64_t width=columns*16,height=rows*16*(2-progressive);left*=2;right*=2;top*=2*(2-progressive);bottom*=2*(2-progressive);
 if(width>4096||height>4096||left+right>=width||top+bottom>=height)throw std::invalid_argument("AVC dimensions/crop");info.width=uint32_t(width);info.height=uint32_t(height);info.crop=crop;info.left=uint32_t(left);info.top=uint32_t(top);info.crop_width=uint32_t(width-left-right);info.crop_height=uint32_t(height-top-bottom);
 if(b.bits(1)){
  if(b.bits(1)){const auto aspect=b.bits(8);if(aspect==255){info.par_width=b.bits(16);info.par_height=b.bits(16);if(!info.par_width||!info.par_height)throw std::invalid_argument("AVC pixel aspect");}else{constexpr std::array<std::array<uint32_t,2>,17> ratios={{{1,1},{1,1},{12,11},{10,11},{16,11},{40,33},{24,11},{20,11},{32,11},{80,33},{18,11},{15,11},{64,33},{160,99},{4,3},{3,2},{2,1}}};if(aspect>=ratios.size())throw std::invalid_argument("AVC aspect id");info.par_width=ratios[aspect][0];info.par_height=ratios[aspect][1];}}
  if(b.bits(1))b.bits(1);if(b.bits(1)){b.bits(3);info.range=b.bits(1);if(b.bits(1)){b.bits(8);b.bits(8);info.matrix=b.bits(8);}}
 }
 return info;
}
inline std::vector<std::span<const uint8_t>> avc_nals(std::span<const uint8_t> bytes){
 auto prefix=[&](size_t at)->size_t{if(at+3<=bytes.size()&&bytes[at]==0&&bytes[at+1]==0){if(bytes[at+2]==1)return 3;if(at+4<=bytes.size()&&bytes[at+2]==0&&bytes[at+3]==1)return 4;}return 0;};
 std::vector<std::span<const uint8_t>> result;size_t start=0;while(start<bytes.size()&&!prefix(start))++start;if(start==bytes.size()){if(!bytes.empty())result.push_back(bytes);return result;}
 while(start<bytes.size()){const auto length=prefix(start);const auto first=start+length;size_t end=first;while(end<bytes.size()&&!prefix(end))++end;if(end>first)result.push_back(bytes.subspan(first,end-first));start=end;}return result;
}
}
