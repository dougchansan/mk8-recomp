// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/native_guest_span.h"
#include <thread>
template<class Check> void native_span_cache_probe(Check check){
 using namespace nx;
 const auto memory=kernel_alloc(8192,4096);vm_set(memory,8192,kMemHeap,3);
 auto valid=[&](uint64_t offset,uint64_t bytes,uint32_t permissions){return nvn::native_guest_span(memory+offset,bytes,permissions);};
 check(!nvn::native_guest_span(0,16,3));
 check(valid(32,16,3));check(valid(32,16,3));
 vm_set(memory,4096,kMemHeap,1);check(!valid(32,16,3));check(valid(32,16,1));
 vm_set(memory,4096,kMemHeap,3);check(valid(32,16,3));
 std::thread revoke([&]{vm_set(memory,4096,kMemHeap,1);});revoke.join();check(!valid(32,16,3));
 vm_set(memory,4096,kMemHeap,3);check(valid(32,16,3));
 decommit(memory,4096);check(!valid(32,16,3));check(commit(memory,4096));check(valid(32,16,3));
 vm_set(memory+4096,4096,kMemHeap,1);check(valid(32,16,3));check(!valid(4096-8,16,3));check(valid(4096-8,16,1));
 vm_set(memory,8192,kMemHeap,3);check(valid(4096-8,16,3));check(valid(4096-8,16,3));
 decommit(memory+4096,4096);check(valid(32,16,3));check(!valid(4096+32,16,3));check(!valid(4096-8,16,3));check(commit(memory+4096,4096));check(valid(4096-8,16,3));
 // The record of committed pages: a hole in the middle, a release and a commit that cover only part of a page.
 const auto wide=kernel_alloc(5*4096,4096);vm_set(wide,5*4096,kMemHeap,3);
 auto wide_valid=[&](uint64_t offset,uint64_t bytes){return nvn::native_guest_span(wide+offset,bytes,3);};
 check(wide_valid(0,5*4096));decommit(wide+2*4096,4096);
 check(wide_valid(0,2*4096));check(!wide_valid(0,2*4096+1));check(wide_valid(3*4096,2*4096));check(!wide_valid(3*4096-1,2));
 check(commit(wide+2*4096+100,8));check(wide_valid(0,5*4096));
 decommit(wide+4096,3*4096);check(!wide_valid(2*4096,1));check(wide_valid(4*4096,4096));check(commit(wide,5*4096));check(wide_valid(0,5*4096));
 vm_set(memory,8192,kMemFree,0);decommit(memory,8192);check(!valid(32,16,3));
}
