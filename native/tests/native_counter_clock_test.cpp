// SPDX-License-Identifier: GPL-3.0-or-later
#include "nvn/native_counter_clock.h"
#include <array>
#include <iostream>
#include <string>
#include <limits>
int main(){try{unsigned count=0;auto check=[&](bool value){++count;if(!value)throw std::runtime_error("native counter clock assertion "+std::to_string(count));};
uint64_t elapsed=777;
check(nx::nvn::native_gpu_timestamp_delta(10,35,64,elapsed)&&elapsed==25);
check(nx::nvn::native_gpu_timestamp_delta(UINT64_MAX-4,3,64,elapsed)&&elapsed==8);
check(nx::nvn::native_gpu_timestamp_delta((1ull<<36)-5,4,36,elapsed)&&elapsed==9);
check(nx::nvn::native_gpu_timestamp_delta((9ull<<36)|((1ull<<36)-5),(17ull<<36)|4,36,elapsed)&&elapsed==9);
check(nx::nvn::native_gpu_timestamp_delta(12,12,36,elapsed)&&elapsed==0);
elapsed=777;check(!nx::nvn::native_gpu_timestamp_delta(1,2,0,elapsed)&&elapsed==777);
check(!nx::nvn::native_gpu_timestamp_delta(1,2,65,elapsed)&&elapsed==777);
struct Case{uint32_t period;uint64_t ticks,numerator,denominator,expected;};
constexpr Case cases[]={
 {1065353216u,0ull,384ull,625ull,0ull},
 {1065353216u,1ull,384ull,625ull,0ull},
 {1065353216u,124ull,384ull,625ull,76ull},
 {1065353216u,125ull,384ull,625ull,76ull},
 {1065353216u,625ull,384ull,625ull,384ull},
 {1065353216u,1000000ull,384ull,625ull,614400ull},
 {1065353216u,18446744073709551615ull,384ull,625ull,11333679558887148512ull},
 {1065353216u,9223372036854775931ull,384ull,625ull,5666839779443574332ull},
 {1092616192u,0ull,768ull,125ull,0ull},
 {1092616192u,1ull,768ull,125ull,6ull},
 {1092616192u,124ull,768ull,125ull,761ull},
 {1092616192u,125ull,768ull,125ull,768ull},
 {1092616192u,625ull,768ull,125ull,3840ull},
 {1092616192u,1000000ull,768ull,125ull,6144000ull},
 {1092616192u,18446744073709551615ull,768ull,125ull,2656331146614175426ull},
 {1092616192u,9223372036854775931ull,768ull,125ull,1328165573307088472ull},
 {1056964608u,0ull,192ull,625ull,0ull},
 {1056964608u,1ull,192ull,625ull,0ull},
 {1056964608u,124ull,192ull,625ull,38ull},
 {1056964608u,125ull,192ull,625ull,38ull},
 {1056964608u,625ull,192ull,625ull,192ull},
 {1056964608u,1000000ull,192ull,625ull,307200ull},
 {1056964608u,18446744073709551615ull,192ull,625ull,5666839779443574256ull},
 {1056964608u,9223372036854775931ull,192ull,625ull,2833419889721787166ull},
 {1118218923u,0ull,32768001ull,640000ull,0ull},
 {1118218923u,1ull,32768001ull,640000ull,51ull},
 {1118218923u,124ull,32768001ull,640000ull,6348ull},
 {1118218923u,125ull,32768001ull,640000ull,6400ull},
 {1118218923u,625ull,32768001ull,640000ull,32000ull},
 {1118218923u,1000000ull,32768001ull,640000ull,51200001ull},
 {1118218923u,18446744073709551615ull,32768001ull,640000ull,3689377637779525443ull},
 {1118218923u,9223372036854775931ull,32768001ull,640000ull,11068060855744544852ull},
 {1108616685u,0ull,29127111ull,1280000ull,0ull},
 {1108616685u,1ull,29127111ull,1280000ull,22ull},
 {1108616685u,124ull,29127111ull,1280000ull,2821ull},
 {1108616685u,125ull,29127111ull,1280000ull,2844ull},
 {1108616685u,625ull,29127111ull,1280000ull,14222ull},
 {1108616685u,1000000ull,29127111ull,1280000ull,22755555ull},
 {1108616685u,18446744073709551615ull,29127111ull,1280000ull,13937538365522904799ull},
 {1108616685u,9223372036854775931ull,29127111ull,1280000ull,6968769182761455210ull},
};
for(auto c:cases){auto ratio=nx::nvn::native_counter_ratio(std::bit_cast<float>(c.period));check(ratio.numerator==c.numerator&&ratio.denominator==c.denominator);check(nx::nvn::native_gpu_counter_ticks(c.ticks,ratio)==c.expected);}
for(float period:{0.0f,-1.0f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::denorm_min()}){bool rejected=false;try{(void)nx::nvn::native_counter_ratio(period);}catch(const std::invalid_argument&){rejected=true;}check(rejected);}
for(auto ratio:{nx::nvn::NativeCounterRatio{0,1},nx::nvn::NativeCounterRatio{1,0},nx::nvn::NativeCounterRatio{UINT64_MAX,1}}){bool rejected=false;try{(void)nx::nvn::native_gpu_counter_ticks(1,ratio);}catch(const std::invalid_argument&){rejected=true;}check(rejected);}
check(nx::nvn::native_counter_timestamp_ns(384)==625);check(nx::nvn::native_counter_timestamp_ns(0)==0);check(nx::nvn::native_counter_report_type(0)&&nx::nvn::native_counter_report_type(1)&&nx::nvn::native_counter_report_type(16));check(!nx::nvn::native_counter_report_type(2)&&!nx::nvn::native_counter_report_type(17));
std::cout<<"native counter clock checks="<<count<<" PASS\n";return 0;}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
