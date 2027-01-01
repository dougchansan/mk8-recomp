// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "router.h"
#include <array>
#include <optional>
#include <thread>
namespace native_services {
using MetadataDigest = std::array<uint8_t,32>;
MetadataDigest HashProgramMetadata(std::span<const uint8_t>);
class AddOnProgramIdentity final {
public:
    static AddOnProgramIdentity Admit(std::span<const uint8_t>,const MetadataDigest& expected);
    uint64_t ProgramId() const noexcept { return program_; }
    uint64_t MetadataBytes() const noexcept { return bytes_; }
    uint64_t AciOffset() const noexcept { return aci_; }
    uint64_t AciBytes() const noexcept { return aci_bytes_; }
    const MetadataDigest& Digest() const noexcept { return digest_; }
private:
    AddOnProgramIdentity(uint64_t p,uint64_t n,uint64_t a,uint64_t size,MetadataDigest d)
        :program_(p),bytes_(n),aci_(a),aci_bytes_(size),digest_(d){}
    uint64_t program_,bytes_,aci_,aci_bytes_;
    MetadataDigest digest_;
};
enum class MountedContentKind { AddOnData, Other };
struct MountedAddOnEntry { uint64_t title_id{};MountedContentKind kind{};bool parsed_success{}; };
class MountedAddOnCatalog final {
public:
    explicit MountedAddOnCatalog(std::vector<MountedAddOnEntry>);
    const std::vector<uint64_t>& Entries() const noexcept { return entries_; }
private:
    std::vector<uint64_t> entries_;
};
struct DisabledAddOnPolicy { uint64_t program_id{};bool dlc_disabled{}; };
uint32_t CountMountedAddOns(uint64_t current_program,const MountedAddOnCatalog&,
                           std::span<const DisabledAddOnPolicy>);
enum class AddOnControlState { Unbound, NotMounted, Mounted, Malformed };
std::optional<uint64_t> AddOnBaseFallback(uint64_t program,AddOnControlState);
struct AddOnReplyFacts { uint64_t prepared{},validated{},commit_callbacks{},committed{}; };
struct AddOnContentSnapshot {
    unsigned schema=1;
    bool configured{},live{},retired{},postwrite_uncertainty{};
    uint64_t process_id{},program_id{},context_generation{},catalog_generation{},catalog_entries{},disabled_policy_entries{};
    uint64_t npdm_bytes{},aci_offset{},aci_bytes{},endpoint_constructions{};
    MetadataDigest npdm_sha256{};
    AddOnControlState control=AddOnControlState::Unbound;
    bool event_present{},event_signaled{};
    uint64_t event_owner{};
    std::array<AddOnReplyFacts,4> commands{}; // Commands2,5,8,10 respectively.
};
class AddOnContentContext final {
public:
    static constexpr const char* Profile="NativeMountedContentBaseGameOnly/v1";
    static std::shared_ptr<AddOnContentContext> BaseGameOnly(uint64_t owned_process,
        AddOnProgramIdentity,native::EventRef);
    AddOnContentSnapshot Snapshot() const;
    bool Live() const noexcept;
    void Retire();
private:
    friend class AddOnContentEndpoint;
    friend std::unique_ptr<Endpoint> CreateAddOnContentService(std::shared_ptr<AddOnContentContext>);
    struct Ticket { uint64_t ordinal{},generation{};unsigned index{}; };
    AddOnContentContext(uint64_t,AddOnProgramIdentity,native::EventRef);
    void Owner() const;
    Ticket Prepare(unsigned);
    bool Validate(Ticket);
    void CommitAfterReplyWrite(Ticket);
    const uint64_t process_;
    const AddOnProgramIdentity program_;
    const MountedAddOnCatalog catalog_;
    const std::vector<DisabledAddOnPolicy> disabled_;
    const native::EventRef event_;
    const std::thread::id owner_=std::this_thread::get_id();
    const uint64_t generation_;
    bool live_=true,retired_=false,uncertain_=false;
    uint64_t constructions_=0,next_=0,validated_=0,consumed_=0;
    std::optional<Ticket> pending_;
    std::array<AddOnReplyFacts,4> facts_{};
};
std::unique_ptr<Endpoint> CreateAddOnContentService(std::shared_ptr<AddOnContentContext>);
} // namespace native_services
