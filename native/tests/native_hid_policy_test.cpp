// SPDX-License-Identifier: GPL-3.0-or-later
#include "native_hid_policy.h"
#include <array>
#include <iostream>
int main(){try{unsigned n=0;auto check=[&](bool b){++n;if(!b)throw std::runtime_error("HID policy assertion");};nx::NativeHidPolicy p;check(p.style(0)==0);p.initialize();check(p.style(0)==1&&p.style(1)==0&&p.style(32)==0);p.styles(0);check(p.style(0)==0);p.styles(1);std::array<uint32_t,1> ids{1};p.supported_ids(ids);check(p.style(0)==0);ids[0]=0;p.supported_ids(ids);check(p.style(0)==1);p.handheld_mode(2);check(p.handheld_mode()==2);p.disconnect(0);check(p.style(0)==0);p.initialize();check(p.style(0)==1);bool bad=false;try{p.handheld_mode(3);}catch(const std::invalid_argument&){bad=true;}check(bad&&p.handheld_mode()==2);ids[0]=99;bad=false;try{p.supported_ids(ids);}catch(const std::invalid_argument&){bad=true;}check(bad&&p.style(0)==1);
 std::array<uint32_t,8> all{0,1,2,3,4,5,6,7};p.supported_ids(all);p.initialize(2);
 check(p.seat(1,4)==2&&p.player_count()==2&&p.style(2)==0);  // enough: nobody is added
 check(p.seat(4,4)==4&&p.style(3)==1&&p.style(4)==0);        // too few: the missing ones are seated
 check(p.seat(2,2)==2&&p.player_count()==4&&p.style(3)==1);  // fewer asked for: the others stay
 check(p.seat(8,8)==8&&p.style(7)==1);p.disconnect(6);check(p.style(6)==0&&p.seat(5,8)==8&&p.style(6)==0&&p.seat(8,8)==8&&p.style(6)==1);
 check(p.seat(0,0)==8&&p.seat(-1,-1)==8&&p.seat(100,100)==8&&p.player_count()==8);p.initialize(1);check(p.seat(3,2)==3);
 std::cout<<"native_hid_policy checks="<<n<<" PASS\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
