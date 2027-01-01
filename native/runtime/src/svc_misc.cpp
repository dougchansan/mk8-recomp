#include "native_mii/random.h"
// Small services that only need to answer "yes, fine": parental controls, add-on content, logging, power.
#include <cstdlib>
#include <array>
#include <cstdio>
#include <mutex>
#include <optional>
#include <vector>
#include "win_compat.h"
#ifndef _WIN32
#include <fcntl.h>
#endif
#include <atomic>
#include <chrono>
#include "platform.h"
#include "ipc.h"
#include "native_readonly_storage.h"
#include "addon_library.h"
#include "native_font_bundle.h"
#include "nvn/native_guest_span.h"
#include "mk8_verified_services.h"

namespace nx {

namespace {

std::shared_ptr<Service> make(const char* name, std::function<void(Service&)> setup = {}) {
    auto s = std::make_shared<Service>(name);
    if (setup) setup(*s);
    return s;
}

std::shared_ptr<Service> parental_control() {
    return make("IParentalControlService", [](Service& s) {
        s.cmds[1403] = [](IpcCtx& c) { c.push<uint8_t>(0); return 0u; };  // IsRestrictionEnabled
        s.cmds[1001] = [](IpcCtx&) { return 0u; };                          // CheckFreeCommunicationPermission
    });
}

void pctl(Service& s) {
    s.cmds[0] = [](IpcCtx& c) { c.push_object(parental_control()); return 0u; };  // CreateService
    s.cmds[1] = [](IpcCtx& c) { c.push_object(parental_control()); return 0u; };  // CreateServiceWithoutInitialize
}

ServiceRegistrar r_pctl("pctl", [] { return mk8_verified_parental("pctl"); });
ServiceRegistrar r_pctl_s("pctl:s", [] { return mk8_verified_parental("pctl:s"); });
ServiceRegistrar r_pctl_a("pctl:a", [] { return mk8_verified_parental("pctl:a"); });
ServiceRegistrar r_pctl_r("pctl:r", [] { return mk8_verified_parental("pctl:r"); });

std::shared_ptr<Service> native_archive_storage(std::shared_ptr<NativeReadonlyStorage> image) {
    return make("NativeReadonlyStorage",[image](Service& service){
        service.cmds[4]=[image](IpcCtx& ctx){if(ctx.in_size)return 0xe401u;ctx.push<uint64_t>(image->size());return 0u;};
        service.cmds[0]=[image](IpcCtx& ctx){
            if(ctx.in_size!=16||!ctx.a.empty()||!ctx.x.empty()||ctx.b.size()>1||ctx.c.size()>1)return 0xe401u;
            const auto offset=ctx.arg<uint64_t>(0),count=ctx.arg<uint64_t>(8);const auto output=ctx.out_buf(0);
            if(offset>image->size()||count>image->size()-offset||count>output.size||(count&&!nvn::native_guest_span(output.addr,count,2)))return 0xe401u;
            auto bytes=image->read(offset,count);
            ctx.validate_reply=[output,count]{return !count||nvn::native_guest_span(output.addr,count,2);};
            ctx.commit_reply=[output,bytes=std::move(bytes)]{if(!bytes.empty())std::memcpy(reinterpret_cast<void*>(output.addr),bytes.data(),bytes.size());};
            return 0u;
        };
    });
}

std::shared_ptr<Service> native_shared_fonts(){
    struct State{std::mutex lock;std::shared_ptr<KSharedMemory> memory;NativeFontLayout layout{};};auto state=std::make_shared<State>();
    auto load=[state]{
        if(state->memory)return;
        const char* path=std::getenv("NX_FONT_BUNDLE"),*expected=std::getenv("NX_FONT_BUNDLE_SHA256");if(!path||!expected||std::strlen(expected)!=64)fatal("native shared fonts require a pinned local bundle");
#ifdef _WIN32
        FILE* file=_wfsopen(std::filesystem::u8path(path).c_str(),L"rb",_SH_DENYWR);if(!file)fatal("native shared font bundle unavailable");
        _fseeki64(file,0,SEEK_END);auto length=_ftelli64(file);_fseeki64(file,0,SEEK_SET);
#else
        FILE* file=std::fopen(path,"rb");if(!file)fatal("native shared font bundle unavailable");
        fseeko(file,0,SEEK_END);auto length=ftello(file);fseeko(file,0,SEEK_SET);
#endif
        if(length<0x100||length>0x1100100){fclose(file);fatal("native shared font bundle size");}
        std::vector<uint8_t> bytes(static_cast<size_t>(length));bool read=fread(bytes.data(),1,bytes.size(),file)==bytes.size();fclose(file);if(!read)fatal("native shared font bundle read");
        BCRYPT_ALG_HANDLE algorithm=nullptr;std::array<uint8_t,32> digest{};if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)fatal("native font hash provider");auto hashed=BCryptHash(algorithm,nullptr,0,bytes.data(),ULONG(bytes.size()),digest.data(),ULONG(digest.size()));auto closed=BCryptCloseAlgorithmProvider(algorithm,0);if(hashed<0||closed<0)fatal("native font hash");const char* hex="0123456789abcdef";std::string actual;for(auto value:digest){actual+=hex[value>>4];actual+=hex[value&15];}if(actual!=expected)fatal("native font bundle identity mismatch");
        state->layout=native_font_layout(bytes);state->memory=make_shared_memory("native shared fonts",0x1100000);std::memcpy(reinterpret_cast<void*>(state->memory->host),bytes.data()+0x100,state->layout.memory_size);log("pl: native shared fonts loaded regions=%u",state->layout.count);
    };
    return make("NativeSharedFontService",[state,load](Service& service){
        for(const uint32_t command:{0u,1u,2u,3u})service.cmds[command]=[state,load,command](IpcCtx& ctx){
            if(ctx.in_size<4||ctx.in_size>16||!ctx.a.empty()||!ctx.b.empty())return 0xe401u;std::lock_guard guard(state->lock);load();const auto type=ctx.arg<uint32_t>(0);if(type>=state->layout.count)return 0xe401u;
            if(command==1)ctx.push<uint32_t>(1);if(command==2)ctx.push<uint32_t>(state->layout.regions[type].size);if(command==3)ctx.push<uint32_t>(state->layout.regions[type].offset);return 0u;
        };
        service.cmds[4]=[state,load](IpcCtx& ctx){if(ctx.in_size)return 0xe401u;std::lock_guard guard(state->lock);load();ctx.out_copy.push_back(handle_add(state->memory));return 0u;};
        service.cmds[5]=[state,load](IpcCtx& ctx){
            if(ctx.in_size!=8||!ctx.a.empty()||!ctx.x.empty())return 0xe401u;std::lock_guard guard(state->lock);load();
            const auto codes=ctx.out_buf(0),offsets=ctx.out_buf(1),sizes=ctx.out_buf(2);const uint32_t count=uint32_t(std::min<uint64_t>({6,state->layout.count,codes.size/4,offsets.size/4,sizes.size/4}));
            const uint64_t bytes=uint64_t(count)*4;
            if(bytes&&(!nvn::native_guest_span(codes.addr,bytes,2)||!nvn::native_guest_span(offsets.addr,bytes,2)||!nvn::native_guest_span(sizes.addr,bytes,2)))return 0xe401u;
            std::array<uint32_t,6> code_values{},offset_values{},size_values{};for(uint32_t i=0;i<count;++i){code_values[i]=i;offset_values[i]=state->layout.regions[i].offset;size_values[i]=state->layout.regions[i].size;}
            ctx.push<uint32_t>(1);ctx.push<uint32_t>(count);
            ctx.validate_reply=[codes,offsets,sizes,bytes]{return !bytes||(nvn::native_guest_span(codes.addr,bytes,2)&&nvn::native_guest_span(offsets.addr,bytes,2)&&nvn::native_guest_span(sizes.addr,bytes,2));};
            ctx.commit_reply=[codes,offsets,sizes,bytes,code_values,offset_values,size_values]{if(bytes){std::memcpy(reinterpret_cast<void*>(codes.addr),code_values.data(),bytes);std::memcpy(reinterpret_cast<void*>(offsets.addr),offset_values.data(),bytes);std::memcpy(reinterpret_cast<void*>(sizes.addr),size_values.data(),bytes);}};
            log("pl: native font priority regions=%u",count);return 0u;
        };

    });
}
ServiceRegistrar r_pl("pl:u",[]{return native_shared_fonts();});

// UpdateUserPresence uses the fixed 0xe0-byte input pointer from the native
// friend-service contract. Keep a session-owned offline snapshot; no network
// account or online presence is claimed or published.
std::shared_ptr<Service> native_offline_friends() {
    struct State {
        std::mutex lock;
        std::shared_ptr<KProcess> process;
        std::array<uint8_t, 0xe0> presence{};
    };
    auto state = std::make_shared<State>();
    return make("NativeOfflineFriendService", [state](Service& service) {
        // Closing an already offline session is idempotent. Validate the same
        // local user and process ownership without claiming an online session.
        service.cmds[10601] = [state](IpcCtx& ctx) {
            if (!ctx.in || ctx.in_size != 16 || ctx.send_pid || ctx.pid ||
                !ctx.in_copy.empty() || !ctx.in_move.empty() || !ctx.a.empty() ||
                !ctx.b.empty() || !ctx.x.empty() || !ctx.c.empty() || !ctx.in_objects.empty()) return 0xe401u;
            IpcCtx user{};
            user.cmd = 4;
            if (make_service("acc:u0")->handle(user) || user.out.size() != 16 ||
                std::memcmp(ctx.in, user.out.data(), 16)) return 0xe401u;
            auto reservation = std::make_shared<std::unique_lock<std::mutex>>(state->lock);
            const auto process = current_process();
            if (state->process && state->process != process) return 0xe401u;
            ctx.validate_reply = [reservation, process] {
                return reservation->owns_lock() && process == current_process();
            };
            ctx.commit_reply = [reservation, state, process] {
                state->process = process;
                reservation->unlock();
                log("friend: local session closed; online session absent");
            };
            return 0u;
        };
        service.cmds[10610] = [state](IpcCtx& ctx) {
            if (!ctx.in || (ctx.in_size != 24 && ctx.in_size != 32) ||
                (ctx.in_size == 32 && ctx.arg<uint64_t>(24)) || !ctx.send_pid ||
                ctx.pid != current_process()->id || !ctx.in_copy.empty() ||
                !ctx.in_move.empty() || !ctx.a.empty() || !ctx.b.empty() ||
                ctx.x.size() != 1 || !ctx.c.empty() || !ctx.in_objects.empty()) return 0xe401u;
            IpcCtx user{};
            user.cmd = 4;  // The same selected local account exposed by acc:u0.
            if (make_service("acc:u0")->handle(user) || user.out.size() != 16 ||
                std::memcmp(ctx.in, user.out.data(), 16)) return 0xe401u;
            const auto input = ctx.x[0];
            if (input.size != 0xe0 || !nvn::native_guest_span(input.addr, input.size, 1)) return 0xe401u;
            auto reservation = std::make_shared<std::unique_lock<std::mutex>>(state->lock);
            const auto process = current_process();
            if (state->process && state->process != process) return 0xe401u;
            std::array<uint8_t, 0xe0> snapshot{};
            std::memcpy(snapshot.data(), reinterpret_cast<const void*>(input.addr), snapshot.size());
            ctx.validate_reply = [reservation, process, input] {
                return reservation->owns_lock() && process == current_process() &&
                    nvn::native_guest_span(input.addr, input.size, 1);
            };
            ctx.commit_reply = [reservation, state, process, snapshot] {
                state->process = process;
                state->presence = snapshot;
                reservation->unlock();
                log("friend: offline user presence retained bytes=%zu", snapshot.size());
            };
            return 0u;
        };
    });
}

ServiceRegistrar r_friend("friend:u",[]{
    return make("NativeFriendCreator",[](Service& service){
        service.cmds[0]=[](IpcCtx& ctx){if(ctx.in_size||!ctx.a.empty()||!ctx.b.empty()||!ctx.in_objects.empty())return 0xe401u;ctx.push_object(native_offline_friends());return 0u;};
    });
});

std::shared_ptr<Service> native_play_reports(){
    static const uint64_t session=(uint64_t(GetCurrentProcessId())<<32)^uint64_t(std::chrono::steady_clock::now().time_since_epoch().count());
    return make("NativePlayReport",[](Service& service){
        service.cmds[10400]=[](IpcCtx& ctx){if(ctx.in_size)return 0xe401u;ctx.push<uint64_t>(session);return 0u;};
        for(const uint32_t command:{10100u,10101u})service.cmds[command]=[command](IpcCtx& ctx){
            if(ctx.in_size<(command==10101?24u:8u)||ctx.in_size>32||ctx.a.size()>1||ctx.x.size()>1||!ctx.b.empty()||!ctx.c.empty())return 0xe401u;
            const auto a=ctx.a.empty()?Buffer{}:ctx.a[0],x=ctx.x.empty()?Buffer{}:ctx.x[0];
            if(a.size>(8ull<<20)||x.size>(8ull<<20)||(a.size&&!nvn::native_guest_span(a.addr,a.size,1))||(x.size&&!nvn::native_guest_span(x.addr,x.size,1)))return 0xe401u;
            std::vector<uint8_t> record;const uint32_t magic=0x3152504e;auto append=[&](const void* data,size_t bytes){const auto* first=static_cast<const uint8_t*>(data);record.insert(record.end(),first,first+bytes);};
            append(&magic,4);append(&command,4);append(&a.size,8);append(&x.size,8);if(a.size)append(reinterpret_cast<const void*>(a.addr),size_t(a.size));if(x.size)append(reinterpret_cast<const void*>(x.addr),size_t(x.size));
            static std::atomic<uint64_t> sequence{0};const auto directory=std::filesystem::u8path(plat::data_root())/"user"/"play-reports";std::error_code error;std::filesystem::create_directories(directory,error);if(error)return 0xe401u;
            const auto path=directory/(std::to_string(GetCurrentProcessId())+"-"+std::to_string(++sequence)+".bin");
#ifdef _WIN32
            HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE)return 0xe401u;
            DWORD written=0;const bool good=WriteFile(file,record.data(),DWORD(record.size()),&written,nullptr)&&written==record.size()&&FlushFileBuffers(file);const bool closed=CloseHandle(file);if(!good||!closed)return 0xe401u;
#else
            const int file=::open(path.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0644);if(file<0)return 0xe401u;
            const bool good=::write(file,record.data(),record.size())==ssize_t(record.size())&&::fsync(file)==0;const bool closed=::close(file)==0;if(!good||!closed)return 0xe401u;
#endif
            log("prepo: native local report saved command=%u bytes=%llu",command,static_cast<unsigned long long>(record.size()));return 0u;
        };
    });
}
ServiceRegistrar r_prepo("prepo:u",[]{return native_play_reports();});
// A native driver session retains the real process and transferred work-area capabilities.
// Device opens and device commands remain unsupported until their native backends exist.
ServiceRegistrar r_nvdrv("nvdrv",[]{
    struct State {std::mutex lock;bool initialized=false;std::shared_ptr<KProcess> process;std::shared_ptr<KTransferMemory> work;uint64_t aruid=0;bool firmware_policy_set=false,firmware_margin=false;};
    auto state=std::make_shared<State>();
    return make("NativeDriverSession",[state](Service& service){
        service.cmds[13]=[state](IpcCtx& ctx){
            if(ctx.in_size!=8||!ctx.in||ctx.arg<uint64_t>(0)>1||ctx.send_pid||ctx.pid||!ctx.in_copy.empty()||!ctx.in_move.empty()||!ctx.a.empty()||!ctx.b.empty()||!ctx.x.empty()||!ctx.c.empty()||!ctx.in_objects.empty())return 0xe401u;
            auto reservation=std::make_shared<std::unique_lock<std::mutex>>(state->lock);
            if(!state->initialized||!state->aruid||state->process!=current_process())return 0xe401u;
            const bool enabled=ctx.arg<uint64_t>(0)!=0;
            ctx.validate_reply=[reservation,state]{return reservation->owns_lock()&&state->initialized&&state->process==current_process()&&nvn::native_guest_span(state->work->addr,state->work->size,3);};
            ctx.commit_reply=[reservation,state,enabled]{state->firmware_margin=enabled;state->firmware_policy_set=true;reservation->unlock();log("nvdrv: native allocation policy committed firmware-margin=%u",unsigned(enabled));};return 0u;
        };
        service.cmds[8]=[state](IpcCtx& ctx){
            if(ctx.in_size!=8||!ctx.in||!ctx.send_pid||ctx.pid!=current_process()->id||!ctx.in_copy.empty()||!ctx.in_move.empty()||!ctx.a.empty()||!ctx.b.empty()||!ctx.x.empty()||!ctx.c.empty()||!ctx.in_objects.empty())return 0xe401u;
            auto reservation=std::make_shared<std::unique_lock<std::mutex>>(state->lock);
            if(!state->initialized){ctx.push<uint32_t>(3);return 0u;}
            const auto aruid=ctx.arg<uint64_t>(0);
            // Native WindowController::GetAppletResourceUserId returns this owned host process id.
            if(state->process!=current_process()||aruid!=state->process->id){ctx.push<uint32_t>(4);return 0u;}
            ctx.push<uint32_t>(0);
            ctx.validate_reply=[reservation,state]{return reservation->owns_lock()&&state->initialized&&state->process==current_process()&&nvn::native_guest_span(state->work->addr,state->work->size,3);};
            ctx.commit_reply=[reservation,state,aruid]{state->aruid=aruid;reservation->unlock();log("nvdrv: native resource user bound aruid=%llu",(unsigned long long)aruid);};return 0u;
        };
        service.cmds[0]=[state](IpcCtx& ctx)->uint32_t{
            std::lock_guard guard(state->lock);
            if(!state->initialized||!state->aruid||!state->firmware_policy_set){ctx.push<int32_t>(-1);ctx.push<uint32_t>(3);return 0u;}
            const auto path=ctx.in_buf(0);
            if(ctx.in_size||path.size==0||path.size>256||!nvn::native_guest_span(path.addr,path.size,1))return 0xe401u;
            std::string name(reinterpret_cast<const char*>(path.addr),size_t(path.size));const auto zero=name.find('\0');if(zero!=std::string::npos)name.resize(zero);
            log("nvdrv: native device unavailable %s firmware-margin=%u",name.c_str(),unsigned(state->firmware_margin));
            ctx.push<int32_t>(-1);ctx.push<uint32_t>(2);return 0u; // NvResult::NotSupported, no fabricated descriptor.
        };
        service.cmds[3]=[state](IpcCtx& ctx){
            if(ctx.in_size!=4||!ctx.in||ctx.in_copy.size()!=2||!ctx.in_move.empty()||ctx.send_pid||ctx.pid||!ctx.a.empty()||!ctx.b.empty()||!ctx.x.empty()||!ctx.c.empty()||!ctx.in_objects.empty())return 0xe401u;
            // Serialize preparation through reply/commit. Dropping the request releases the reservation.
            auto reservation=std::make_shared<std::unique_lock<std::mutex>>(state->lock);
            if(state->initialized){ctx.push<uint32_t>(8);return 0u;}
            auto process=std::dynamic_pointer_cast<KProcess>(handle_get(ctx.in_copy[0]));
            auto work=std::dynamic_pointer_cast<KTransferMemory>(handle_get(ctx.in_copy[1]));
            const uint64_t size=ctx.arg<uint32_t>(0);
            if(process!=current_process()||!work||!size||(size&4095)||work->size!=size||(work->addr&4095)||!nvn::native_guest_span(work->addr,size,3)){ctx.push<uint32_t>(4);return 0u;}
            const auto address=work->addr;
            ctx.push<uint32_t>(0);
            ctx.validate_reply=[reservation,process,work,address,size]{return reservation->owns_lock()&&process==current_process()&&work->addr==address&&work->size==size&&nvn::native_guest_span(address,size,3);};
            ctx.commit_reply=[reservation,state,process,work]{state->process=process;state->work=work;state->initialized=true;reservation->unlock();log("nvdrv: native client initialized process=%llu retained-work-bytes=%llu",(unsigned long long)process->id,(unsigned long long)work->size);};
            return 0u;
        };
    });
});

std::shared_ptr<Service> native_fsp_proxy() {
    struct State{std::mutex lock;uint32_t process=0;std::shared_ptr<NativeReadonlyStorage> mii;};auto state=std::make_shared<State>();
    return make("NativeFileSystemProxy",[state](Service& service){
        service.cmds[1]=[state](IpcCtx& ctx){
            if(ctx.in_size<8||ctx.in_size>16||!ctx.send_pid||!ctx.a.empty()||!ctx.b.empty()||!ctx.x.empty()||!ctx.c.empty()||!ctx.in_copy.empty()||!ctx.in_move.empty()||!ctx.in_objects.empty())return 0xe401u;
            const uint32_t trusted=GetCurrentProcessId();
            ctx.validate_reply=[state,trusted]{std::lock_guard lock(state->lock);return !state->process||state->process==trusted;};
            ctx.commit_reply=[state,trusted]{std::lock_guard lock(state->lock);state->process=trusted;log("fsp: native process binding committed pid=%u",trusted);};
            return 0u;
        };
        service.cmds[202]=[state](IpcCtx& ctx){
            std::lock_guard lock(state->lock);if(!state->process)return 0xe401u;
            if(ctx.in_size<16||ctx.in_size>24||!ctx.a.empty()||!ctx.b.empty()||!ctx.x.empty()||!ctx.c.empty())return 0xe401u;
            const auto storage=ctx.arg<uint8_t>(0);const auto data_id=ctx.arg<uint64_t>(8);
            if((storage==0||storage==3)&&data_id==0x0100000000000802ull) {
                const char* path=std::getenv("NX_MII_ROMFS_IMAGE"),*digest=std::getenv("NX_MII_ROMFS_SHA256");
                if(path&&digest) {
                    if(!state->mii)state->mii=std::make_shared<NativeReadonlyStorage>(std::filesystem::u8path(path),digest);
                    ctx.push_object(native_archive_storage(state->mii));log("fsp: native read-only Mii data archive opened bytes=%llu",static_cast<unsigned long long>(state->mii->size()));return 0u;
                }
            }
            log("fsp: native data archive unavailable storage=%u data-id=%016llx",unsigned(storage),static_cast<unsigned long long>(data_id));
            return 0x202u; // No matching native system-data archive is mounted.
        };
        service.cmds[1005]=[state](IpcCtx& ctx){std::lock_guard lock(state->lock);if(!state->process)return 0xe401u;if(ctx.in_size||!ctx.a.empty()||!ctx.b.empty())return 0xe401u;ctx.push<uint32_t>(0);log("fsp: native access-log mode disabled");return 0u;};
    });
}
ServiceRegistrar r_fsp("fsp-srv",[]{return native_fsp_proxy();});

// The player's own Miis, as tools/mii_maker.py wrote them: one CharInfo after the other. Without any the game asks for one
// on a new save (svc_applets.cpp) and gets a standard one, which is then always the same.
struct UserMii {
    static constexpr size_t kMostMiis = 60;
    std::vector<mii::CharInfo> miis;
    unsigned changes = 0;
    std::string path = plat::data_root() + "/user/mii.bin";
    UserMii() {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) return;
        mii::CharInfo info{};
        unsigned bad = 0;
        size_t got = 0;
        while (miis.size() < kMostMiis && (got = std::fread(&info, 1, sizeof info, f)) == sizeof info) {
            if (info.Verify() == mii::ValidationResult::NoErrors && !find(info)) miis.push_back(info);
            else bad++;
        }
        std::fclose(f);
        if (bad || (got && got != sizeof info)) log("mii: part of %s is damaged and is not used", path.c_str());
        log("mii: %zu of the player's own", miis.size());
    }
    const mii::CharInfo* find(const mii::CharInfo& wanted) const {
        for (const auto& info : miis)
            if (info.create_id == wanted.create_id) return &info;
        return nullptr;
    }
};
UserMii& user_mii() {
    static UserMii u;
    return u;
}

std::shared_ptr<Service> native_mii_database(){
    auto defaults=std::make_shared<std::array<mii::CharInfo,6>>();for(unsigned i=0;i<defaults->size();++i){std::array<uint8_t,16> id{};if(BCryptGenRandom(nullptr,id.data(),ULONG(id.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)fatal("native Mii preset entropy");(*defaults)[i]=mii::build_default(i,id);}
    auto seen=std::make_shared<unsigned>(user_mii().changes);
    return make("IMiiDatabaseService",[defaults,seen](Service& service){
        service.cmds[21]=[](IpcCtx& ctx){ // GetIndex(CharInfo)
            if(ctx.in_size!=sizeof(mii::CharInfo)||!ctx.in||!ctx.a.empty()||!ctx.b.empty()||!ctx.x.empty()||!ctx.c.empty()||!ctx.in_copy.empty()||!ctx.in_move.empty()||!ctx.in_objects.empty()||ctx.pid||ctx.send_pid)return 0xe401u;
            const auto info=ctx.arg<mii::CharInfo>(0);if(info.Verify()!=mii::ValidationResult::NoErrors)return 0xc87eu;
            if(const auto* user=user_mii().find(info)){ctx.push<int32_t>(int32_t(user-user_mii().miis.data()));return 0u;}
            log("mii: native GetIndex: not in the user database");return 0x87eu;
        };
        service.cmds[5]=[](IpcCtx& ctx){ // SDK53 UpdateLatest: CharInfo[88], SourceFlag[4].
            if(ctx.in_size!=sizeof(mii::CharInfo)+4||!ctx.in||!ctx.a.empty()||!ctx.b.empty()||!ctx.x.empty()||!ctx.c.empty()||!ctx.in_copy.empty()||!ctx.in_move.empty()||!ctx.in_objects.empty()||ctx.pid||ctx.send_pid)return 0xe401u;
            const auto sources=ctx.arg<uint32_t>(sizeof(mii::CharInfo));if(sources&~3u)return 0x27eu;
            // MiiManager::UpdateLatest refreshes user-database records, not built-in presets.
            if(!(sources&1))return 0x87eu;
            const auto info=ctx.arg<mii::CharInfo>(0);if(info.Verify()!=mii::ValidationResult::NoErrors)return 0xc87eu;
            if(const auto* user=user_mii().find(info)){
                if(!std::memcmp(user,&info,sizeof info))return 0x67eu; // not updated
                ctx.push(*user);return 0u;
            }
            log("mii: native UpdateLatest: not in the user database");
            return 0x87eu;
        };
        service.cmds[6]=[](IpcCtx& ctx){
            if(ctx.in_size!=12||!ctx.in||!ctx.a.empty()||!ctx.b.empty()||!ctx.x.empty()||!ctx.c.empty()||!ctx.in_copy.empty()||!ctx.in_move.empty()||!ctx.in_objects.empty())return 0xe401u;
            const auto age=ctx.arg<uint32_t>(0),gender=ctx.arg<uint32_t>(4),race=ctx.arg<uint32_t>(8);if(age>3||gender>2||race>3)return 0x27eu;
            std::array<uint8_t,24> entropy{};if(BCryptGenRandom(nullptr,entropy.data(),ULONG(entropy.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)fatal("native Mii random entropy");
            uint64_t seed{};std::memcpy(&seed,entropy.data(),8);std::array<uint8_t,16> id{};std::copy(entropy.begin()+8,entropy.end(),id.begin());
            try{auto info=mii::build_random(age,gender,race,seed,id);ctx.push(info);}catch(const std::exception& e){fatal("native Mii generation: %s",e.what());}
            log("mii: native random character generated age=%u gender=%u race=%u",age,gender,race);return 0u;
        };
        service.cmds[1]=[](IpcCtx& ctx){if(ctx.in_size)return 0xe401u;ctx.push<uint8_t>(0);return 0u;};
        service.cmds[7]=[defaults](IpcCtx& ctx){if(ctx.in_size!=4||!ctx.in||!ctx.a.empty()||!ctx.b.empty()||!ctx.x.empty()||!ctx.c.empty())return 0xe401u;const auto index=ctx.arg<uint32_t>(0);if(index>=defaults->size())return 0x27eu;ctx.push((*defaults)[index]);return 0u;};
        for(const uint32_t command:{0u,2u,3u,4u})service.cmds[command]=[command,defaults,seen](IpcCtx& ctx){
            if(ctx.in_size<4||ctx.in_size>16||!ctx.in||(ctx.arg<uint32_t>(0)&~3u)||!ctx.a.empty()||!ctx.x.empty()||!ctx.in_copy.empty()||!ctx.in_move.empty()||!ctx.in_objects.empty())return 0xe401u;
            if(std::any_of(ctx.in+4,ctx.in+ctx.in_size,[](uint8_t value){return value!=0;}))return 0xe401u;
            const auto sources=ctx.arg<uint32_t>(0);
            std::vector<mii::CharInfoElement> list; // the player's own first, then the built-in ones
            const auto& user=user_mii();
            if(sources&1)for(const auto& info:user.miis)list.push_back({info,uint32_t(mii::Source::Database)});
            if(sources&2)for(const auto& info:*defaults)list.push_back({info,uint32_t(mii::Source::Default)});
            const auto count=uint32_t(list.size());
            if(command==0){ctx.push<uint8_t>((sources&1)&&*seen!=user.changes);if(sources&1)*seen=user.changes;return 0u;}if(command==2){ctx.push(count);return 0u;}
            const auto output=ctx.out_buf(0);const size_t stride=command==3?sizeof(mii::CharInfoElement):sizeof(mii::CharInfo);const uint64_t bytes=count*stride;
            if(output.size<bytes)return 0x47eu;if(bytes&&!nvn::native_guest_span(output.addr,bytes,2))return 0xe401u;
            std::vector<uint8_t> staged(static_cast<size_t>(bytes));for(unsigned i=0;i<count;++i)std::memcpy(staged.data()+i*stride,&list[i],stride); // CharInfo comes first in an element
            ctx.push(count);ctx.validate_reply=[output,bytes]{return !bytes||nvn::native_guest_span(output.addr,bytes,2);};ctx.commit_reply=[output,staged=std::move(staged)]{if(!staged.empty())std::memcpy(reinterpret_cast<void*>(output.addr),staged.data(),staged.size());};
            log("mii: native list prepared command=%u sources=%u count=%u",command,sources,count);return 0u;
        };
    });
}

std::shared_ptr<Service> native_mii_manager(const char* port) {
    return make(port,[](Service& service){
        service.cmds[0]=[](IpcCtx& ctx){
            if(ctx.in_size<4||ctx.in_size>16||!ctx.a.empty()||!ctx.b.empty()||!ctx.x.empty()||!ctx.c.empty()||!ctx.in_objects.empty()||!ctx.in_copy.empty()||!ctx.in_move.empty())return 0xe401u;
            const auto key=ctx.arg<uint32_t>(0);
            if(key!=0&&key!=0xa523b78f)return 0xe401u;
            ctx.push_object(native_mii_database());
            log("mii: native database interface opened key=%x",key);
            return 0u;
        };
    });
}
ServiceRegistrar r_mii_editor("mii:e",[]{return native_mii_manager("mii:e");});
ServiceRegistrar r_mii_user("mii:u",[]{return native_mii_manager("mii:u");});

ServiceRegistrar r_lm("lm", [] {
    return make("lm", [](Service& s) {
        s.cmds[0] = [](IpcCtx& c) { c.push_object(make("ILogger")); return 0u; };  // OpenLogger
    });
});

std::shared_ptr<Service> native_performance_session(){
 struct State{std::mutex lock;std::array<uint32_t,2> configurations{};};auto state=std::make_shared<State>();
 return make("ISession",[state](Service& s){
  s.cmds[0]=[state](IpcCtx& c){if(c.in_size!=8||!c.a.empty()||!c.b.empty())return 0xe401u;const auto mode=c.arg<uint32_t>(0),configuration=c.arg<uint32_t>(4);if(mode>1)return 0xe401u;c.commit_reply=[state,mode,configuration]{std::lock_guard guard(state->lock);state->configurations[mode]=configuration;log("apm: native advisory configuration stored mode=%u configuration=%x; host clocks unchanged",mode,configuration);};return 0u;};
  s.cmds[1]=[state](IpcCtx& c){if(c.in_size!=4)return 0xe401u;const auto mode=c.arg<uint32_t>(0);if(mode>1)return 0xe401u;std::lock_guard guard(state->lock);c.push<uint32_t>(state->configurations[mode]);return 0u;};
 });
}

ServiceRegistrar r_apm("apm", [] {
    return make("apm", [](Service& s) {
        s.cmds[0] = [](IpcCtx& c) { c.push_object(native_performance_session()); return 0u; };  // OpenSession
        s.cmds[1] = [](IpcCtx& c) {  // GetPerformanceMode: boost (docked), normal with NX_HANDHELD (svc_am.cpp)
            c.push<uint32_t>(std::getenv("NX_HANDHELD") ? 0 : 1);
            return 0u;
        };
    });
});

ServiceRegistrar r_aoc("aoc:u", [] {
    return make("aoc:u", [](Service& s) {
        // Only content in the verified library (NX_ADDON_MANIFEST) is reported; without one every answer is "none".
        s.cmds[2] = [](IpcCtx& c) { c.push<uint32_t>(addon_library().count()); return 0u; };  // CountAddOnContent
        s.cmds[3] = [](IpcCtx& c) {  // ListAddOnContent(s32 offset, s32 count, pid) -> s32, indices in the buffer
            const auto out = c.out_buf(0);
            const auto room = int32_t(std::min<uint64_t>(out.addr ? out.size / 4 : 0, 4096));
            const auto found = addon_library().list(c.arg<int32_t>(0), std::min(c.arg<int32_t>(4), room));
            if (!found.empty()) {
                if (!nvn::native_guest_span(out.addr, found.size() * 4, 2)) return 0xe401u;
                std::memcpy(reinterpret_cast<void*>(out.addr), found.data(), found.size() * 4);
            }
            log("aoc: listed %zu add-on contents", found.size());
            c.push<uint32_t>(uint32_t(found.size()));
            return 0u;
        };
        s.cmds[5] = [](IpcCtx& c) {  // GetAddOnContentBaseId
            const auto base = addon_library().base_id();
            if (!base) return 0x202u;
            c.push<uint64_t>(base);
            return 0u;
        };
        s.cmds[7] = [](IpcCtx& c) {  // PrepareAddOnContent(s32 index, pid): the data is local, so nothing to fetch
            if (!addon_library().entries().empty() && !addon_library().find(c.arg<int32_t>(0))) return 0x202u;
            c.push<uint32_t>(0);
            return 0u;
        };
        s.cmds[8] = [](IpcCtx& c) {                                       // GetAddOnContentListChangedEvent
            auto e = std::make_shared<KEvent>();
            e->state = std::make_shared<EventState>();
            c.out_copy.push_back(handle_add(e));
            return 0u;
        };
    });
});

}  // namespace

void native_mii_add_user() {
    auto& user = user_mii();
    if (!user.miis.empty()) return;
    std::array<uint8_t, 16> id{};
    if (BCryptGenRandom(nullptr, id.data(), ULONG(id.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) fatal("native Mii entropy");
    auto info = mii::build_default(0, id);
    info.name = {};
    std::copy_n(u"Player", 6, info.name.data.begin());
    user.miis.push_back(info);
    user.changes++;
    FILE* f = std::fopen(user.path.c_str(), "wb");
    const bool kept = f && std::fwrite(&info, sizeof info, 1, f) == 1;
    if (f && std::fclose(f) == 0 && kept) log("mii: made a Mii for the player (%s)", user.path.c_str());
    else log("mii: made a Mii for the player, but %s could not be written", user.path.c_str());
}

}  // namespace nx
