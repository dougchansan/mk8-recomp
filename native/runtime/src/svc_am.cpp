// am services (appletOE): application proxy, focus/operation-mode state, launch parameters.
#include <cstdlib>
#include <algorithm>
#include <deque>

#include "ipc.h"
#include "mk8_window_controller.h"
#include "mk8_focus_policy.h"
#include "native_exit_policy.h"
#include "platform.h"
#include "language.h"
#include "native_control_metadata.h"
#include <fstream>
#include "win_compat.h"

namespace nx {

namespace {

constexpr uint32_t kAmNoMessage = 0x680;  // am error 3
constexpr uint32_t kMsgFocusStateChanged = 15;
constexpr uint32_t kMsgOperationModeChanged = 30;
constexpr uint32_t kMsgPerformanceModeChanged = 31;

struct AppletState {
    std::mutex messages_mutex;bool operation_notifications=false,performance_notifications=false,restart_notifications=false;
    std::deque<uint32_t> messages{kMsgFocusStateChanged, kMsgOperationModeChanged, kMsgPerformanceModeChanged};
    std::shared_ptr<EventState> message_event = std::make_shared<EventState>();
};

AppletState& applet() {
    static AppletState s;
    static const bool bound=[] {mk8_focus_notification([] {auto& a=applet();{std::lock_guard guard(a.messages_mutex);a.messages.push_back(kMsgFocusStateChanged);a.message_event->signaled=true;}notify_all();});return true;}();
    (void)bound;return s;
}

uint32_t event_handle(std::shared_ptr<EventState> st) {
    auto e = std::make_shared<KEvent>();
    e->state = std::move(st);
    return handle_add(e);
}

std::shared_ptr<Service> svc(const char* name, std::function<void(Service&)> setup) {
    auto s = std::make_shared<Service>(name);
    setup(*s);
    return s;
}

std::shared_ptr<Service> common_state_getter() {
    return svc("ICommonStateGetter", [](Service& s) {
        s.cmds[0] = [](IpcCtx& c) {  // GetEventHandle
            auto& state=applet();std::lock_guard guard(state.messages_mutex);
            state.message_event->signaled = !state.messages.empty();
            c.out_copy.push_back(event_handle(applet().message_event));
            return 0u;
        };
        s.cmds[1] = [](IpcCtx& c) {  // ReceiveMessage
            auto& a = applet();std::lock_guard guard(a.messages_mutex);
            if (a.messages.empty()) {
                a.message_event->signaled = false;
                return kAmNoMessage;
            }
            c.push<uint32_t>(a.messages.front());
            a.messages.pop_front();
            if (a.messages.empty()) a.message_event->signaled = false;
            return 0u;
        };
        // NX_HANDHELD=1: handheld mode, so the game renders for 1280x720 (a lighter GPU load) instead of docked 1080p.
        static const bool handheld = std::getenv("NX_HANDHELD") != nullptr;
        s.cmds[5] = [](IpcCtx& c) { c.push<uint8_t>(handheld ? 0 : 1); return 0u; };   // GetOperationMode
        s.cmds[6] = [](IpcCtx& c) { c.push<uint32_t>(handheld ? 0 : 1); return 0u; };  // GetPerformanceMode
        s.cmds[9] = [](IpcCtx& c) { c.push<uint8_t>(mk8_logical_focus()); return 0u; }; // Native SingleApplication logical focus
        // SetCpuBoostMode(CpuBoostMode): Wonder asks for the boost around every load. A PC has no clock to raise, so
        // the request is taken and dropped (no output). Same answer as the generic stub, without its log line.
        s.cmds[66] = [](IpcCtx&) { return 0u; };
        // NX_RENDER_RES=<w>x<h>: the size the game renders at, while it stays docked (a resolution scale: the game sizes
        // its window textures and targets from this answer; the present step stretches the picture to the window).
        static const std::pair<uint32_t, uint32_t> res = [] {
            uint32_t w = handheld ? 1280 : 1920, h = handheld ? 720 : 1080, rw = 0, rh = 0;
            if (const char* e = std::getenv("NX_RENDER_RES"); e && std::sscanf(e, "%ux%u", &rw, &rh) == 2 && rw >= 320 && rh >= 180)
                w = rw, h = rh;
            return std::pair<uint32_t, uint32_t>{w, h};
        }();
        s.cmds[60] = [](IpcCtx& c) {  // GetDefaultDisplayResolution
            c.push<uint32_t>(res.first);
            c.push<uint32_t>(res.second);
            return 0u;
        };
        s.cmds[61] = [](IpcCtx& c) {  // GetDefaultDisplayResolutionChangeEvent
            c.out_copy.push_back(event_handle(std::make_shared<EventState>()));
            return 0u;
        };
    });
}

std::shared_ptr<Service> self_controller() {
    return svc("ISelfController", [](Service& s) {
        s.cmds[1]=[](IpcCtx& c){if(c.in_size||!c.a.empty()||!c.b.empty()||!c.x.empty()||!c.c.empty())return 0xe401u;c.commit_reply=[]{if(native_exit_policy().lock_exit())plat::exit_process(0);log("am: native exit lock committed");};return 0u;};
        s.cmds[2]=[](IpcCtx& c){if(c.in_size||!c.a.empty()||!c.b.empty()||!c.x.empty()||!c.c.empty())return 0xe401u;c.commit_reply=[]{if(native_exit_policy().unlock_exit())plat::exit_process(0);log("am: native exit unlock committed");};return 0u;};
        for(uint32_t command:{11u,12u,14u})s.cmds[command]=[command](IpcCtx& c){
            if((c.in_size!=1&&c.in_size!=4)||!c.in||c.in[0]>1||!c.a.empty()||!c.b.empty()||!c.x.empty()||!c.c.empty())return 0xe401u;
            if(std::any_of(c.in+1,c.in+c.in_size,[](uint8_t b){return b!=0;}))return 0xe401u;
            const bool enabled=c.in[0]!=0;c.commit_reply=[command,enabled]{auto& a=applet();{std::lock_guard guard(a.messages_mutex);auto& field=command==11?a.operation_notifications:command==12?a.performance_notifications:a.restart_notifications;const bool changed=field!=enabled;field=enabled;if(changed&&enabled&&command!=14){a.messages.push_back(command==11?kMsgOperationModeChanged:kMsgPerformanceModeChanged);a.message_event->signaled=true;}}notify_all();log("am: native mode notification command=%u enabled=%u",command,unsigned(enabled));};return 0u;
        };
        s.cmds[13]=mk8_prepare_focus;
        s.cmds[16]=mk8_prepare_focus;
        s.cmds[40] = [](IpcCtx& c) { c.push<uint64_t>(1); return 0u; };  // CreateManagedDisplayLayer
        s.cmds[0] = [](IpcCtx& c) { c.commit_reply=[]{plat::exit_process(0);};return 0u; }; // Native process exit after reply.
        s.cmds[62] = [](IpcCtx&) { return 0u; };                            // SetIdleTimeDetectionExtension
        s.cmds[9] = [](IpcCtx& c) {  // GetLibraryAppletLaunchableEvent: always (svc_applets.cpp)
            auto launchable = std::make_shared<EventState>();
            launchable->signaled = true;
            c.out_copy.push_back(event_handle(std::move(launchable)));
            return 0u;
        };
        for (uint32_t cmd : {19u, 50u, 71u, 110u})                           // AccumulatedSuspendedTickChangedEvent etc.
            s.cmds[cmd] = [](IpcCtx& c) {
                c.out_copy.push_back(event_handle(std::make_shared<EventState>()));
                return 0u;
            };
    });
}

std::shared_ptr<Service> window_controller() {return mk8_window_controller();}

std::shared_ptr<Service> application_functions() {
    return svc("IApplicationFunctions", [](Service& s) {
        s.cmds[1] = [](IpcCtx& c) {  // PopLaunchParameter(kind): the preselected user, once
            static bool popped = false;
            if (c.arg<uint32_t>(0) != 2 || popped) return 0x2A80u;
            popped = true;
            c.push_object(preselected_user_storage());
            return 0u;
        };
        s.cmds[20] = [](IpcCtx& c) { c.push<uint64_t>(0); return 0u; };  // EnsureSaveData
        s.cmds[21] = [](IpcCtx& c) {                                      // GetDesiredLanguage
            uint64_t code = desired_language();
            char tag[9] = {0};
            std::memcpy(tag, &code, 8);
            log("am: desired language = %s", tag);
            c.push<uint64_t>(code);
            return 0u;
        };
        s.cmds[22] = [](IpcCtx& c) { // SetTerminateResult(u32): recorded process outcome, not an exit request.
            if(!c.in||(c.in_size!=4&&c.in_size!=8)||!c.a.empty()||!c.b.empty()||!c.x.empty()||!c.c.empty()||!c.in_copy.empty()||!c.in_move.empty()||!c.in_objects.empty()||c.pid||c.send_pid)return 0xe401u;
            if(c.in_size==8&&c.arg<uint32_t>(4)!=0)return 0xe401u;
            const auto result=c.arg<uint32_t>(0);
            c.commit_reply=[result]{native_exit_policy().set_termination_result(result);log("am: native application termination result stored=%08x",result);};
            return 0u;
        };
        s.cmds[23] = [](IpcCtx& c) { // GetDisplayVersion: owner's pinned application control metadata.
            if(c.in_size||!c.a.empty()||!c.b.empty()||!c.x.empty()||!c.c.empty()||!c.in_copy.empty()||!c.in_move.empty()||!c.in_objects.empty())return 0xe401u;
            static const auto version=[] {
                const char* path=std::getenv("NX_NACP"),*expected=std::getenv("NX_NACP_SHA256");
                if(!path||!expected||std::strlen(expected)!=64)fatal("display version requires pinned application control metadata");
                std::ifstream input(path,std::ios::binary|std::ios::ate);if(!input||input.tellg()!=0x4000)fatal("native NACP extent");
                std::array<uint8_t,0x4000> bytes{};input.seekg(0);if(!input.read(reinterpret_cast<char*>(bytes.data()),bytes.size()))fatal("native NACP read");
                BCRYPT_ALG_HANDLE algorithm=nullptr;std::array<uint8_t,32> digest{};
                if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)fatal("native NACP hash provider");
                const auto hashed=BCryptHash(algorithm,nullptr,0,bytes.data(),ULONG(bytes.size()),digest.data(),ULONG(digest.size()));const auto closed=BCryptCloseAlgorithmProvider(algorithm,0);
                if(hashed<0||closed<0)fatal("native NACP hash");
                const char* hex="0123456789abcdef";std::string actual;for(auto value:digest){actual+=hex[value>>4];actual+=hex[value&15];}
                if(actual!=expected)fatal("native NACP identity mismatch");
                try{return native_display_version(bytes);}catch(const std::exception& e){fatal("native NACP metadata: %s",e.what());}
            }();
            c.push(version);log("am: native application display version=%s",version.data());return 0u;
        };
        s.cmds[40] = [](IpcCtx& c) { c.push<uint8_t>(0); return 0u; };  // NotifyRunning
        s.cmds[50] = [](IpcCtx& c) {                                     // GetPseudoDeviceId
            c.push<uint64_t>(0x1234);
            c.push<uint64_t>(0x5678);
            return 0u;
        };
        s.cmds[130] = [](IpcCtx& c) {  // GetGpuErrorDetectedSystemEvent
            c.out_copy.push_back(event_handle(std::make_shared<EventState>()));
            return 0u;
        };
        s.cmds[210] = [](IpcCtx&) { return 0u; };  // UnsetGameCardEject... (stub)
    });
}

std::shared_ptr<Service> application_proxy() {
    return svc("IApplicationProxy", [](Service& s) {
        s.cmds[0] = [](IpcCtx& c) { c.push_object(common_state_getter()); return 0u; };
        s.cmds[1] = [](IpcCtx& c) { c.push_object(self_controller()); return 0u; };
        s.cmds[2] = [](IpcCtx& c) { c.push_object(window_controller()); return 0u; };
        s.cmds[3] = [](IpcCtx& c) { c.push_object(std::make_shared<Service>("IAudioController")); return 0u; };
        s.cmds[4] = [](IpcCtx& c) { c.push_object(std::make_shared<Service>("IDisplayController")); return 0u; };
        s.cmds[10] = [](IpcCtx& c) { c.push_object(std::make_shared<Service>("IProcessWindingController")); return 0u; };
        s.cmds[11] = [](IpcCtx& c) { c.push_object(library_applet_creator()); return 0u; };
        s.cmds[20] = [](IpcCtx& c) { c.push_object(application_functions()); return 0u; };
        s.cmds[1000] = [](IpcCtx& c) { c.push_object(std::make_shared<Service>("IDebugFunctions")); return 0u; };
    });
}

ServiceRegistrar reg_applet_oe("appletOE", [] {
    return svc("appletOE", [](Service& s) {
        s.cmds[0] = [](IpcCtx& c) { c.push_object(application_proxy()); return 0u; };  // OpenApplicationProxy
    });
});

}  // namespace

}  // namespace nx
