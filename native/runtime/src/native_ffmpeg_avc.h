// SPDX-License-Identifier: GPL-3.0-or-later
// The AVC decoder behind native_avc_bridge.h outside Windows: the system's libavcodec, with the same interface as the
// Media Foundation decoder (native_mf_avc.h). Frames come out at the SPS's macroblock-aligned size (cropping is left
// to the game, as on Windows), as NV12, each with the timestamp of the packet it came from.
#pragma once
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <libavutil/pixfmt.h>
}
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>
namespace native_video {
struct Frame {uint32_t width=0,height=0;int64_t timestamp=0;std::vector<uint8_t> nv12;};
// Calls are serialized by the owner.
class AvcDecoder {
    AVCodecContext* context_=nullptr;AVPacket* packet_=nullptr;AVFrame* frame_=nullptr;uint32_t width_,height_;bool draining_=false;
    static void require(int status,const char* op){
        if(status<0){char text[128]{};av_strerror(status,text,sizeof text);throw std::runtime_error(std::string(op)+": "+text);}
    }
    void receive(std::vector<Frame>& out){
        for(;;){
            const int status=avcodec_receive_frame(context_,frame_);
            if(status==AVERROR(EAGAIN)||status==AVERROR_EOF)return;
            require(status,"avcodec_receive_frame");
            if(uint32_t(frame_->width)!=width_||uint32_t(frame_->height)!=height_){av_frame_unref(frame_);throw std::runtime_error("Unexpected decoder dimensions");}
            if(frame_->format!=AV_PIX_FMT_YUV420P&&frame_->format!=AV_PIX_FMT_YUVJ420P){av_frame_unref(frame_);throw std::runtime_error("Unexpected decoder pixel format");}
            Frame f;f.width=width_;f.height=height_;f.timestamp=frame_->pts!=AV_NOPTS_VALUE?frame_->pts:frame_->best_effort_timestamp;
            f.nv12.resize(uint64_t(width_)*height_*3/2);
            uint8_t* luma=f.nv12.data();
            for(uint32_t y=0;y<height_;++y)std::memcpy(luma+size_t(y)*width_,frame_->data[0]+size_t(y)*frame_->linesize[0],width_);
            uint8_t* chroma=luma+size_t(width_)*height_;
            for(uint32_t y=0;y<height_/2;++y){
                const uint8_t* u=frame_->data[1]+size_t(y)*frame_->linesize[1];const uint8_t* v=frame_->data[2]+size_t(y)*frame_->linesize[2];
                uint8_t* row=chroma+size_t(y)*width_;
                for(uint32_t x=0;x<width_/2;++x){row[2*x]=u[x];row[2*x+1]=v[x];}
            }
            av_frame_unref(frame_);
            out.push_back(std::move(f));
        }
    }
public:
    AvcDecoder(uint32_t width,uint32_t height):width_(width),height_(height){
        if(!width||!height||width>4096||height>4096||width%16||height%16)throw std::invalid_argument("Native AVC dimensions");
        const AVCodec* codec=avcodec_find_decoder(AV_CODEC_ID_H264);if(!codec)throw std::runtime_error("libavcodec has no H.264 decoder");
        context_=avcodec_alloc_context3(codec);packet_=av_packet_alloc();frame_=av_frame_alloc();
        if(!context_||!packet_||!frame_){this->~AvcDecoder();throw std::runtime_error("libavcodec allocation");}
        context_->apply_cropping=0;  // keep the macroblock-aligned picture, as the Media Foundation path does
        context_->thread_count=1;
        context_->flags|=AV_CODEC_FLAG_LOW_DELAY;
        context_->pkt_timebase=AVRational{1,10000000};
        const int status=avcodec_open2(context_,codec,nullptr);
        if(status<0){this->~AvcDecoder();require(status,"avcodec_open2");}
    }
    AvcDecoder(const AvcDecoder&)=delete;AvcDecoder& operator=(const AvcDecoder&)=delete;
    ~AvcDecoder(){av_frame_free(&frame_);av_packet_free(&packet_);avcodec_free_context(&context_);}
    // One access unit in Annex B form; returns the pictures that became ready.
    std::vector<Frame> push(std::span<const uint8_t> bytes,int64_t timestamp){
        if(draining_)throw std::logic_error("Native AVC input after drain");
        std::vector<Frame> out;
        require(av_new_packet(packet_,int(bytes.size())),"av_new_packet");
        std::memcpy(packet_->data,bytes.data(),bytes.size());packet_->pts=packet_->dts=timestamp;
        int status=avcodec_send_packet(context_,packet_);
        if(status==AVERROR(EAGAIN)){receive(out);status=avcodec_send_packet(context_,packet_);}
        av_packet_unref(packet_);
        require(status,"avcodec_send_packet");
        receive(out);
        return out;
    }
    std::vector<Frame> drain(){
        std::vector<Frame> out;
        if(!draining_){draining_=true;require(avcodec_send_packet(context_,nullptr),"avcodec_send_packet (drain)");}
        receive(out);
        return out;
    }
};
}
