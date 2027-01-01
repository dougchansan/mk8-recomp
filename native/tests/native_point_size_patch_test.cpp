// SPDX-License-Identifier: GPL-3.0-or-later
#include "nvn/native_point_size_patch.h"
#include "native_point_test_shaders.h"
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>

int main() {
    using namespace nx::nvn;
    unsigned checks=0;
    auto check=[&](bool value){++checks;if(!value)throw std::runtime_error("point-size patch assertion");};
    std::vector<uint32_t> original(std::begin(native_point_vertex),std::end(native_point_vertex)),output;
    bool injected=false;
    check(patch_fixed_point_size(original,3,output,&injected)&&injected);
    check(original==std::vector<uint32_t>(std::begin(native_point_vertex),std::end(native_point_vertex)));
    uint32_t variable=0,constant=0,entry=0,function=0;
    unsigned stores=0;
    for(size_t at=5;at<output.size();at+=output[at]>>16){
        const auto op=output[at]&65535;
        if(op==15){entry=output[at+2];check(output[at+(output[at]>>16)-1]<output[3]);}
        if(op==71&&output[at+2]==11&&output[at+3]==1)variable=output[at+1];
        if(op==43&&(output[at]>>16)==4&&output[at+3]==0x40400000)constant=output[at+2];
        if(op==54)function=output[at+2];
        if(op==62&&output[at+1]==variable&&function==entry){++stores;check(output[at+2]==constant);}
        if(op==56)function=0;
    }
    check(variable!=0&&stores==1);
    for(const auto& existing:{std::vector<uint32_t>(std::begin(native_point_programmable),std::end(native_point_programmable)),
                             std::vector<uint32_t>(std::begin(native_point_programmable_block),std::end(native_point_programmable_block))}){
        check(patch_fixed_point_size(existing,1,output,&injected)&&!injected&&output==existing);
    }
    // A structured early return plus an unrelated helper return. Only the two
    // vertex-entry returns acquire a fixed-size store.
    auto multiple=original;
    size_t function_at=0,return_at=0;uint32_t void_type=0,function_type=0;
    for(size_t at=5;at<multiple.size();at+=multiple[at]>>16){
        const auto op=multiple[at]&65535;
        if(op==54){function_at=at;void_type=multiple[at+1];function_type=multiple[at+4];}
        if(op==253)return_at=at;
    }
    const auto boolean=multiple[3]++,truth=multiple[3]++,then_label=multiple[3]++,merge_label=multiple[3]++;
    const std::vector<uint32_t> branch={(3u<<16)|247u,merge_label,0,(4u<<16)|250u,truth,then_label,merge_label,
        (2u<<16)|248u,then_label,(1u<<16)|253u,(2u<<16)|248u,merge_label,(1u<<16)|253u};
    multiple.erase(multiple.begin()+return_at);multiple.insert(multiple.begin()+return_at,branch.begin(),branch.end());
    const std::vector<uint32_t> types={(2u<<16)|20u,boolean,(3u<<16)|41u,boolean,truth};
    multiple.insert(multiple.begin()+function_at,types.begin(),types.end());
    const auto helper=multiple[3]++,helper_label=multiple[3]++;
    multiple.insert(multiple.end(),{(5u<<16)|54u,void_type,helper,0,function_type,(2u<<16)|248u,helper_label,(1u<<16)|253u,(1u<<16)|56u});
    check(patch_fixed_point_size(multiple,1,output,&injected)&&injected);
    variable=entry=function=0;unsigned main_stores=0,helper_stores=0;
    for(size_t at=5;at<output.size();at+=output[at]>>16){
        const auto op=output[at]&65535;
        if(op==15)entry=output[at+2];
        if(op==71&&output[at+2]==11&&output[at+3]==1)variable=output[at+1];
        if(op==54)function=output[at+2];
        if(op==62&&output[at+1]==variable){main_stores+=function==entry;helper_stores+=function==helper;}
        if(op==56)function=0;
    }
    check(main_stores==2&&helper_stores==0);
    for(float value:{0.0f,-1.0f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()})
        check(!patch_fixed_point_size(original,value,output)&&output.empty());
    auto bad=original;bad[5]=0;check(!patch_fixed_point_size(bad,1,output));
    bad=original;bad.pop_back();check(!patch_fixed_point_size(bad,1,output));
    bad=original;bad[3]=0;check(!patch_fixed_point_size(bad,1,output));
    check(!patch_fixed_point_size(std::vector<uint32_t>(std::begin(native_point_fragment),std::end(native_point_fragment)),1,output));
    check(native_point_size_supported(1,false,1,64));check(native_point_size_supported(3,true,1,64));
    check(!native_point_size_supported(3,false,1,64));check(!native_point_size_supported(65,true,1,64));
    check(!native_point_size_supported(0,true,1,64));
    std::cout<<"point-size patch checks="<<checks<<" PASS\n";
}
