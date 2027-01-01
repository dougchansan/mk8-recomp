// SPDX-License-Identifier: GPL-3.0-or-later
// Local adapter: bounded read-only RomFS image; no extraction or title bytes in source.
#pragma once
#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <share.h>
#endif
namespace nx {
class RomfsImage {
public:
 struct Entry { bool directory; uint64_t offset,size; };
 explicit RomfsImage(const std::filesystem::path& path) {
#ifdef _WIN32
  file_=_wfsopen(path.c_str(),L"rb",_SH_DENYWR);
#else
  file_=std::fopen(path.c_str(),"rb");
#endif
  if(!file_)throw std::runtime_error("cannot open read-only RomFS image");
  try {
   seek(0,SEEK_END);size_=tell();seek(0,SEEK_SET);
   std::array<uint8_t,80> h{};read_exact(0,h);
   if(u64(h,0)!=80)throw std::runtime_error("invalid RomFS header");
   for(size_t i=8;i<72;i+=16)range(u64(h,i),u64(h,i+8),size_);
   data_=u64(h,72);range(data_,0,size_);
   const auto ds=u64(h,32),fs=u64(h,64);
   if(ds<24 || ds>(64ull<<20) || fs>(256ull<<20))throw std::runtime_error("RomFS metadata bound");
   table_bytes_=u64(h,16)+ds+u64(h,48)+fs;
   dirs_.resize(size_t(ds));files_.resize(size_t(fs));
   read_exact(u64(h,24),dirs_);read_exact(u64(h,56),files_);
   visit_dir(0,"",0,0);
  }catch(...){std::fclose(file_);file_=nullptr;throw;}
 }
 ~RomfsImage(){if(file_)std::fclose(file_);}
 RomfsImage(const RomfsImage&)=delete;
 RomfsImage& operator=(const RomfsImage&)=delete;
 const Entry* find(const std::string& path) const {
  const auto it=entries_.find(path);return it==entries_.end()?nullptr:&it->second;
 }
 const std::map<std::string,Entry>& entries()const{return entries_;}
 // What nn::fs asks a caller to allocate for a mount: the four metadata tables, rounded up to 8 bytes.
 uint64_t mount_cache_size()const{return (table_bytes_+7)&~uint64_t(7);}
 uint64_t read(const Entry& entry,uint64_t off,std::span<uint8_t> dst) {
  if(entry.directory || off>entry.size)throw std::runtime_error("RomFS file read offset");
  const auto count=std::min<uint64_t>(dst.size(),entry.size-off);
  std::lock_guard lk(lock_);read_exact(entry.offset+off,dst.first(size_t(count)));return count;
 }
private:
 FILE* file_{};uint64_t size_{},data_{},table_bytes_{};std::mutex lock_;
 std::vector<uint8_t> dirs_,files_;std::set<uint32_t> seen_dirs_,seen_files_;
 std::map<std::string,Entry> entries_;
 static void range(uint64_t p,uint64_t n,uint64_t size){if(p>size || n>size-p)throw std::runtime_error("RomFS extent outside backing");}
 static uint32_t u32(std::span<const uint8_t> b,size_t p){range(p,4,b.size());uint32_t v=0;for(unsigned i=0;i<4;++i)v|=uint32_t(b[p+i])<<(8*i);return v;}
 static uint64_t u64(std::span<const uint8_t> b,size_t p){range(p,8,b.size());return uint64_t(u32(b,p))|(uint64_t(u32(b,p+4))<<32);}
 void seek(int64_t off,int origin){
#ifdef _WIN32
  if(_fseeki64(file_,off,origin))throw std::runtime_error("RomFS seek failed");
#else
  if(fseeko(file_,off,origin))throw std::runtime_error("RomFS seek failed");
#endif
 }
 uint64_t tell(){
#ifdef _WIN32
  auto p=_ftelli64(file_);
#else
  auto p=ftello(file_);
#endif
  if(p<0)throw std::runtime_error("RomFS size failed");return uint64_t(p);
 }
 void read_exact(uint64_t off,std::span<uint8_t> dst){range(off,dst.size(),size_);if(off>INT64_MAX)throw std::runtime_error("RomFS signed seek");seek(int64_t(off),SEEK_SET);if(!dst.empty()&&std::fread(dst.data(),1,dst.size(),file_)!=dst.size())throw std::runtime_error("short RomFS read");}
 static std::string name(std::span<const uint8_t> b,size_t off,size_t fixed,size_t lenoff,bool root=false){
  range(off,fixed,b.size());auto n=u32(b,off+lenoff);range(off+fixed,n,b.size());
  if(n>0x300 || (!root&&!n))throw std::runtime_error("RomFS name length");
  std::string s(reinterpret_cast<const char*>(b.data()+off+fixed),n);
  if(s=="."||s==".."||s.find_first_of("/\\")!=std::string::npos||s.find('\0')!=std::string::npos)throw std::runtime_error("RomFS unsafe name");return s;
 }
 void visit_dir(uint32_t off,const std::string& parent,uint32_t expected_parent,unsigned depth){
  if(depth>128 || (off&3) || !seen_dirs_.insert(off).second)throw std::runtime_error("RomFS directory cycle/depth");
  auto n=name(dirs_,off,24,20,off==0);if(off && u32(dirs_,off)!=expected_parent)throw std::runtime_error("RomFS directory parent");
  const auto path=parent.empty()?n:parent+"/"+n;
  if(!entries_.emplace(path,Entry{true,0,0}).second)throw std::runtime_error("RomFS duplicate path");
  auto file=u32(dirs_,off+12);
  while(file!=UINT32_MAX){
   if((file&3)||!seen_files_.insert(file).second)throw std::runtime_error("RomFS file cycle");
   auto fn=name(files_,file,32,28);if(u32(files_,file)!=off)throw std::runtime_error("RomFS file parent");
   auto relative=u64(files_,file+8),bytes=u64(files_,file+16);range(relative,bytes,size_-data_);
   auto full=path.empty()?fn:path+"/"+fn;
   if(!entries_.emplace(full,Entry{false,data_+relative,bytes}).second)throw std::runtime_error("RomFS duplicate file");
   file=u32(files_,file+4);
  }
  auto child=u32(dirs_,off+8);
  while(child!=UINT32_MAX){visit_dir(child,path,off,depth+1);child=u32(dirs_,child+4);}
 }
};
}
