// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/nvn.h"
template<class Check> void native_texture_compare_read_probe(Check check){
 using namespace nx;using namespace nx::nvn;
 const auto first=kernel_alloc(256,16),second=kernel_alloc(256,16);
 vm_set(first,256,kMemHeap,3);vm_set(second,256,kMemHeap,3);
 auto& a=make<Texture>(first);auto& b=make<Texture>(second);
 a.width=b.width=4;a.height=b.height=4;a.format=b.format=0x25;
 const auto compare=hle_lookup("nvnTextureCompare");check(compare!=nullptr);
 auto run=[&](bool expected){
  const auto generation=objects_lock().generation.load();CPU c{};c.x[0]=first;c.x[1]=second;compare(c);
  check(bool(c.x[0])==expected);
  if(objects_lock().generation.load()!=generation)throw std::runtime_error("read-only native texture comparison changed object generation");
  check(true);
 };
 run(true);b.width=8;run(false);b.width=4;run(true);
 destroy(first);destroy(second);
}
