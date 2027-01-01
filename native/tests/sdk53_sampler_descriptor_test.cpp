// SPDX-License-Identifier: GPL-3.0-or-later
#include "nvn/sdk53_sampler_descriptor.h"
#include <array>
#include <limits>
#include <iostream>
int main() {
    using nx::nvn::sdk53_sampler_descriptors_equal;
    unsigned checks = 0;
    auto check = [&](bool ok) { ++checks; if (!ok) throw std::runtime_error("sampler descriptor assertion"); };
    std::array<uint8_t, 0x60> a{}, b{};
    check(sdk53_sampler_descriptors_equal(a,b));
    for (unsigned offset=8; offset<0x50; ++offset) {
        b[offset]=1; check(!sdk53_sampler_descriptors_equal(a,b)); b[offset]=0;
    }
    b[0]=1; b[0x50]=1; check(sdk53_sampler_descriptors_equal(a,b));
    float negative_zero=-0.0f; std::memcpy(b.data()+0x24,&negative_zero,4);
    check(sdk53_sampler_descriptors_equal(a,b));
    float nan=std::numeric_limits<float>::quiet_NaN();
    std::memcpy(a.data()+0x28,&nan,4); std::memcpy(b.data()+0x28,&nan,4);
    check(!sdk53_sampler_descriptors_equal(a,b));
    bool rejected=false;
    try { sdk53_sampler_descriptors_equal(std::span<const uint8_t>(a).first(0x4f),b); }
    catch(const std::invalid_argument&) { rejected=true; }
    check(rejected);
    std::cout << "sampler descriptor checks=" << checks << " PASS\n";
}
