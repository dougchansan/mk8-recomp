#include "native_failure.h"
#include <exception>
#include <typeinfo>
// Windows host: memory, threads, time, files, the game window (F11 / Alt+Enter fullscreen), XInput + keyboard,
// XAudio2, the Vulkan loader and win32 surface, crash handler, hardware watchpoints (NX_WATCH) and main().
#include <algorithm>
#include <cctype>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <thread>

#include <windows.h>
#include <xaudio2.h>
#include <xinput.h>
#include <setupapi.h>
#include <string>
#include <vector>
#include <cwctype>

#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#include <vulkan/vulkan.h>

#include <nx/game.h>
#include <nx/runtime.h>

#include "kernel.h"
#include "pads_sdl.h"
#include "platform.h"
#include "native_exit_policy.h"
#include "native_exit_hooks.h"
#include "mk8_focus_policy.h"
#include "native_memory_epoch.h"

namespace nx {
HWND g_window = nullptr;
void boot();
}  // namespace nx

namespace nx::plat {

// ---- memory ---------------------------------------------------------------------------------------------------

bool reserve(uint64_t addr, uint64_t size) {
    memory_epoch::Mutation mutation;
    return VirtualAlloc(reinterpret_cast<void*>(addr), size, MEM_RESERVE, PAGE_NOACCESS) != nullptr;
}

bool commit(uint64_t addr, uint64_t size) {
    memory_epoch::Mutation mutation;
    uint64_t a = addr & ~0xFFFull, e = (addr + size + 0xFFF) & ~0xFFFull;
    return VirtualAlloc(reinterpret_cast<void*>(a), e - a, MEM_COMMIT, PAGE_READWRITE) != nullptr;
}

void decommit(uint64_t addr, uint64_t size) {
    memory_epoch::Mutation mutation;
    VirtualFree(reinterpret_cast<void*>(addr), size, MEM_DECOMMIT);
}

// ---- threads and time -----------------------------------------------------------------------------------------

struct ThreadStart {
    ThreadFn fn;
    void* arg;
};

static DWORD WINAPI thread_entry(void* p) {
    ThreadStart s = *static_cast<ThreadStart*>(p);
    delete static_cast<ThreadStart*>(p);
    try { s.fn(s.arg); }
    catch (...) { report_current_exception(); }
    return 0;
}

void start_thread(ThreadFn fn, void* arg, size_t stack_size) {
    auto* start=new ThreadStart{fn,arg};
    HANDLE thread=CreateThread(nullptr,stack_size,thread_entry,start,STACK_SIZE_PARAM_IS_A_RESERVATION,nullptr);
    if(!thread){const auto error=GetLastError();delete start;fatal("native thread creation failed (%lu)",error);}
    // The running thread owns its OS lifetime. This creation handle is not a
    // join handle and must not accumulate after each completed guest worker.
    CloseHandle(thread);
}

void exit_thread() { ExitThread(0); }
void exit_process(int code) {
    run_exit_hooks();  // background pipeline workers out of the driver first (native_exit_hooks.h)
    ExitProcess(UINT(native_exit_policy().process_status(uint32_t(code))));
}
void sleep_ns(int64_t ns) {
    if (ns <= 0) return;
    static const bool precise = [] {
        const char* e = std::getenv("NX_HIGH_RES_SLEEP");
        return !e || e[0] != '0';
    }();
    if (!precise) {
        std::this_thread::sleep_for(std::chrono::nanoseconds(ns));
        return;
    }
    const auto from = monotonic_ns();
    // Each calling thread owns its timer: concurrent audio/vsync/game waits
    // cannot reset or consume one another's signals. No busy waiting or global
    // timer-resolution change. Unsupported Windows versions use the old path.
    struct Timer {
        HANDLE handle = CreateWaitableTimerExW(nullptr, nullptr,
            CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);
        ~Timer() { if (handle) CloseHandle(handle); }
    };
    thread_local Timer timer;
    for (;;) {
        const auto elapsed = monotonic_ns() - from;
        if (elapsed >= uint64_t(ns)) return;
        const auto remaining = uint64_t(ns) - elapsed;
        LARGE_INTEGER due{};
        // Relative deadlines are negative 100 ns units. Round up so the wait
        // never intentionally shortens the caller's requested duration.
        due.QuadPart = -int64_t(remaining / 100 + (remaining % 100 != 0));
        if (!timer.handle || !SetWaitableTimer(timer.handle, &due, 0, nullptr, nullptr, FALSE) ||
            WaitForSingleObject(timer.handle, INFINITE) != WAIT_OBJECT_0) {
            const auto spent = monotonic_ns() - from;
            if (spent < uint64_t(ns))
                std::this_thread::sleep_for(std::chrono::nanoseconds(uint64_t(ns)-spent));
            return;
        }
        // Check QPC after waking; a premature signal rearms the remaining wait.
    }
}
void yield() { SwitchToThread(); }
void set_thread_name(const char* name) {
    if(!name)return;
    using SetDescription=HRESULT(WINAPI*)(HANDLE,PCWSTR);
    static const auto set=reinterpret_cast<SetDescription>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"SetThreadDescription"));
    if(!set)return;
    const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,name,-1,nullptr,0);
    if(count<=0)return;
    std::wstring wide(size_t(count),L'\0');
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,name,-1,wide.data(),count)==count)set(GetCurrentThread(),wide.c_str());
}
float default_render_scale() { return 1.0f; }
void release_window(void*) {}
uint64_t window_generation() { return 1; }
void audio_pause(bool) {}

std::string setting(const std::string& key) {
    std::string env = "NX_";
    for (char ch : key) env += char(std::toupper(static_cast<unsigned char>(ch)));
    const char* v = std::getenv(env.c_str());
    return v ? v : "";
}
uint64_t current_process_id() { return uint64_t(GetCurrentProcessId()); }
int64_t current_thread_id() { return int64_t(GetCurrentThreadId()); }
bool profile(const int64_t*, const uint64_t* const*, size_t, int, const std::string&) { return false; }

uint64_t monotonic_ns() {
    static const LARGE_INTEGER f = [] {
        LARGE_INTEGER x;
        QueryPerformanceFrequency(&x);
        return x;
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return uint64_t(double(t.QuadPart) * 1e9 / double(f.QuadPart));
}

// ---- files and output -----------------------------------------------------------------------------------------

FILE* fopen_utf8(const std::string& path, const char* mode) {
    std::wstring wp = std::filesystem::u8path(path).wstring();
    std::wstring wm(mode, mode + std::strlen(mode));
    return _wfopen(wp.c_str(), wm.c_str());
}
int64_t ftell64(FILE* f) { return _ftelli64(f); }
int fseek64(FILE* f, int64_t off, int origin) { return _fseeki64(f, off, origin); }
uint64_t read_at(FILE* f, int64_t off, void* buf, uint64_t size) {
    _lock_file(f);  // seek + read as one step for this FILE
    _fseeki64_nolock(f, off, SEEK_SET);
    uint64_t n = _fread_nolock(buf, 1, size, f);
    _unlock_file(f);
    return n;
}
bool make_dirs(const std::string& path) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(path), ec);
    return !ec;
}

void log_line(const char* line) { std::fprintf(stderr, "%s\n", line); }

std::string data_root() {
    const char* r = std::getenv("NX_DATA_ROOT");
    return r ? r : nx::game::kInfo.pc_data_root;
}

// ---- window ---------------------------------------------------------------------------------------------------

static std::wstring widen(const char* s) { return std::wstring(s, s + std::strlen(s)); }  // ASCII titles
// The game renders its swapchain at the render resolution; the window can be any size (the compositor scales).

static constexpr DWORD kWindowed = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
static bool g_fullscreen = false;
static WINDOWPLACEMENT g_placement{sizeof(WINDOWPLACEMENT)};

static void toggle_fullscreen(HWND h) {
    if (!g_fullscreen) {
        MONITORINFO mi{sizeof mi};
        GetWindowPlacement(h, &g_placement);
        GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTOPRIMARY), &mi);
        SetWindowLongW(h, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(h, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED);
    } else {
        SetWindowLongW(h, GWL_STYLE, kWindowed);
        SetWindowPlacement(h, &g_placement);
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
    g_fullscreen = !g_fullscreen;
}

static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
        case WM_SIZE:case WM_SHOWWINDOW:mk8_observe_display();break;
        case WM_CLOSE:
            if(native_exit_policy().request_close()){log("window closed");exit_process(0);}
            log("window close deferred by application exit lock");return 0;
        case WM_SETCURSOR:
            if (g_fullscreen && LOWORD(l) == HTCLIENT) {  // no pointer over the full-screen picture
                SetCursor(nullptr);
                return TRUE;
            }
            break;
        case WM_KEYDOWN:
            if (w == VK_F11) toggle_fullscreen(h);
            break;
        case WM_SYSKEYDOWN:
            if (w == VK_RETURN) {  // Alt+Enter
                toggle_fullscreen(h);
                return 0;
            }
            break;
        case WM_SYSCHAR:
            if (w == VK_RETURN) return 0;  // no beep
            break;
    }
    return DefWindowProcW(h, msg, w, l);
}

// The window lives on its own thread so its message loop keeps running whatever the game threads do.
static void window_thread(std::atomic<bool>* ready) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleW(nullptr);
    const std::wstring cls = widen(nx::game::kInfo.title) + L"Recomp";  // tools/capture.ps1 finds the window by it
    wc.lpszClassName = cls.c_str();
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    // The render resolution's aspect (NX_RESOLUTION, default 16:9), about 80% of the screen height, centred.
    unsigned rw = 16, rh = 9;
    if (const char* r = std::getenv("NX_RESOLUTION")) std::sscanf(r, "%ux%u", &rw, &rh);
    // NX_WINDOW_MONITOR=secondary|<n>: that monitor's work area instead of the primary screen.
    RECT area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (const char* want = std::getenv("NX_WINDOW_MONITOR")) {
        struct Pick {
            const char* want;
            int index = 0;
            bool found = false;
            RECT work{};
        } pick{want};
        EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL {
            auto& k = *reinterpret_cast<Pick*>(p);
            MONITORINFO mi{sizeof mi};
            GetMonitorInfoW(m, &mi);
            const bool primary = mi.dwFlags & MONITORINFOF_PRIMARY;
            const bool hit = std::strcmp(k.want, "secondary") == 0 ? !primary : std::atoi(k.want) == k.index;
            k.index++;
            if (hit && !k.found) k.found = true, k.work = mi.rcWork;
            return TRUE;
        }, reinterpret_cast<LPARAM>(&pick));
        if (pick.found) area = pick.work;
        log("window: NX_WINDOW_MONITOR=%s -> %s (%ld,%ld %ldx%ld)", want, pick.found ? "found" : "not found, primary",
            area.left, area.top, area.right - area.left, area.bottom - area.top);
    }
    int sh = area.bottom - area.top;
    int ch = std::max(540, sh * 8 / 10), cw = int(int64_t(ch) * rw / std::max(1u, rh));
    RECT r{0, 0, cw, ch};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    int w = r.right - r.left, h = r.bottom - r.top;
    int x = area.left + (area.right - area.left - w) / 2, y = area.top + (sh - h) / 2;
    // NX_HEADLESS: created hidden (the surface still needs a window), never brought to the front.
    const DWORD style = headless() ? (kWindowed & ~WS_VISIBLE) : kWindowed;
    const bool inactive=std::getenv("NX_SHOW_INACTIVE")!=nullptr;
    g_window = CreateWindowExW(inactive?WS_EX_NOACTIVATE:0,wc.lpszClassName, (widen(nx::game::kInfo.title) + L" (Switch recomp)  -  F11: fullscreen").c_str(), style,
                             std::max(int(area.left), x), std::max(int(area.top), y), w, h, nullptr, nullptr, wc.hInstance, nullptr);
    if (const char* f = std::getenv("NX_FULLSCREEN"); f && *f == '1' && !headless()) toggle_fullscreen(g_window);
    if (!headless()&&!inactive) SetForegroundWindow(g_window);
    // Controllers do not count as input for Windows: without this the screen turns off in the middle of a race.
    if (!headless()) SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
    *ready = true;
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
}

void* create_window() {
    if (!g_window) {
        static std::atomic<bool> ready{false};
        std::thread(window_thread, &ready).detach();
        while (!ready) Sleep(1);
    }
    return g_window;
}

bool window_minimized() { return g_window && IsIconic(g_window); }

void window_size(uint32_t& w, uint32_t& h) {
    RECT r{};
    if (g_window) GetClientRect(g_window, &r);
    w = uint32_t(r.right - r.left);
    h = uint32_t(r.bottom - r.top);
}

void screen_size(uint32_t& w, uint32_t& h) { window_size(w, h); }

// ---- input: controllers (pads_sdl.cpp or XInput) + keyboard ---------------------------------------------------------------------------

static bool key(int vk) { return g_window && GetForegroundWindow() == g_window && (GetAsyncKeyState(vk) & 0x8000); }

bool headless() {  // NX_HEADLESS (platform.h)
    static const bool on = std::getenv("NX_HEADLESS") != nullptr;
    return on;
}

// ---- input: wired Switch-layout USB pads (HID) ---------------------------------------------------------------------
// PowerA (VID 20D6) and HORI (VID 0F0D) wired pads are HID gamepads, not XInput devices. Their input report (after
// the report ID) is: u16 buttons (Y B A X L R ZL ZR - + LS RS Home Capture), a hat (0 up .. 7 up-left, 8+ none), then
// LX LY RX RY as bytes centred on 0x80 (Y down). hid.dll and setupapi.dll are loaded at run time; a reader thread
// keeps the newest report and reopens a pad plugged in later. NX_HID_PADS=0: off.

namespace {

std::atomic<uint64_t> g_hid_buttons{0};
std::atomic<uint32_t> g_hid_sticks{0x80808080u};  // LX LY RX RY, one byte each
std::atomic<bool> g_hid_live{false};

std::wstring find_switch_pad() {
    HMODULE hid = LoadLibraryW(L"hid.dll"), setup = LoadLibraryW(L"setupapi.dll");
    if (!hid || !setup) return {};
    using GetGuid = void(WINAPI*)(GUID*);
    using GetDevs = HANDLE(WINAPI*)(const GUID*, PCWSTR, HWND, DWORD);
    using EnumIf = BOOL(WINAPI*)(HANDLE, void*, const GUID*, DWORD, SP_DEVICE_INTERFACE_DATA*);
    using IfDetail = BOOL(WINAPI*)(HANDLE, SP_DEVICE_INTERFACE_DATA*, SP_DEVICE_INTERFACE_DETAIL_DATA_W*, DWORD, DWORD*, void*);
    using Destroy = BOOL(WINAPI*)(HANDLE);
    auto get_guid = reinterpret_cast<GetGuid>(GetProcAddress(hid, "HidD_GetHidGuid"));
    auto get_devs = reinterpret_cast<GetDevs>(GetProcAddress(setup, "SetupDiGetClassDevsW"));
    auto enum_if = reinterpret_cast<EnumIf>(GetProcAddress(setup, "SetupDiEnumDeviceInterfaces"));
    auto detail = reinterpret_cast<IfDetail>(GetProcAddress(setup, "SetupDiGetDeviceInterfaceDetailW"));
    auto destroy = reinterpret_cast<Destroy>(GetProcAddress(setup, "SetupDiDestroyDeviceInfoList"));
    if (!get_guid || !get_devs || !enum_if || !detail || !destroy) return {};
    GUID guid{};
    get_guid(&guid);
    HANDLE devs = get_devs(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devs == INVALID_HANDLE_VALUE) return {};
    std::wstring found;
    for (DWORD i = 0; found.empty(); i++) {
        SP_DEVICE_INTERFACE_DATA d{};
        d.cbSize = sizeof d;
        if (!enum_if(devs, nullptr, &guid, i, &d)) break;
        DWORD need = 0;
        detail(devs, &d, nullptr, 0, &need, nullptr);
        if (!need) continue;
        std::vector<uint8_t> buf(need);
        auto* det = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!detail(devs, &d, det, need, nullptr, nullptr)) continue;
        std::wstring path = det->DevicePath;
        std::wstring low = path;
        for (auto& ch : low) ch = wchar_t(towlower(ch));
        if (low.find(L"&ig_") != std::wstring::npos) continue;  // XInput's own HID face
        if (low.find(L"vid_20d6") != std::wstring::npos || low.find(L"vid_0f0d") != std::wstring::npos) found = path;
    }
    destroy(devs);
    return found;
}

void hid_pad_thread() {
    for (;;) {
        std::wstring path = find_switch_pad();
        HANDLE h = path.empty() ? INVALID_HANDLE_VALUE
                                : CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                              OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            continue;
        }
        log("input: wired Switch-layout pad opened (HID)");
        uint8_t r[64];
        DWORD got = 0;
        while (ReadFile(h, r, sizeof r, &got, nullptr) && got >= 8) {
            const uint8_t* q = got >= 9 ? r + 1 : r;  // skip the report ID when there is one
            const uint32_t b = q[0] | (q[1] << 8);
            static constexpr uint64_t bit[14] = {kY, kB, kA, kX, kL, kR, kZL, kZR, kMinus, kPlus, kStickL, kStickR, 0, 0};
            uint64_t out = 0;
            for (int k = 0; k < 14; k++)
                if (b & (1u << k)) out |= bit[k];
            static constexpr uint64_t hat[8] = {kUp, kUp | kRight, kRight, kDown | kRight, kDown, kDown | kLeft, kLeft,
                                                kUp | kLeft};
            if (q[2] < 8) out |= hat[q[2]];
            g_hid_buttons.store(out, std::memory_order_relaxed);
            g_hid_sticks.store(uint32_t(q[3]) | uint32_t(q[4]) << 8 | uint32_t(q[5]) << 16 | uint32_t(q[6]) << 24,
                               std::memory_order_relaxed);
            g_hid_live.store(true, std::memory_order_release);
        }
        g_hid_live.store(false, std::memory_order_release);
        g_hid_buttons.store(0);
        CloseHandle(h);
        log("input: wired Switch-layout pad closed");
    }
}

void read_hid_pad(PadState& p) {
    static const bool on = [] {
        const char* e = std::getenv("NX_HID_PADS");
        if (e && e[0] == '0') return false;
        std::thread(hid_pad_thread).detach();
        return true;
    }();
    if (!on || !g_hid_live.load(std::memory_order_acquire)) return;
    p.buttons |= g_hid_buttons.load(std::memory_order_relaxed);
    const uint32_t s = g_hid_sticks.load(std::memory_order_relaxed);
    auto axis = [](uint32_t v, bool flip) {  // 0..255 around 0x80 -> -32767..32767, small dead zone
        int a = int(v & 0xFF) - 128;
        if (a > -16 && a < 16) return 0;
        a = std::max(-127, a) * kStickMax / 127;
        return flip ? -a : a;
    };
    if (int v = axis(s, false)) p.lx = v;
    if (int v = axis(s >> 8, true)) p.ly = v;
    if (int v = axis(s >> 16, false)) p.rx = v;
    if (int v = axis(s >> 24, true)) p.ry = v;
}

}  // namespace

// NX_INPUT_SHM=<name>: a pad written by a test driver into the shared memory "Local\<name>", read without focus:
// struct { u32 magic 'NXPD'; u32 sequence; u64 NpadButton bits; s32 lx, ly, rx, ry (-32767..32767) }.
void read_shm_pad(PadState& p) {
    struct Shared {
        uint32_t magic, sequence;
        uint64_t buttons;
        int32_t lx, ly, rx, ry;
    };
    static const Shared* shared = [] {
        const char* name = std::getenv("NX_INPUT_SHM");
        if (!name || !*name) return static_cast<const Shared*>(nullptr);
        const std::string full = std::string("Local\\") + name;
        HANDLE m = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), full.c_str());
        if (!m) return static_cast<const Shared*>(nullptr);
        log("input: shared-memory pad %s", full.c_str());
        return static_cast<const Shared*>(MapViewOfFile(m, FILE_MAP_READ, 0, 0, sizeof(Shared)));
    }();
    if (!shared || shared->magic != 0x4450584eu) return;  // 'NXPD'
    p.buttons |= shared->buttons;
    if (shared->lx) p.lx = shared->lx;
    if (shared->ly) p.ly = shared->ly;
    if (shared->rx) p.rx = shared->rx;
    if (shared->ry) p.ry = shared->ry;
}

// NX_INPUT_SHM8=<name>: Local\<name> holds {u32 magic 'NXP8', u32 sequence, Pad pads[8]} with Pad = {u64 buttons;
// s32 lx, ly, rx, ry}. A test driver presses buttons for each local player; player 1 also keeps every other source.
void read_shm8_pad(unsigned player, PadState& p) {
    struct Pad { uint64_t buttons; int32_t lx, ly, rx, ry; };
    struct Shared { uint32_t magic, sequence; Pad pads[8]; };
    static const Shared* shared = [] {
        const char* name = std::getenv("NX_INPUT_SHM8");
        if (!name || !*name) return static_cast<const Shared*>(nullptr);
        const std::string full = std::string("Local\\") + name;
        HANDLE m = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), full.c_str());
        if (!m) return static_cast<const Shared*>(nullptr);
        log("input: eight-pad shared memory %s", full.c_str());
        return static_cast<const Shared*>(MapViewOfFile(m, FILE_MAP_READ, 0, 0, sizeof(Shared)));
    }();
    if (!shared || shared->magic != 0x3850584eu || player >= 8) return;  // 'NXP8'
    const Pad& s = shared->pads[player];
    p.buttons |= s.buttons;
    if (s.lx) p.lx = s.lx;
    if (s.ly) p.ly = s.ly;
    if (s.rx) p.rx = s.rx;
    if (s.ry) p.ry = s.ry;
}

static void read_xinput(DWORD slot, PadState& p);
void read_pad_keyboard_and_rest(PadState& p);

// Real controllers: SDL when it is built in, else XInput's four. NX_HID_PADS=0 (test runs): XInput only.
static bool sdl_pads() {
#ifdef NX_SDL_PADS
    static const bool on = [] {
        const char* e = std::getenv("NX_HID_PADS");
        if (e && e[0] == '0') return false;
        if (std::getenv("NX_VIRTUAL_PADS")) sdl_pads_virtual_source(read_shm8_pad);
        return true;
    }();
    return on && !sdl_pads_failed();
#else
    return false;
#endif
}

static void read_controller(unsigned player, PadState& p) {
#ifdef NX_SDL_PADS
    if (sdl_pads()) {
        static const bool simulated = std::getenv("NX_VIRTUAL_PADS") != nullptr;
        sdl_pad_read(player, p);
        if (!simulated) read_shm8_pad(player, p);  // simulated controllers press these buttons themselves
        return;
    }
#endif
    if (player < 4) read_xinput(player, p);
    read_shm8_pad(player, p);
}

void read_pad_player(unsigned player, PadState& p) {
    if (player >= 1) read_controller(player, p);
}

void read_pad(PadState& p) {
    read_controller(0, p);
    read_pad_keyboard_and_rest(p);
}

static void read_xinput(DWORD slot, PadState& p) {
    XINPUT_STATE xs{};
    if (XInputGetState(slot, &xs) == ERROR_SUCCESS) {
        const auto& g = xs.Gamepad;
        if (g.wButtons & XINPUT_GAMEPAD_B) p.buttons |= kA;  // Nintendo layout
        if (g.wButtons & XINPUT_GAMEPAD_A) p.buttons |= kB;
        if (g.wButtons & XINPUT_GAMEPAD_Y) p.buttons |= kX;
        if (g.wButtons & XINPUT_GAMEPAD_X) p.buttons |= kY;
        if (g.wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) p.buttons |= kL;
        if (g.wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER) p.buttons |= kR;
        if (g.bLeftTrigger > 100) p.buttons |= kZL;
        if (g.bRightTrigger > 100) p.buttons |= kZR;
        if (g.wButtons & XINPUT_GAMEPAD_START) p.buttons |= kPlus;
        if (g.wButtons & XINPUT_GAMEPAD_BACK) p.buttons |= kMinus;
        if (g.wButtons & XINPUT_GAMEPAD_LEFT_THUMB) p.buttons |= kStickL;
        if (g.wButtons & XINPUT_GAMEPAD_RIGHT_THUMB) p.buttons |= kStickR;
        if (g.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) p.buttons |= kLeft;
        if (g.wButtons & XINPUT_GAMEPAD_DPAD_UP) p.buttons |= kUp;
        if (g.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) p.buttons |= kRight;
        if (g.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) p.buttons |= kDown;
        auto dz = [](int v) { return (v > -7849 && v < 7849) ? 0 : std::max(-kStickMax, std::min(kStickMax, v)); };
        p.lx = dz(g.sThumbLX);
        p.ly = dz(g.sThumbLY);
        p.rx = dz(g.sThumbRX);
        p.ry = dz(g.sThumbRY);
    }
}

void read_pad_keyboard_and_rest(PadState& p) {
    // Keyboard: WASD / arrows move, Space A, Shift B (dash), J X, K Y, Q/E L/R, Z/C ZL/ZR, Enter +, Esc -.
    if (key('A') || key(VK_LEFT)) p.lx = -kStickMax;
    if (key('D') || key(VK_RIGHT)) p.lx = kStickMax;
    if (key('W') || key(VK_UP)) p.ly = kStickMax;
    if (key('S') || key(VK_DOWN)) p.ly = -kStickMax;
    if (key(VK_SPACE)) p.buttons |= kA;
    if (key(VK_SHIFT)) p.buttons |= kB;
    if (key('J')) p.buttons |= kX;
    if (key('K')) p.buttons |= kY;
    if (key('Q')) p.buttons |= kL;
    if (key('E')) p.buttons |= kR;
    if (key('Z')) p.buttons |= kZL;
    if (key('C')) p.buttons |= kZR;
    if (key(VK_RETURN)) p.buttons |= kPlus;
    if (key(VK_ESCAPE)) p.buttons |= kMinus;
    if (!sdl_pads()) read_hid_pad(p);  // SDL knows those controllers too
    read_shm_pad(p);
    input_script(p);  // NX_INPUT_SCRIPT (input_script.cpp): unattended runs
}

// ---- audio: XAudio2 -------------------------------------------------------------------------------------------

namespace {

std::atomic<uint32_t> g_queued{0};
std::atomic<uint64_t> g_audio_submitted{0},g_audio_completed{0};
std::atomic<HRESULT> g_audio_error{S_OK};
AudioDone g_done = nullptr;

struct Voice : IXAudio2VoiceCallback {
    void STDMETHODCALLTYPE OnBufferEnd(void* ctx) noexcept override {
        auto* p = static_cast<std::pair<void*, std::vector<uint8_t>>*>(ctx);
        g_queued--;
        g_audio_completed.fetch_add(1,std::memory_order_relaxed);
        g_done(p->first);
        delete p;
    }
    void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) noexcept override {}
    void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() noexcept override {}
    void STDMETHODCALLTYPE OnStreamEnd() noexcept override {}
    void STDMETHODCALLTYPE OnBufferStart(void*) noexcept override {}
    void STDMETHODCALLTYPE OnLoopEnd(void*) noexcept override {}
    void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT error) noexcept override {g_audio_error.store(error,std::memory_order_release);}
};

IXAudio2* g_xa = nullptr;
IXAudio2SourceVoice* g_voice = nullptr;
Voice g_callback;

}  // namespace

bool audio_open(AudioDone done) {
    if(!done)return false;
    if(g_voice)return done==g_done;
    const auto* silent=std::getenv("NX_MUTED_AUDIO_DEVICE");
    const bool muted_device=silent&&silent[0]=='1';
    // Preserve ordinary muted/headless runs; the explicit device test remains silent.
    if(headless()||(std::getenv("NX_MUTE")&&!muted_device))return false;
    CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    IXAudio2* engine=nullptr;IXAudio2MasteringVoice* master=nullptr;IXAudio2SourceVoice* voice=nullptr;
    auto fail=[&](const char* operation,HRESULT error) {
        log("audio: XAudio2 %s failed HRESULT=%08lx",operation,static_cast<unsigned long>(error));
        if(voice)voice->DestroyVoice();if(master)master->DestroyVoice();if(engine)engine->Release();
        return false;
    };
    HRESULT result=XAudio2Create(&engine,0,XAUDIO2_DEFAULT_PROCESSOR);
    if(FAILED(result))return fail("create",result);
    result=engine->CreateMasteringVoice(&master);
    if(FAILED(result))return fail("mastering voice",result);
    WAVEFORMATEX format{};format.wFormatTag=WAVE_FORMAT_PCM;format.nChannels=2;format.nSamplesPerSec=48000;
    format.wBitsPerSample=16;format.nBlockAlign=4;format.nAvgBytesPerSec=48000*4;
    result=engine->CreateSourceVoice(&voice,&format,0,2.0f,&g_callback);
    if(FAILED(result))return fail("source voice",result);
    if(muted_device) {
        result=voice->SetVolume(0.0f);
        if(FAILED(result))return fail("silent volume",result);
    }
    float gain=1.0f;voice->GetVolume(&gain);
    if(muted_device&&gain!=0.0f)return fail("silent volume verification",E_FAIL);
    g_audio_error.store(S_OK,std::memory_order_release);
    result=voice->Start();if(FAILED(result))return fail("start",result);
    g_done=done;g_xa=engine;g_voice=voice;
    log("audio: native XAudio2 device opened 48000Hz stereo s16, voice gain=%.3f muted-device=%u",gain,unsigned(muted_device));
    return true;
}

bool audio_submit(const void* data,size_t bytes,void* ctx) {
    if(!g_voice||!data||!bytes||(bytes%4)||bytes>XAUDIO2_MAX_BUFFER_BYTES)return false;
    const auto error=g_audio_error.load(std::memory_order_acquire);
    if(FAILED(error)){log("audio: XAudio2 voice error HRESULT=%08lx",static_cast<unsigned long>(error));return false;}
    auto* packet=new std::pair<void*,std::vector<uint8_t>>(
        ctx,std::vector<uint8_t>(static_cast<const uint8_t*>(data),static_cast<const uint8_t*>(data)+bytes));
    XAUDIO2_BUFFER buffer{};buffer.AudioBytes=UINT32(bytes);buffer.pAudioData=packet->second.data();buffer.pContext=packet;
    g_queued.fetch_add(1,std::memory_order_relaxed);
    const auto result=g_voice->SubmitSourceBuffer(&buffer);
    if(FAILED(result)) {
        g_queued.fetch_sub(1,std::memory_order_relaxed);delete packet;
        log("audio: XAudio2 submit failed HRESULT=%08lx",static_cast<unsigned long>(result));
        return false;
    }
    const auto submitted=g_audio_submitted.fetch_add(1,std::memory_order_relaxed)+1;
    if(submitted==1||submitted%2000==0)
        log("audio: native XAudio2 submitted=%llu completed=%llu queued=%u",
            (unsigned long long)submitted,(unsigned long long)g_audio_completed.load(std::memory_order_relaxed),g_queued.load());
    return true;
}

uint32_t audio_queued() { return g_queued; }

// ---- Vulkan ---------------------------------------------------------------------------------------------------

void* vulkan_get_instance_proc_addr() {
    HMODULE m = LoadLibraryW(L"vulkan-1.dll");
    return m ? reinterpret_cast<void*>(GetProcAddress(m, "vkGetInstanceProcAddr")) : nullptr;
}

const char* vulkan_surface_extension() { return VK_KHR_WIN32_SURFACE_EXTENSION_NAME; }

int vulkan_create_surface(void* instance, void* native_window, uint64_t* surface, void* gipa) {
    auto create = reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(
        reinterpret_cast<PFN_vkGetInstanceProcAddr>(gipa)(static_cast<VkInstance>(instance), "vkCreateWin32SurfaceKHR"));
    VkWin32SurfaceCreateInfoKHR ci{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    ci.hinstance = GetModuleHandleW(nullptr);
    ci.hwnd = static_cast<HWND>(native_window);
    VkSurfaceKHR s = VK_NULL_HANDLE;
    VkResult r = create(static_cast<VkInstance>(instance), &ci, nullptr, &s);
    *surface = reinterpret_cast<uint64_t>(s);
    return r;
}

}  // namespace nx::plat

// ---- crash handler, watchpoints, entry --------------------------------------------------------------------------

namespace {

// NX_WATCH=<hex address>: hardware write watchpoint (DR0, 8 bytes) on the main thread; each write (up to 30) logs
// the host module/offset and the guest context.
uint64_t g_watch = 0;

void arm_watch(HANDLE thread) {
    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    GetThreadContext(thread, &ctx);
    ctx.Dr0 = g_watch;
    ctx.Dr7 = (1ull << 0) | (1ull << 16) | (3ull << 18);  // L0, R/W0 = write, LEN0 = 8 bytes
    SetThreadContext(thread, &ctx);
}

void dump_guest(nx::CPU& c) {
    using namespace nx;
    log("  guest lr %s  sp %llx  tpidr %llx  tpidrro %llx", describe(c.x[30]).c_str(), (unsigned long long)c.x[31],
        (unsigned long long)c.tpidr, (unsigned long long)c.tpidrro);
    for (int k = 0; k < 32; k += 4)
        log("  x%-2d %016llx %016llx %016llx %016llx", k, (unsigned long long)c.x[k], (unsigned long long)c.x[k + 1],
            (unsigned long long)c.x[k + 2], (unsigned long long)c.x[k + 3]);
    backtrace(c);
}

// NX_CRASH_OBJECTS=1: what the guest registers point to, and the texts one and two pointers further (names of models and
// files). Off by default: it is the game's memory. Read through the kernel, so a bad pointer is only a failed read.
void dump_guest_objects(const nx::CPU& c) {
    const char* on = std::getenv("NX_CRASH_OBJECTS");
    if (!on || on[0] != '1') return;
    auto read = [](uint64_t at, void* to, size_t size) {
        SIZE_T got = 0;
        return at >= 0x10000 && at < (1ull << 47) && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(at), to, size, &got) && got == size;
    };
    auto text = [&](uint64_t at) {
        char b[64]{};
        std::string out;
        if (!read(at, b, sizeof b - 1)) return out;
        for (const char* q = b; *q >= 32 && *q < 127; q++) out += *q;
        return out.size() >= 4 ? out : std::string();
    };
    for (int k = 0; k <= 31; k++) {
        uint64_t w[48];
        if (!read(c.x[k] & ~7ull, w, sizeof w)) continue;
        nx::log("  object x%d %llx: first word %s", k, (unsigned long long)c.x[k], nx::describe(w[0]).c_str());
        for (int row = 0; row < 48; row += 6)
            nx::log("    +%03x %016llx %016llx %016llx %016llx %016llx %016llx", row * 8, (unsigned long long)w[row], (unsigned long long)w[row + 1],
                    (unsigned long long)w[row + 2], (unsigned long long)w[row + 3], (unsigned long long)w[row + 4], (unsigned long long)w[row + 5]);
        for (int i = 0; i < 48; i++) {
            if (const std::string t = text(w[i]); !t.empty()) nx::log("    +%03x -> \"%s\"", i * 8, t.c_str());
            uint64_t v[24];
            if (!read(w[i] & ~7ull, v, sizeof v)) continue;
            for (int j = 0; j < 24; j++)
                if (const std::string t = text(v[j]); !t.empty()) nx::log("    +%03x -> +%03x -> \"%s\"", i * 8, j * 8, t.c_str());
        }
    }
}

uint64_t exe_va(void* p) { return uint64_t(p) - uint64_t(GetModuleHandleW(nullptr)) + 0x140000000ull; }

LONG WINAPI watch_handler(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !g_watch) return EXCEPTION_CONTINUE_SEARCH;
    nx::log("WATCH: %llx written (now %llx) at %s.exe+%llx (tools/symbolize.py)", (unsigned long long)g_watch,
            (unsigned long long)nx::ld<uint64_t>(g_watch), nx::game::kInfo.id, (unsigned long long)exe_va(e->ExceptionRecord->ExceptionAddress));
    if(auto* cpu=nx::try_current_cpu())dump_guest(*cpu);else nx::log("CRASH: no guest CPU on this host thread");
    static int hits = 0;
    if (++hits >= 30) e->ContextRecord->Dr7 = 0;
    return EXCEPTION_CONTINUE_EXECUTION;
}

// "<module>+<offset>" for a host code address; our own exe as the linker's VA (tools/symbolize.py reads the map).
std::string host_where(uint64_t pc) {
    HMODULE m = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(pc), &m))
        return "?";
    char b[MAX_PATH + 32];
    if (m == GetModuleHandleW(nullptr)) {
        std::snprintf(b, sizeof b, "%s.exe+%llx", nx::game::kInfo.id, (unsigned long long)exe_va(reinterpret_cast<void*>(pc)));
        return b;
    }
    char path[MAX_PATH] = "?";
    GetModuleFileNameA(m, path, MAX_PATH);
    const char* name = std::max(std::strrchr(path, '\\'), std::strrchr(path, '/'));
    std::snprintf(b, sizeof b, "%s+%llx", name ? name + 1 : path, (unsigned long long)(pc - uint64_t(m)));
    return b;
}

// The host call stack at the fault, unwound from its context with the x64 unwind tables.
void host_backtrace(const CONTEXT& at) {
    CONTEXT c = at;
    for (int k = 0; k < 16 && c.Rip; k++) {
        nx::log("  host #%-2d %s", k, host_where(c.Rip).c_str());
        DWORD64 base = 0;
        PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
        if (!f) {  // a leaf function: the return address is at rsp
            c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp);
            c.Rsp += 8;
            continue;
        }
        void* handler_data = nullptr;
        DWORD64 frame = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &handler_data, &frame, nullptr);
    }
}

LONG WINAPI crash_handler(EXCEPTION_POINTERS* e) {
    auto* r = e->ExceptionRecord;
    uint64_t info = r->NumberParameters > 1 ? r->ExceptionInformation[1] : 0;
    nx::log("CRASH: exception %08lx at %s (tools/symbolize.py for the exe), data address %llx", r->ExceptionCode,
            host_where(uint64_t(r->ExceptionAddress)).c_str(), (unsigned long long)info);
    host_backtrace(*e->ContextRecord);
    if(auto* cpu=nx::try_current_cpu())dump_guest(*cpu);else nx::log("CRASH: no guest CPU on this host thread");
    nx::log_recent_files();
    if (auto* cpu = nx::try_current_cpu()) dump_guest_objects(*cpu);
    nx::log("CRASH: diagnostic report complete");
    return EXCEPTION_EXECUTE_HANDLER;
}

}  // namespace

// NX_THROW_TRACE=1: log the host call stack of every C++ throw that is not a guest longjmp (first chance).
LONG WINAPI throw_tracer(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != 0xE06D7363) return EXCEPTION_CONTINUE_SEARCH;
    void* frames[24];
    USHORT n = RtlCaptureStackBackTrace(0, 24, frames, nullptr);
    std::string s = "C++ throw, host stack:";
    for (USHORT k = 0; k < n; k++) {
        char b[32];
        std::snprintf(b, sizeof b, " %llx", (unsigned long long)exe_va(frames[k]));
        s += b;
    }
    nx::log("%s", s.c_str());
    return EXCEPTION_CONTINUE_SEARCH;
}

namespace nx::plat {
[[noreturn]] void report_current_exception() {
    const auto failure=std::current_exception();
    try { if(failure)std::rethrow_exception(failure); }
    catch(const nx::LongJmp& jump) {
        nx::fatal("unhandled native thread longjmp buffer=%llx",(unsigned long long)jump.buf);
    }
    catch(const std::exception& error) {
        nx::log("CRASH: unhandled C++ exception on thread %lu, type=%s: %s",GetCurrentThreadId(),typeid(error).name(),error.what());
        CONTEXT context{};RtlCaptureContext(&context);host_backtrace(context);
        if(auto* cpu=nx::try_current_cpu())dump_guest(*cpu);else nx::log("CRASH: no guest CPU on this host thread");
        nx::fatal("unhandled native C++ exception: %s",error.what());
    }
    catch(...) { nx::fatal("unhandled non-standard native thread exception"); }
    nx::fatal("native thread termination without an active exception");
}
void install_failure_handlers() {
    std::set_terminate(report_current_exception);
    SetUnhandledExceptionFilter(crash_handler);
}
}

int platform_entry() {
    nx::plat::start_memory_guard();  // before anything can grow: a leak must never freeze the machine (memguard_win.cpp)
    nx::plat::install_failure_handlers();
    if (const char* t = std::getenv("NX_THROW_TRACE"); t && *t == '1') AddVectoredExceptionHandler(1, throw_tracer);
    if (const char* w = std::getenv("NX_WATCH")) {
        g_watch = std::strtoull(w, nullptr, 16);
        AddVectoredExceptionHandler(1, watch_handler);
        arm_watch(GetCurrentThread());
        nx::log("watching writes to %llx", (unsigned long long)g_watch);
    }
    try {
        nx::boot();
    } catch (const nx::LongJmp& j) {
        nx::fatal("longjmp to buffer %llx with no setjmp frame", (unsigned long long)j.buf);
    } catch (const std::exception& e) {
        nx::fatal("host exception: %s", e.what());
    }
    return 0;
}
