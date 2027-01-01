// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "addon_content.h"
#include <array>
#include <optional>
#include <thread>
namespace native_services {
// Source-selected ports only; no caller names or capability overrides.
enum class ParentalPort { Primary, RestrictedPeer, RestrictedApplication, RestrictedRecovery };
struct RestrictedParentalPort { ParentalPort port; const char* name; };
inline constexpr std::array<RestrictedParentalPort,3> FixedRestrictedParentalPorts{{
    {ParentalPort::RestrictedPeer,"pctl:s"},
    {ParentalPort::RestrictedApplication,"pctl:a"},
    {ParentalPort::RestrictedRecovery,"pctl:r"}
}};
inline constexpr const char* ParentalPortName(ParentalPort port) noexcept {
    if(port==ParentalPort::Primary)return "pctl";
    for(const auto& fixed:FixedRestrictedParentalPorts)if(fixed.port==port)return fixed.name;
    return "Unbound";
}
enum class ParentalCapability : uint32_t {
    None=0,Application=1u<<0,SnsPost=1u<<1,Recovery=1u<<6,
    Status=1u<<8,StereoVision=1u<<9,System=1u<<15
};
inline constexpr uint32_t NamedPctlCapabilities=0x303;
inline constexpr uint32_t RestrictedPctlPeerCapabilities=0;
inline constexpr uint32_t ParentalNoCapability=0x1068e;
uint32_t ParentalCapabilityResult(uint32_t capabilities,uint32_t child_command);
struct ParentalReplyFacts {
    uint64_t prepared{},validated{},commit_callbacks{},committed{};
    uint64_t last_prepared_child_generation{},last_committed_child_generation{};
    uint32_t last_service_result{};
};
struct ParentalChildSnapshot {
    uint64_t generation{};
    uint32_t create_command{};
    bool published{},initialized{},retired{},event_present{},event_signaled{};
    uint64_t event_owner{},event_identity{}; // Actual object diagnostic only; never guest input/authority.
    std::array<ParentalReplyFacts,5> commands{}; //1,1031,1062,1065,1432
};
struct ParentalControlSnapshot {
    unsigned schema=1;
    ParentalPort port=ParentalPort::Primary;
    bool configured{},live{},retired{},postwrite_uncertainty{};
    uint64_t process_id{},program_id{},context_generation{};
    uint64_t npdm_bytes{},aci_offset{},aci_bytes{},manager_constructions{},child_constructions{};
    MetadataDigest npdm_sha256{};
    uint32_t capabilities{};
    bool pin_configured{},stereo_restriction{};
    std::array<ParentalReplyFacts,2> manager_commands{}; //0,1
    std::vector<ParentalChildSnapshot> children;
};
using RestrictedParentalSnapshots=std::array<ParentalControlSnapshot,FixedRestrictedParentalPorts.size()>;
class ParentalControlManagerEndpoint;
class ParentalControlChildEndpoint;
class ParentalControlContext final:public std::enable_shared_from_this<ParentalControlContext> {
public:
    static constexpr const char* Profile="UnconfiguredParentalPolicy/v1";
    // Primary boot uses exactly0x303; other masks retain existing CPU denial locks.
    // RestrictedPeer selects only a fixed capability-zero port from the list above.
    // The default retains pctl:s; no arbitrary name/mask or global policy is admitted.
    static std::shared_ptr<ParentalControlContext> Unconfigured(uint64_t owned_process,
        AddOnProgramIdentity,uint32_t capabilities=NamedPctlCapabilities);
    static std::shared_ptr<ParentalControlContext> RestrictedPeer(uint64_t owned_process,AddOnProgramIdentity,
        ParentalPort port=ParentalPort::RestrictedPeer);
    ParentalControlSnapshot Snapshot() const;
    bool Live() const noexcept;
    void Retire();
private:
    friend class ParentalControlManagerEndpoint;
    friend class ParentalControlChildEndpoint;
    friend std::unique_ptr<Endpoint> CreateParentalControlManager(std::shared_ptr<ParentalControlContext>);
    struct Child {
        ParentalChildSnapshot state;
        native::EventRef event;
    };
    struct Ticket {
        uint64_t ordinal{},generation{},child{};
        unsigned index{};
        bool manager{},initialize{},publish{};
        uint32_t result{};
    };
    ParentalControlContext(uint64_t,AddOnProgramIdentity,uint32_t,ParentalPort);
    void Owner() const;
    std::shared_ptr<Child> NewChild(uint32_t,bool private_initialize);
    void RetireChild(const std::shared_ptr<Child>&) noexcept;
    Ticket Prepare(bool manager,unsigned index,const std::shared_ptr<Child>&,bool initialize,bool publish,uint32_t result);
    bool Validate(Ticket,const std::shared_ptr<Child>&);
    void CommitAfterReplyWrite(Ticket,const std::shared_ptr<Child>&);
    ParentalReplyFacts& Facts(Ticket,const std::shared_ptr<Child>&);
    Reply Bind(Reply,bool manager,unsigned,const std::shared_ptr<Child>&,bool initialize=false,bool publish=false);
    const uint64_t process_;
    const AddOnProgramIdentity program_;
    const uint32_t capabilities_;
    const ParentalPort port_;
    const bool pin_configured_=false,stereo_restriction_=false;
    const std::thread::id owner_=std::this_thread::get_id();
    const uint64_t generation_;
    bool live_=true,retired_=false,uncertain_=false;
    uint64_t manager_constructions_=0,child_constructions_=0,next_=0,validated_=0,consumed_=0;
    std::optional<Ticket> pending_;
    std::array<ParentalReplyFacts,2> manager_facts_{};
    std::vector<std::shared_ptr<Child>> children_;
};
std::unique_ptr<Endpoint> CreateParentalControlManager(std::shared_ptr<ParentalControlContext>);
} // namespace native_services
