#include "native_perf.h"
#undef NDEBUG
#include <cassert>
#include <thread>
#include <vector>
int main() {
    using namespace nx::perf;
    { Scope disabled(Region::Replay, false); }
    assert(take(Region::Replay).calls == 0);
    { Scope parent(Region::Replay, true); { Scope child(Region::Draw, true); std::this_thread::sleep_for(std::chrono::milliseconds(2)); } }
    const auto parent = take(Region::Replay), child = take(Region::Draw);
    assert(parent.calls == 1 && child.calls == 1);
    assert(parent.inclusive_ns >= child.inclusive_ns && child.inclusive_ns > 0);
    assert(parent.inclusive_ns - parent.exclusive_ns == child.inclusive_ns);
    assert(child.inclusive_ns == child.exclusive_ns);
    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i) threads.emplace_back([] { for (int k = 0; k < 1000; ++k) { Scope scope(Region::Sets, true); } });
    for (auto& thread : threads) thread.join();
    const auto concurrent = take(Region::Sets);
    assert(concurrent.calls == 8000 && concurrent.inclusive_ns == concurrent.exclusive_ns);
    assert(take(Region::Sets).calls == 0);
    { Scope sampled(Region::Focus, true, 1024); }
    const auto weighted = take(Region::Focus);
    assert(weighted.calls == 1024 && weighted.inclusive_ns == weighted.exclusive_ns);
}
