// SPDX-License-Identifier: GPL-3.0-or-later
// Where the processor's halves have caches of different sizes (a 9950X3D: 96 and 32 MB), a step's draws take twice as
// long to record when its threads are spread over both. NX_CACHE_GROUP=1 keeps the game on the half with the most.
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <vector>
int platform_entry();
namespace {
void keep_to_largest_cache(){
 const char* on=std::getenv("NX_CACHE_GROUP");if(!on||on[0]!='1')return;
 DWORD_PTR process=0,system=0;
 // Someone already chose where it runs, or there is more than one group of 64 processors: left as it is.
 if(!GetProcessAffinityMask(GetCurrentProcess(),&process,&system)||process!=system||GetActiveProcessorGroupCount()!=1)return;
 DWORD bytes=0;GetLogicalProcessorInformationEx(RelationCache,nullptr,&bytes);
 std::vector<unsigned char> found(bytes);
 if(!bytes||!GetLogicalProcessorInformationEx(RelationCache,reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(found.data()),&bytes))return;
 DWORD most=0,least=MAXDWORD;KAFFINITY mask=0;
 for(DWORD at=0;at<bytes;){
  const auto* info=reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(found.data()+at);at+=info->Size;
  if(info->Cache.Level!=3)continue;
  if(info->Cache.CacheSize<least)least=info->Cache.CacheSize;
  if(info->Cache.CacheSize>most)most=info->Cache.CacheSize,mask=info->Cache.GroupMask.Mask;
 }
 int threads=0;for(KAFFINITY m=mask;m;m&=m-1)threads++;
 if(most==least||threads<12)return;  // even halves, or one too small for the game's threads
 if(SetProcessAffinityMask(GetCurrentProcess(),mask))
  std::fprintf(stderr,"cache group: kept to the %d threads that share %lu MB (NX_CACHE_GROUP)\n",threads,(unsigned long)(most>>20));
}
}
int main(){keep_to_largest_cache();return platform_entry();}
