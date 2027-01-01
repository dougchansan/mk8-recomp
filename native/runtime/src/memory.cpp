// Guest address space on the host: fixed reserved ranges, commit on demand, and a Horizon-style memory map
// for svcQueryMemory.
#include <algorithm>
#include <map>
#include <mutex>

#include <nx/runtime.h>

#include "platform.h"
#include "native_memory_epoch.h"

namespace nx {

namespace {

std::mutex g_vm_lock;
std::map<uint64_t, VmInfo> g_vm;  // start -> block (non-overlapping; gaps are free)
uint64_t g_kernel_next = 0;  // memory_init

std::mutex g_commit_lock;  // a change of pages and its note are one step; taken before g_committed_lock
std::mutex g_committed_lock;                // apart from g_vm_lock, which kernel_alloc holds while it commits
std::map<uint64_t, uint64_t> g_committed;  // start -> end of committed pages (apart, never touching)

// Takes whole pages out of g_committed, then, for `add`, puts them back as one stretch joined to its neighbours.
void note_committed(uint64_t addr, uint64_t size, bool add) {
    if (!size) return;
    uint64_t a = addr & ~0xFFFull, e = (addr + size + 0xFFF) & ~0xFFFull;
    std::lock_guard lk(g_committed_lock);
    auto it = g_committed.upper_bound(a);
    if (it != g_committed.begin()) --it;
    while (it != g_committed.end() && it->first <= e) {
        const auto [from, to] = *it;
        if (to < a) { ++it; continue; }
        it = g_committed.erase(it);
        if (add) { a = std::min(a, from), e = std::max(e, to); continue; }
        if (from < a) g_committed[from] = a;
        if (to > e) g_committed[e] = to;
    }
    if (add) g_committed[a] = e;
}

void reserve(uint64_t addr, uint64_t size, const char* what) {
    if (!plat::reserve(addr, size))
        fatal("cannot reserve %s at %llx (+%llx): the range is in use", what, (unsigned long long)addr,
              (unsigned long long)size);
}

#if defined(__APPLE__)
// Reserves `size` bytes at the lowest free 1 GiB boundary between the modules and 0xF_C000_0000, clear of the thunk
// range (runtime.h).
uint64_t place(uint64_t size, const char* what) {
    constexpr uint64_t step = 0x40000000, lo = kModuleBase + step, hi = 0xFC0000000ull;
    for (uint64_t a = lo; a + size <= hi; a += step) {
        if (a < kThunkBase + kThunkSize && kThunkBase < a + size) continue;
        if (plat::reserve(a, size)) return a;
    }
    fatal("cannot place the %s region (%llx bytes) between %llx and %llx: the free gaps are too small", what,
          (unsigned long long)size, (unsigned long long)lo, (unsigned long long)hi);
}
#endif

}  // namespace

#if defined(__APPLE__)
uint64_t kHeapBase, kAliasBase, kStackBase, kKernelBase;
#endif

void memory_init() {
    reserve(kModuleBase, 0x30000000, "modules"); // main, sdk, subsdk0 at 256 MiB intervals
#if defined(__APPLE__)
    kAliasBase = place(kAliasSize, "alias");  // largest first
    kHeapBase = place(kHeapMax, "heap");
    kKernelBase = place(kKernelSize, "kernel");
    kStackBase = place(kStackSize, "stack");
    log("memory: heap %llx alias %llx stack %llx kernel %llx", (unsigned long long)kHeapBase,
        (unsigned long long)kAliasBase, (unsigned long long)kStackBase, (unsigned long long)kKernelBase);
#else
    reserve(kHeapBase, kHeapMax, "heap");
    reserve(kAliasBase, kAliasSize, "alias");
    reserve(kStackBase, kStackSize, "stack");
    reserve(kKernelBase, kKernelSize, "kernel");
#endif
    g_kernel_next = kKernelBase;
    // The thunk range only names HLE functions: calls to it are dispatched by address (loader.cpp) and nothing is ever
    // mapped, read or run there, so a host mapping already in it is harmless. On a POCO F6 (Android 15, Adreno 735,
    // Xiaomi 24069PC21G) something sat at 0x6F00000000 and this was fatal: the app closed as soon as the game started.
    if (!plat::reserve(kThunkBase, kThunkSize))
        log("memory: thunk range %llx (+%llx) already in use on this device: not reserved (only an address range for "
            "HLE calls, never mapped)", (unsigned long long)kThunkBase, (unsigned long long)kThunkSize);
    // Only the alias and stack regions are free for the guest to pick addresses in (nn::os maps shared memory,
    // transfer memory and thread stacks at random free addresses); everything else is reported inaccessible.
#if defined(__APPLE__)
    // The regions sit in any order here.
    vm_set(kAddressSpaceBase, kAddressSpaceSize, kMemInaccessible, 0);
    vm_set(kAliasBase, kAliasSize, kMemFree, 0);
    vm_set(kStackBase, kStackSize, kMemFree, 0);
#else
    uint64_t end = kAddressSpaceBase + kAddressSpaceSize;
    vm_set(kAddressSpaceBase, kAliasBase - kAddressSpaceBase, kMemInaccessible, 0);
    if (kAliasBase + kAliasSize < kStackBase)  // Android: the alias sits below the modules (runtime.h)
        vm_set(kAliasBase + kAliasSize, kStackBase - (kAliasBase + kAliasSize), kMemInaccessible, 0);
    vm_set(kStackBase + kStackSize, end - (kStackBase + kStackSize), kMemInaccessible, 0);
#endif
}

bool commit(uint64_t addr, uint64_t size) {
    std::lock_guard lk(g_commit_lock);
    if (!plat::commit(addr, size)) return false;
    note_committed(addr, size, true);
    return true;
}

void decommit(uint64_t addr, uint64_t size) {
    if (!size) return;  // Windows would take 0 at the start of a reservation as all of it
    std::lock_guard lk(g_commit_lock);
    memory_epoch::Mutation mutation;  // no answer is kept between the note and the call
    note_committed(addr, size, false);
    plat::decommit(addr, size);
}

uint64_t committed_end(uint64_t addr, uint64_t& begin) {
    std::lock_guard lk(g_committed_lock);
    auto it = g_committed.upper_bound(addr);
    if (it == g_committed.begin()) return 0;
    --it;
    begin = it->first;
    return addr < it->second ? it->second : 0;
}

uint64_t kernel_alloc(uint64_t size, uint64_t align) {
    std::lock_guard lk(g_vm_lock);
    uint64_t a = (g_kernel_next + align - 1) & ~(align - 1);
    size = (size + 0xFFF) & ~0xFFFull;
    if (a + size > kKernelBase + kKernelSize) fatal("kernel region exhausted");
    g_kernel_next = a + size;
    if (!commit(a, size)) fatal("kernel_alloc commit failed");
    return a;
}

void vm_set(uint64_t addr, uint64_t size, uint32_t state, uint32_t perm) {
    std::lock_guard lk(g_vm_lock);
    memory_epoch::Mutation mutation;
    uint64_t end = addr + size;
    // Cut overlapping blocks.
    auto it = g_vm.lower_bound(addr);
    if (it != g_vm.begin()) {
        auto p = std::prev(it);
        if (p->second.addr + p->second.size > addr) it = p;
    }
    while (it != g_vm.end() && it->second.addr < end) {
        VmInfo b = it->second;
        it = g_vm.erase(it);
        if (b.addr < addr) g_vm[b.addr] = {b.addr, addr - b.addr, b.state, b.perm};
        if (b.addr + b.size > end) g_vm[end] = {end, b.addr + b.size - end, b.state, b.perm};
    }
    if (state != kMemFree) g_vm[addr] = {addr, size, state, perm};
}

VmInfo vm_query(uint64_t addr) {
    std::lock_guard lk(g_vm_lock);
    auto it = g_vm.upper_bound(addr);
    uint64_t gap_end = it == g_vm.end() ? kAddressSpaceBase + kAddressSpaceSize : it->first;
    if (it != g_vm.begin()) {
        auto p = std::prev(it);
        if (addr < p->second.addr + p->second.size) return p->second;
        uint64_t gap_start = p->second.addr + p->second.size;
        return {gap_start, gap_end - gap_start, kMemFree, 0};
    }
    uint64_t gap_start = addr < kAddressSpaceBase ? 0 : kAddressSpaceBase;
    if (addr < kAddressSpaceBase) gap_end = kAddressSpaceBase;
    return {gap_start, gap_end - gap_start, kMemFree, 0};
}

}  // namespace nx
