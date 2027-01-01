// SPDX-License-Identifier: GPL-3.0-or-later
#include "romfs_image.h"
#include <fstream>
#include <iostream>
#include <thread>
#include <atomic>
#include <cstring>
int main(int argc,char** argv){try{
 if(argc!=2)throw std::runtime_error("fixture directory required");
 const auto root=std::filesystem::path(argv[1]);unsigned checks=0;
 auto check=[&](bool b){++checks;if(!b)throw std::runtime_error("RomFS assertion");};
 nx::RomfsImage image(root/"valid.bin");check(image.entries().size()==4);
 {uint64_t h[10]{};std::ifstream(root/"valid.bin",std::ios::binary).read(reinterpret_cast<char*>(h),sizeof h);const auto sum=h[2]+h[4]+h[6]+h[8];check(sum&&image.mount_cache_size()>=sum&&image.mount_cache_size()<sum+8&&image.mount_cache_size()%8==0);}
 const auto* file=image.find("dir/data.bin");check(file&&!file->directory&&file->size==6);
 std::array<uint8_t,9> data{};check(image.read(*file,0,data)==6);check(!std::memcmp(data.data(),"hello!",6));
 check(image.read(*file,6,data)==0);bool rejected=false;try{image.read(*file,7,data);}catch(const std::exception&){rejected=true;}check(rejected);
 check(image.find("missing")==nullptr);check(image.find("dir")->directory);
 std::atomic<bool> good=true;auto read=[&]{for(int i=0;i<100;++i){std::array<uint8_t,3> b{};if(image.read(*file,1,b)!=3||std::memcmp(b.data(),"ell",3))good=false;}};
 std::thread a(read),b(read);a.join();b.join();check(good);
 for(const auto* name:{"cycle.bin","range.bin","name.bin","short.bin"}){rejected=false;try{nx::RomfsImage bad(root/name);}catch(const std::exception&){rejected=true;}check(rejected);}
#ifdef _WIN32
 auto writer=_wfsopen((root/"valid.bin").c_str(),L"r+b",_SH_DENYNO);check(writer==nullptr);if(writer)std::fclose(writer);
#endif
 std::cout<<"romfs_image checks="<<checks<<" PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
