// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <wmcodecdsp.h>
#include <codecapi.h>
#include <wrl/client.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <span>
#include <stdexcept>
#include <string>
#include <limits>
namespace native_video {
using Microsoft::WRL::ComPtr;
inline void require(HRESULT hr,const char* op){if(FAILED(hr))throw std::runtime_error(std::string(op)+" HRESULT="+std::to_string(uint32_t(hr)));}
struct Frame {uint32_t width=0,height=0;int64_t timestamp=0;std::vector<uint8_t> nv12;};
// Calls are serialized by the owner, on threads initialized for COM/MF.
class AvcDecoder {
 ComPtr<IMFTransform> transform_;uint32_t width_,height_;LONG stride_=0;bool draining_=false;
 void output_type(){
  for(DWORD n=0;n<64;++n){ComPtr<IMFMediaType> type;HRESULT hr=transform_->GetOutputAvailableType(0,n,&type);if(hr==MF_E_NO_MORE_TYPES)break;require(hr,"GetOutputAvailableType");GUID subtype{};require(type->GetGUID(MF_MT_SUBTYPE,&subtype),"Output subtype");if(subtype!=MFVideoFormat_NV12)continue;
   UINT32 w=0,h=0;require(MFGetAttributeSize(type.Get(),MF_MT_FRAME_SIZE,&w,&h),"Output dimensions");if(w!=width_||h!=height_)throw std::runtime_error("Unexpected decoder dimensions");
   require(transform_->SetOutputType(0,type.Get(),0),"SetOutputType");UINT32 stride=0;
   if(SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE,&stride)))stride_=LONG(stride);else require(MFGetStrideForBitmapInfoHeader(MFVideoFormat_NV12.Data1,LONG(w),&stride_),"NV12 stride");
   if(stride_<LONG(w)||stride_>32768)throw std::runtime_error("Unsupported NV12 stride");return;
  }throw std::runtime_error("Native decoder offers no compatible NV12 output");
 }
 std::vector<Frame> receive(){
  std::vector<Frame> frames;
  for(unsigned attempt=0;attempt<64;++attempt){
   MFT_OUTPUT_STREAM_INFO info{};require(transform_->GetOutputStreamInfo(0,&info),"GetOutputStreamInfo");
   MFT_OUTPUT_DATA_BUFFER output{};ComPtr<IMFSample> allocated;ComPtr<IMFMediaBuffer> memory;
   if(!(info.dwFlags&MFT_OUTPUT_STREAM_PROVIDES_SAMPLES)){
    const uint64_t minimum=uint64_t(stride_)*height_*3/2;const uint64_t size=info.cbSize>minimum?info.cbSize:minimum;if(!size||size>64*1024*1024)throw std::runtime_error("Decoder output extent");
    require(MFCreateSample(&allocated),"MFCreateSample output");require(MFCreateAlignedMemoryBuffer(DWORD(size),info.cbAlignment?info.cbAlignment-1:0,&memory),"MFCreateAlignedMemoryBuffer");require(allocated->AddBuffer(memory.Get()),"AddBuffer output");output.pSample=allocated.Get();
   }
   DWORD status=0;HRESULT hr=transform_->ProcessOutput(0,1,&output,&status);if(output.pEvents)output.pEvents->Release();
   ComPtr<IMFSample> provided;if(output.pSample&&output.pSample!=allocated.Get())provided.Attach(output.pSample);
   if(hr==MF_E_TRANSFORM_NEED_MORE_INPUT)return frames;
   if(hr==MF_E_TRANSFORM_STREAM_CHANGE){output_type();continue;}require(hr,"ProcessOutput");
   if(!output.pSample)throw std::runtime_error("Decoder returned no sample");
   Frame frame;frame.width=width_;frame.height=height_;require(output.pSample->GetSampleTime(&frame.timestamp),"Decoded sample timestamp");ComPtr<IMFMediaBuffer> buffer;require(output.pSample->ConvertToContiguousBuffer(&buffer),"Contiguous decoder output");
   BYTE* bytes=nullptr;DWORD capacity=0,size=0;require(buffer->Lock(&bytes,&capacity,&size),"Lock decoder output");
   const uint64_t minimum=uint64_t(stride_)*height_*3/2;
   try{
    if(size<minimum)throw std::runtime_error("Truncated decoder output");frame.nv12.resize(uint64_t(width_)*height_*3/2);
    for(uint32_t y=0;y<height_;++y)std::memcpy(frame.nv12.data()+uint64_t(y)*width_,bytes+uint64_t(y)*stride_,width_);
    for(uint32_t y=0;y<height_/2;++y)std::memcpy(frame.nv12.data()+uint64_t(width_)*height_+uint64_t(y)*width_,bytes+uint64_t(stride_)*height_+uint64_t(y)*stride_,width_);
   }catch(...){buffer->Unlock();throw;}require(buffer->Unlock(),"Unlock decoder output");frames.push_back(std::move(frame));
  }throw std::runtime_error("Decoder output did not quiesce");
 }
 public:
 AvcDecoder(uint32_t width,uint32_t height):width_(width),height_(height){
  if(!width||!height||(width&1)||(height&1)||width>4096||height>4096)throw std::invalid_argument("AVC dimensions");
  require(CoCreateInstance(CLSID_CMSH264DecoderMFT,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&transform_)),"Create native H264 decoder");
  ComPtr<IMFAttributes> attributes;require(transform_->GetAttributes(&attributes),"Decoder attributes");require(attributes->SetUINT32(CODECAPI_AVLowLatencyMode,TRUE),"Interactive decoder latency");
  ComPtr<IMFMediaType> input;require(MFCreateMediaType(&input),"Input type");require(input->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video),"Input video");require(input->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_H264),"Input H264");require(MFSetAttributeSize(input.Get(),MF_MT_FRAME_SIZE,width,height),"Input dimensions");require(transform_->SetInputType(0,input.Get(),0),"SetInputType");output_type();require(transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING,0),"Begin streaming");require(transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM,0),"Start stream");
 }
 std::vector<Frame> push(std::span<const uint8_t> bytes,int64_t timestamp){
  if(draining_||bytes.empty()||bytes.size()>16*1024*1024)throw std::invalid_argument("Compressed AVC extent/state");ComPtr<IMFSample> sample;ComPtr<IMFMediaBuffer> buffer;require(MFCreateSample(&sample),"Input sample");require(MFCreateMemoryBuffer(DWORD(bytes.size()),&buffer),"Input buffer");BYTE* data=nullptr;DWORD capacity=0,length=0;require(buffer->Lock(&data,&capacity,&length),"Lock input");std::memcpy(data,bytes.data(),bytes.size());require(buffer->Unlock(),"Unlock input");require(buffer->SetCurrentLength(DWORD(bytes.size())),"Input length");require(sample->AddBuffer(buffer.Get()),"Input sample buffer");require(sample->SetSampleTime(timestamp),"Input timestamp");
  std::vector<Frame> before;HRESULT hr=transform_->ProcessInput(0,sample.Get(),0);if(hr==MF_E_NOTACCEPTING){before=receive();hr=transform_->ProcessInput(0,sample.Get(),0);}require(hr,"ProcessInput");auto after=receive();for(auto& frame:after)before.push_back(std::move(frame));return before;
 }
 std::vector<Frame> drain(){if(!draining_){require(transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM,0),"End stream");require(transform_->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN,0),"Drain stream");draining_=true;}return receive();}
};
}
