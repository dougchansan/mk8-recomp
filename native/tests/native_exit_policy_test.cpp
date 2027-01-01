// SPDX-License-Identifier: GPL-3.0-or-later
#include "native_exit_policy.h"
#include <iostream>
#include <stdexcept>
int main(){try{unsigned n=0;auto check=[&](bool b){++n;if(!b)throw std::runtime_error("exit policy assertion");};nx::NativeExitPolicy p;check(!p.is_locked());check(!p.lock_exit()&&p.is_locked());check(!p.lock_exit()&&p.is_locked());check(!p.request_close()&&p.is_locked());check(p.unlock_exit()&&!p.is_locked());check(p.lock_exit());nx::NativeExitPolicy q;check(q.request_close());check(q.lock_exit());check(p.termination_status()==0);check(p.process_status(0)==0);p.set_termination_result(0xf6712345u);check(p.termination_status()==0xf6712345u);check(p.process_status(0)==0xf6712345u);check(p.process_status(1)==1);check(p.process_status(0xc0000005u)==0xc0000005u);check(!p.is_locked());p.set_termination_result(0);check(p.process_status(0)==0);std::cout<<"native_exit_policy checks="<<n<<" PASS\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
