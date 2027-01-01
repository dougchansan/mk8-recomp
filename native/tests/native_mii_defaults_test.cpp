// SPDX-License-Identifier: GPL-3.0-or-later
#include "native_mii/random.h"
#include <iostream>
int main(){using namespace nx::mii;unsigned checks=0;auto check=[&](bool value){++checks;if(!value)throw std::runtime_error("Mii preset assertion");};for(unsigned i=0;i<6;++i){std::array<uint8_t,16> id{};id[0]=uint8_t(i+1);const auto info=build_default(i,id);check(info.Verify()==ValidationResult::NoErrors);check(info.gender==Gender(RawData::DefaultMii[i].gender));check(info.height==RawData::DefaultMii[i].height&&info.build==RawData::DefaultMii[i].weight);check(info.name.data==RawData::DefaultMii[i].nickname.data);}bool rejected=false;try{build_default(6,{});}catch(const std::invalid_argument&){rejected=true;}check(rejected);std::cout<<"Mii preset checks="<<checks<<" PASS\n";}
