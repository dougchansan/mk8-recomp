// The console's own windows ("library applets": Mii editor, keyboard, error text, controller list). There are none on
// a PC: every one answers at once, as if the player had closed it, and the log names the one the game asked for. Only the
// Mii editor does something: a new save needs a Mii and asks again until there is one, so the player gets a standard one.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>

#include "ipc.h"

namespace nx {

namespace {

constexpr uint32_t kAmNoData = 0x480;         // am error 2
constexpr uint32_t kAmOutOfBounds = 0x3EE80;  // am error 503
constexpr uint32_t kMiiEditor = 0x12, kAppendMii = 1;
constexpr size_t kLargestStorage = 16 << 20;

using Bytes = std::shared_ptr<std::vector<uint8_t>>;

struct Storage : Service {
    Bytes blob;
    explicit Storage(Bytes b) : Service("IStorage"), blob(std::move(b)) {
        cmds[0] = [blob = blob](IpcCtx& c) {  // Open
            auto a = std::make_shared<Service>("IStorageAccessor");
            a->cmds[0] = [blob](IpcCtx& c) { c.push<int64_t>(int64_t(blob->size())); return 0u; };  // GetSize
            a->cmds[10] = [blob](IpcCtx& c) { return copy(*blob, c.arg<int64_t>(0), c.in_buf(0), true); };    // Write(offset)
            a->cmds[11] = [blob](IpcCtx& c) { return copy(*blob, c.arg<int64_t>(0), c.out_buf(0), false); };  // Read(offset)
            c.push_object(a);
            return 0u;
        };
    }
    static uint32_t copy(std::vector<uint8_t>& blob, int64_t offset, Buffer b, bool write) {
        if (offset < 0 || uint64_t(offset) > blob.size() || b.size > blob.size() - uint64_t(offset)) return kAmOutOfBounds;
        if (!b.size) return 0;
        void* guest = reinterpret_cast<void*>(b.addr);
        if (write) std::memcpy(blob.data() + offset, guest, b.size);
        else std::memcpy(guest, blob.data() + offset, b.size);
        return 0;
    }
};

struct Applet {
    uint32_t id = 0;
    std::deque<Bytes> in, out;
    std::shared_ptr<EventState> done = std::make_shared<EventState>(), output = std::make_shared<EventState>(), never = std::make_shared<EventState>();
};

const char* applet_name(uint32_t id) {
    switch (id) {
    case 0x0C: return "controllers";
    case 0x0E: return "error message";
    case 0x0F: return "network connection";
    case 0x10: return "choice of user";
    case 0x11: return "keyboard";
    case kMiiEditor: return "Mii editor";
    case 0x13: case 0x15: case 0x17: return "web page";
    case 0x14: return "shop";
    default: return "unknown";
    }
}

// What the window hands back when it is closed without a choice.
Bytes closed(uint32_t id) {
    auto r = std::make_shared<std::vector<uint8_t>>();
    const auto word = [&](size_t at, uint32_t v) { std::memcpy(r->data() + at, &v, 4); };
    switch (id) {
    case 0x0C: r->resize(12); (*r)[0] = 1; break;  // one controller, the first, result 0: go on with what is connected
    case 0x10: r->resize(0x18); word(0, 2); break;
    case 0x11: r->resize(0x7D8); word(0, 1); break;
    case kMiiEditor: r->resize(0x80); word(0, 1); word(4, ~0u); break;  // cancelled, no index
    default: return nullptr;
    }
    return r;
}

uint32_t event_handle(std::shared_ptr<EventState> st) {
    auto e = std::make_shared<KEvent>();
    e->state = std::move(st);
    return handle_add(e);
}

std::shared_ptr<Service> applet_accessor(uint32_t id) {
    auto a = std::make_shared<Applet>();
    a->id = id;
    auto s = std::make_shared<Service>("ILibraryAppletAccessor");
    const auto finish = [a](IpcCtx&) {
        a->done->signaled = true;
        notify_all();
        return 0u;
    };
    s->cmds[0] = [a](IpcCtx& c) { c.out_copy.push_back(event_handle(a->done)); return 0u; };  // GetAppletStateChangedEvent
    s->cmds[1] = [a](IpcCtx& c) { c.push<uint8_t>(a->done->signaled); return 0u; };            // IsCompleted
    s->cmds[10] = [a, finish](IpcCtx& c) {                                                      // Start
        std::string head;
        if (!a->in.empty()) {
            char hex[4];
            for (size_t i = 0; i < std::min<size_t>(32, a->in.back()->size()); i++) std::snprintf(hex, sizeof hex, "%02x", (*a->in.back())[i]), head += hex;
        }
        log("am: the game opened a system window (%s, %x; input %zu parts, last %zu bytes %s)", applet_name(a->id), a->id, a->in.size(),
            a->in.empty() ? size_t(0) : a->in.back()->size(), head.c_str());
        auto r = closed(a->id);
        uint32_t input[2] = {};  // the Mii editor's: version, mode
        if (!a->in.empty() && a->in.back()->size() >= sizeof input) std::memcpy(input, a->in.back()->data(), sizeof input);
        if (a->id == kMiiEditor && input[1] == kAppendMii) {
            native_mii_add_user();
            std::memset(r->data(), 0, 8);  // done, and it is the first in the list
        }
        if (r) a->out.push_back(std::move(r)), a->output->signaled = true;
        return finish(c);
    };
    s->cmds[20] = finish;                                 // RequestExit
    s->cmds[25] = finish;                                 // Terminate
    s->cmds[30] = [](IpcCtx&) { return 0u; };             // GetResult
    s->cmds[50] = [](IpcCtx&) { return 0u; };             // SetOutOfFocusApplicationSuspendingEnabled
    s->cmds[60] = [](IpcCtx&) { return 0u; };             // PresetLibraryAppletGpuTimeSliceZero
    for (uint32_t cmd : {100u, 103u})                     // PushInData, PushInteractiveInData
        s->cmds[cmd] = [a, cmd](IpcCtx& c) {
            auto st = c.in_services.empty() ? nullptr : std::dynamic_pointer_cast<Storage>(c.in_services[0]);
            if (!st) return 0xe401u;
            if (cmd == 100) a->in.push_back(st->blob);
            return 0u;
        };
    s->cmds[101] = [a](IpcCtx& c) {  // PopOutData
        if (a->out.empty()) return kAmNoData;
        c.push_object(std::make_shared<Storage>(a->out.front()));
        a->out.pop_front();
        a->output->signaled = !a->out.empty();
        return 0u;
    };
    s->cmds[104] = [](IpcCtx&) { return kAmNoData; };  // PopInteractiveOutData
    s->cmds[105] = [a](IpcCtx& c) { c.out_copy.push_back(event_handle(a->output)); return 0u; };  // GetPopOutDataEvent
    s->cmds[106] = [a](IpcCtx& c) { c.out_copy.push_back(event_handle(a->never)); return 0u; };   // GetPopInteractiveOutDataEvent
    return s;
}

}  // namespace

std::shared_ptr<Service> library_applet_creator() {
    auto s = std::make_shared<Service>("ILibraryAppletCreator");
    s->cmds[0] = [](IpcCtx& c) { c.push_object(applet_accessor(c.arg<uint32_t>(0))); return 0u; };  // CreateLibraryApplet(id, mode)
    s->cmds[1] = [](IpcCtx&) { return 0u; };                                                       // TerminateAllLibraryApplets
    s->cmds[2] = [](IpcCtx& c) { c.push<uint8_t>(0); return 0u; };                                 // AreAnyLibraryAppletsLeft
    s->cmds[10] = [](IpcCtx& c) {                                                                  // CreateStorage(size)
        const int64_t size = c.arg<int64_t>(0);
        if (size <= 0 || uint64_t(size) > kLargestStorage) return 0xe401u;
        c.push_object(std::make_shared<Storage>(std::make_shared<std::vector<uint8_t>>(size_t(size))));
        return 0u;
    };
    return s;
}

}  // namespace nx
