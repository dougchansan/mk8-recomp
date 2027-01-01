// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifdef _WIN32
#include "native_mf_avc.h"
#include "nvn/native_guest_span.h"
#include <mfreadwrite.h>
#include <filesystem>
#include <set>
#include <cstdlib>
namespace codec_probe {
using namespace native_video;
static std::vector<uint8_t> annex_b(std::span<const uint8_t> bytes){
 if(bytes.size()>=4&&bytes[0]==0&&bytes[1]==0&&(bytes[2]==1||(bytes[2]==0&&bytes[3]==1)))return {bytes.begin(),bytes.end()};
 std::vector<uint8_t> result;size_t offset=0;while(offset<bytes.size()){if(bytes.size()-offset<4)throw std::runtime_error("Truncated AVC length");uint32_t length=0;for(unsigned n=0;n<4;++n)length=(length<<8)|bytes[offset++];if(!length||length>bytes.size()-offset)throw std::runtime_error("Invalid AVC length");result.insert(result.end(),{0,0,0,1});result.insert(result.end(),bytes.begin()+offset,bytes.begin()+offset+length);offset+=length;}return result;
}
static std::vector<uint8_t> sequence(IMFMediaType* type){
 UINT32 length=0;if(FAILED(type->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER,&length)))return {};if(length>1024*1024)throw std::runtime_error("Header extent");std::vector<uint8_t> bytes(length);require(type->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER,bytes.data(),length,&length),"Sequence header");if(bytes.empty()||bytes[0]!=1)return annex_b(bytes);
 if(bytes.size()<7||(bytes[4]&3)!=3)throw std::runtime_error("Unsupported AVC configuration");size_t offset=6;std::vector<uint8_t> result;
 auto group=[&](unsigned count){for(unsigned n=0;n<count;++n){if(bytes.size()-offset<2)throw std::runtime_error("Truncated parameter length");const size_t size=(size_t(bytes[offset])<<8)|bytes[offset+1];offset+=2;if(!size||size>bytes.size()-offset)throw std::runtime_error("Truncated parameter");result.insert(result.end(),{0,0,0,1});result.insert(result.end(),bytes.begin()+offset,bytes.begin()+offset+size);offset+=size;}};
 group(bytes[5]&31);if(offset>=bytes.size())throw std::runtime_error("Missing PPS count");group(bytes[offset++]);return result;
}
static uint64_t hash(const std::vector<uint8_t>& bytes){uint64_t value=14695981039346656037ull;for(auto byte:bytes){value^=byte;value*=1099511628211ull;}return value;}

inline int run(const char* path,uint64_t expected_first){
 require(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"Codec probe COM");require(MFStartup(MF_VERSION),"Codec probe MFStartup");
 unsigned checks=0;auto check=[&](bool valid){++checks;if(!valid)throw std::runtime_error("Native AVC bridge probe check");};
 nx::memory_init();check(nx::find_symbol("nnMain")==0);
 auto alloc=[](size_t bytes){const auto address=nx::kernel_alloc(bytes,4096);nx::vm_set(address,bytes,nx::kMemHeap,3);return address;};
 const auto instance_output=alloc(4096),input=alloc(24),position=alloc(8),info=alloc(48),picture=alloc(24),compressed=alloc(16*1024*1024);
 auto call=[&](const char* name,std::initializer_list<uint64_t> arguments){nx::CPU cpu{};unsigned n=0;for(auto value:arguments)cpu.x[n++]=value;const auto fn=nx::hle_lookup(name);check(fn!=nullptr);fn(cpu);return int32_t(cpu.x[0]);};
 check(call("H264SwDecInit",{instance_output,1})==0);const auto instance=nx::ld<uint64_t>(instance_output);check(instance&&nx::nvn::native_guest_span(instance,4096,3));std::memset(reinterpret_cast<void*>(info),0xa5,48);check(call("H264SwDecGetInfo",{instance,info})==-6);check(nx::ld<uint32_t>(info)==0xa5a5a5a5);
 bool released=false;unsigned inputs=0,outputs=0;uint32_t width=0,height=0;std::set<uint32_t> identities;uint64_t first=0,pixels=0;
 try{
  {
   ComPtr<IMFSourceReader> reader;const auto filename=std::filesystem::path(path).wstring();require(MFCreateSourceReaderFromURL(filename.c_str(),nullptr,&reader),"Private compressed source");require(reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS,FALSE),"Deselect streams");require(reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM,TRUE),"Select video");ComPtr<IMFMediaType> request;require(MFCreateMediaType(&request),"Compressed type");require(request->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video),"Video type");require(request->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_H264),"H264 type");require(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,nullptr,request.Get()),"Compressed stream");ComPtr<IMFMediaType> actual;require(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,&actual),"Compressed actual");auto prefix=sequence(actual.Get());
   auto receive=[&](bool eos){for(unsigned n=0;n<64;++n){const auto status=call("H264SwDecNextPicture",{instance,picture,uint64_t(eos)});if(status==0)return;check(status==2);pixels=nx::ld<uint64_t>(picture);const auto id=nx::ld<uint32_t>(picture+8);check(id>=100&&id<100+inputs&&identities.insert(id).second);const size_t luma=size_t(width)*height,size=luma*3/2;check(nx::nvn::native_guest_span(pixels,size,1));const auto* planar=reinterpret_cast<const uint8_t*>(pixels);std::vector<uint8_t> nv12(size);std::memcpy(nv12.data(),planar,luma);for(size_t k=0;k<luma/4;++k){nv12[luma+2*k]=planar[luma+k];nv12[luma+2*k+1]=planar[luma+luma/4+k];}const auto fingerprint=hash(nv12);if(!outputs)first=fingerprint;++outputs;}throw std::runtime_error("Native AVC probe output failed to quiesce");};
   for(unsigned n=0;n<32;++n){DWORD stream=0,flags=0;LONGLONG timestamp=0;ComPtr<IMFSample> sample;require(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM,0,&stream,&flags,&timestamp,&sample),"Read compressed sample");if(flags&MF_SOURCE_READERF_ERROR)throw std::runtime_error("Compressed input error");if(flags&MF_SOURCE_READERF_ENDOFSTREAM)break;if(!sample)continue;ComPtr<IMFMediaBuffer> buffer;require(sample->ConvertToContiguousBuffer(&buffer),"Compressed buffer");BYTE* bytes=nullptr;DWORD capacity=0,length=0;require(buffer->Lock(&bytes,&capacity,&length),"Lock compressed");std::vector<uint8_t> packet;try{packet=annex_b({bytes,length});}catch(...){buffer->Unlock();throw;}require(buffer->Unlock(),"Unlock compressed");if(!inputs){prefix.insert(prefix.end(),packet.begin(),packet.end());packet=std::move(prefix);}check(!packet.empty()&&packet.size()<=16*1024*1024);std::memcpy(reinterpret_cast<void*>(compressed),packet.data(),packet.size());nx::st<uint64_t>(input,compressed);nx::st<uint32_t>(input+8,uint32_t(packet.size()));nx::st<uint32_t>(input+12,100+inputs++);nx::st<uint32_t>(input+16,1);
    auto status=call("H264SwDecDecode",{instance,input,position});if(status==4){check(nx::ld<uint64_t>(position)==compressed);check(call("H264SwDecGetInfo",{instance,info})==0);width=nx::ld<uint32_t>(info+4);height=nx::ld<uint32_t>(info+8);check(width&&height);status=call("H264SwDecDecode",{instance,input,position});}check(status==1);check(nx::ld<uint64_t>(position)==compressed+packet.size());receive(false);
   }
   receive(true);check(inputs==32&&outputs==inputs&&identities.size()==inputs);check(first==expected_first);check(outputs>0&&pixels);
  }
  call("H264SwDecRelease",{instance});released=true;check(!nx::nvn::native_guest_span(instance,4096,1));check(!nx::nvn::native_guest_span(pixels,1,1));check(call("H264SwDecGetInfo",{instance,info})<0);
 }catch(...){if(!released)call("H264SwDecRelease",{instance});throw;}
 MFShutdown();CoUninitialize();std::printf("native_avc_bridge checks=%u inputs=%u outputs=%u dimensions=%ux%u first_fnv=%016llx guest_modules=0 PASS\n",checks,inputs,outputs,width,height,(unsigned long long)first);return 0;
}
}
#endif
