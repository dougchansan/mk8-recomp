// SPDX-License-Identifier: GPL-3.0-or-later
#include "romfs_image.h"
#include <iostream>
int main(int argc,char** argv){try{
 if(argc!=2)throw std::runtime_error("read-only image path required");
 nx::RomfsImage image(std::filesystem::u8path(argv[1]));uint64_t dirs=0,files=0,bytes=0,reads=0,hash=14695981039346656037ull;
 for(const auto& [name,e]:image.entries()){
  if(e.directory){++dirs;continue;}++files;bytes+=e.size;
  if(reads<8&&e.size){std::array<uint8_t,64> b{};auto n=image.read(e,0,b);for(size_t i=0;i<n;++i){hash^=b[i];hash*=1099511628211ull;}++reads;}
 }
 std::cout<<"{\"directories\":"<<dirs<<",\"files\":"<<files<<",\"file_bytes\":"<<bytes<<",\"native_file_reads\":"<<reads<<",\"sample_fnv1a64\":"<<hash<<"}\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
