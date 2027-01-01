// SPDX-License-Identifier: GPL-3.0-or-later
// Semantic sources: pinned native AOC research, addon_content_manager.cpp,
// common_funcs.h and program_metadata.h. No Core/provider implementation imported.
#include "addon_content.h"
#include <algorithm>
#include <atomic>
#include <limits>
#include <stdexcept>
#include "win_compat.h"
namespace native_services {
namespace {
uint64_t Little(std::span<const uint8_t> bytes,size_t at,size_t size) {
    if(at>bytes.size() || size>bytes.size()-at || size>8)throw std::invalid_argument("NPDM field bounds");
    uint64_t result=0;for(size_t i=0;i<size;++i)result|=uint64_t(bytes[at+i])<<(8*i);return result;
}
uint64_t NewGeneration() {
    static std::atomic<uint64_t> next{1};
    auto current=next.load();
    while(current!=UINT64_MAX){if(next.compare_exchange_weak(current,current+1))return current;}
    throw std::runtime_error("native AOC context identities exhausted");
}
bool Room(uint64_t value){return value!=UINT64_MAX;}
Reply Decline(Status status,std::string message){Reply r;r.status=status;r.diagnostic=std::move(message);return r;}
void Scalar(Reply& reply,uint64_t value,size_t size) {
    reply.payload.resize(size);for(size_t i=0;i<size;++i)reply.payload[i]=std::byte(value>>(8*i));
}
}
MetadataDigest HashProgramMetadata(std::span<const uint8_t> bytes) {
    if(bytes.size()<0x80 || bytes.size()>1024*1024)throw std::invalid_argument("bounded actual NPDM required");
    BCRYPT_ALG_HANDLE algorithm=nullptr;MetadataDigest digest{};
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)
        throw std::runtime_error("NPDM SHA256 provider failed");
    const auto result=BCryptHash(algorithm,nullptr,0,const_cast<PUCHAR>(bytes.data()),ULONG(bytes.size()),
                                 digest.data(),ULONG(digest.size()));
    const auto closed=BCryptCloseAlgorithmProvider(algorithm,0);
    if(result<0 || closed<0)throw std::runtime_error("NPDM SHA256 failed");
    return digest;
}
AddOnProgramIdentity AddOnProgramIdentity::Admit(std::span<const uint8_t> bytes,const MetadataDigest& expected) {
    if(std::all_of(expected.begin(),expected.end(),[](uint8_t n){return n==0;}) || HashProgramMetadata(bytes)!=expected)
        throw std::invalid_argument("NPDM is not the admitted SHA-bound metadata");
    if(Little(bytes,0,4)!=0x4154454d)throw std::invalid_argument("NPDM META magic");
    const auto aci=Little(bytes,0x70,4),size=Little(bytes,0x74,4);
    if(aci<0x80 || aci>bytes.size() || size<0x40 || size>bytes.size()-aci ||
       Little(bytes,size_t(aci),4)!=0x30494341)throw std::invalid_argument("NPDM ACI extent/magic");
    const auto program=Little(bytes,size_t(aci)+0x10,8);
    if(!program)throw std::invalid_argument("NPDM application ProgramID zero");
    return AddOnProgramIdentity(program,bytes.size(),aci,size,expected);
}
MountedAddOnCatalog::MountedAddOnCatalog(std::vector<MountedAddOnEntry> input) {
    if(input.size()>4096)throw std::invalid_argument("native mounted catalog bound");
    for(const auto& entry:input)
        if(entry.title_id && entry.kind==MountedContentKind::AddOnData && entry.parsed_success)
            entries_.push_back(entry.title_id);
    std::sort(entries_.begin(),entries_.end());
    entries_.erase(std::unique(entries_.begin(),entries_.end()),entries_.end());
}
uint32_t CountMountedAddOns(uint64_t current,const MountedAddOnCatalog& catalog,
                           std::span<const DisabledAddOnPolicy> disabled) {
    if(!current)throw std::invalid_argument("native AOC current ProgramID required");
    for(const auto& policy:disabled)if(policy.program_id==current && policy.dlc_disabled)return 0;
    // Count's key is the actual current ProgramID; only entries are base-masked.
    // Future List3 uses a different normalized current/policy key and stays closed.
    return uint32_t(std::count_if(catalog.Entries().begin(),catalog.Entries().end(),
        [current](uint64_t entry){return (entry&UINT64_C(0xffffffffffffe000))==current;}));
}
std::optional<uint64_t> AddOnBaseFallback(uint64_t program,AddOnControlState control) {
    if(!program || control!=AddOnControlState::NotMounted)return {};
    return (program&UINT64_C(0xffffffffffffe000))+0x1000;
}
AddOnContentContext::AddOnContentContext(uint64_t pid,AddOnProgramIdentity program,native::EventRef event)
    :process_(pid),program_(std::move(program)),catalog_(std::vector<MountedAddOnEntry>{}),disabled_(),event_(std::move(event)),generation_(NewGeneration()) {
    if(!pid || !event_ || event_->OwnerProcessId()!=pid || event_->IsSignaled())
        throw std::invalid_argument("native AOC requires actual owned initially unsignaled event");
}
std::shared_ptr<AddOnContentContext> AddOnContentContext::BaseGameOnly(uint64_t pid,AddOnProgramIdentity identity,native::EventRef event) {
    return std::shared_ptr<AddOnContentContext>(new AddOnContentContext(pid,std::move(identity),std::move(event)));
}
void AddOnContentContext::Owner() const {
    if(owner_!=std::this_thread::get_id())throw std::runtime_error("native AOC owner thread mismatch");
}
bool AddOnContentContext::Live() const noexcept {return owner_==std::this_thread::get_id() && live_ && !uncertain_;}
AddOnContentSnapshot AddOnContentContext::Snapshot() const {
    Owner();AddOnContentSnapshot s;s.configured=true;s.live=Live();s.retired=retired_;s.postwrite_uncertainty=uncertain_;
    s.process_id=process_;s.program_id=program_.ProgramId();s.context_generation=generation_;s.catalog_generation=1;
    s.catalog_entries=catalog_.Entries().size();s.disabled_policy_entries=disabled_.size();
    s.npdm_bytes=program_.MetadataBytes();s.aci_offset=program_.AciOffset();s.aci_bytes=program_.AciBytes();s.npdm_sha256=program_.Digest();
    s.endpoint_constructions=constructions_;s.control=AddOnControlState::NotMounted;s.event_present=bool(event_);
    s.event_signaled=event_->IsSignaled();s.event_owner=event_->OwnerProcessId();s.commands=facts_;return s;
}
void AddOnContentContext::Retire(){Owner();live_=false;retired_=true;pending_.reset();validated_=0;}
AddOnContentContext::Ticket AddOnContentContext::Prepare(unsigned index) {
    Owner();if(!Live() || index>=facts_.size() || !Room(next_) || !Room(facts_[index].prepared))
        throw std::runtime_error("native AOC reply preparation authority exhausted");
    Ticket ticket{++next_,generation_,index};pending_=ticket;validated_=0;++facts_[index].prepared;return ticket;
}
bool AddOnContentContext::Validate(Ticket ticket) {
    if(!Live() || !pending_ || pending_->ordinal!=ticket.ordinal || ticket.generation!=generation_ ||
       ticket.index>=facts_.size() || pending_->index!=ticket.index || ticket.ordinal<=consumed_ ||
       !Room(facts_[ticket.index].validated))return false;
    validated_=ticket.ordinal;++facts_[ticket.index].validated;return true;
}
void AddOnContentContext::CommitAfterReplyWrite(Ticket ticket) {
    Owner();
    if(ticket.index>=facts_.size())throw std::runtime_error("native AOC invalid commit index");
    auto& facts=facts_[ticket.index];
    if(Room(facts.commit_callbacks))++facts.commit_callbacks;else uncertain_=true;
    if(!Live() || !pending_ || pending_->ordinal!=ticket.ordinal || pending_->index!=ticket.index ||
       ticket.generation!=generation_ || validated_!=ticket.ordinal || ticket.ordinal<=consumed_ || !Room(facts.committed)) {
        uncertain_=true;live_=false;throw std::runtime_error("native AOC post-write authority uncertainty; guest must stop");
    }
    consumed_=ticket.ordinal;pending_.reset();validated_=0;++facts.committed;
}
class AddOnContentEndpoint final:public Endpoint {
    std::shared_ptr<AddOnContentContext> context_;
public:
    explicit AddOnContentEndpoint(std::shared_ptr<AddOnContentContext> context):context_(std::move(context)){}
    Reply Prepare(const Request& request) override {
        if(request.process_id!=context_->process_)return Decline(Status::InvalidProcess,"AOC owned process mismatch");
        if(!context_->Live())return Decline(Status::InvalidState,"AOC context retired or owner invalid");
        unsigned index;
        switch(request.command){case 2:index=0;break;case 5:index=1;break;case 8:index=2;break;case 10:index=3;break;
        default:return Decline(Status::Unsupported,"AOC command has no mounted-native implementation: "+std::to_string(request.command));}
        if(!request.read_buffers.empty() || !request.copied_process_handles.empty() || !request.incoming_domain_objects.empty())
            return Decline(Status::Malformed,"AOC scalar/event commands accept no buffers or input capabilities");
        const bool pid=request.command!=8;
        // Pinned libnx cmifMakeRequest: normal PID methods have8 semantic
        // bytes plus4 tail bytes; normal no-PID event8 has8 tail bytes. Domain
        // CMIF sizes exclude these transport tails. Tail bytes are ignored.
        const size_t expected=request.domain_payload?(pid?8u:0u):(pid?12u:8u);
        if(request.send_pid!=pid || request.payload.size()!=expected)
            return Decline(Status::Malformed,"AOC PID descriptor or exact semantic body mismatch");
        // ClientProcessId's raw u64 slot is not process identity. Router supplied
        // the authenticated owner; no ProgramID is inferred from either PID.
        Reply reply;reply.status=Status::Ok;
        if(request.command==2)Scalar(reply,CountMountedAddOns(context_->program_.ProgramId(),context_->catalog_,context_->disabled_),4);
        else if(request.command==5){const auto base=AddOnBaseFallback(context_->program_.ProgramId(),AddOnControlState::NotMounted);
            if(!base)return Decline(Status::InvalidState,"AOC control metadata authority absent");Scalar(reply,*base,8);}
        else reply.copied_event=context_->event_;
        const auto ticket=context_->Prepare(index);
        reply.validate=[context=context_,ticket]{return context->Validate(ticket);};
        reply.commit=[context=context_,ticket]{context->CommitAfterReplyWrite(ticket);};
        return reply;
    }
};
std::unique_ptr<Endpoint> CreateAddOnContentService(std::shared_ptr<AddOnContentContext> context) {
    if(!context || !context->Live())throw std::invalid_argument("AOC requires actual live owned mounted context");
    context->Owner();if(!Room(context->constructions_))throw std::runtime_error("AOC endpoint count exhausted");
    auto endpoint=std::make_unique<AddOnContentEndpoint>(context);++context->constructions_;return endpoint;
}
} // namespace native_services
