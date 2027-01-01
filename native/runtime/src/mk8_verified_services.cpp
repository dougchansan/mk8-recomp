// SPDX-License-Identifier: GPL-3.0-or-later
// Bridge the existing reviewed native policy into the adopted IPC transport.
#include "mk8_verified_services.h"
#include "verified_services/services/parental_control.h"
#include <nx/game.h>
#include <filesystem>
#include <fstream>
#include "win_compat.h"
namespace nx {
namespace {
native_services::AddOnProgramIdentity identity(){
 const char* path=std::getenv("NX_NPDM"),*hex=std::getenv("NX_NPDM_SHA256");
 if(!path||!hex||std::strlen(hex)!=64)fatal("verified parental policy needs pinned NPDM metadata");
 std::ifstream f(std::filesystem::u8path(path),std::ios::binary|std::ios::ate);if(!f)fatal("cannot open NPDM metadata");auto n=f.tellg();if(n<128||n>1024*1024)fatal("NPDM metadata extent");std::vector<uint8_t> b(size_t(n),0);f.seekg(0);f.read(reinterpret_cast<char*>(b.data()),n);if(!f)fatal("NPDM read failed");
 native_services::MetadataDigest expected{};auto digit=[](char c)->uint8_t{if(c>='0'&&c<='9')return uint8_t(c-'0');if(c>='a'&&c<='f')return uint8_t(c-'a'+10);fatal("NPDM SHA256 character");};for(size_t i=0;i<32;++i)expected[i]=uint8_t(digit(hex[2*i])*16+digit(hex[2*i+1]));
 auto admitted=native_services::AddOnProgramIdentity::Admit(b,expected);if(admitted.ProgramId()!=game::kInfo.program_id)fatal("NPDM program does not match MK8D target");return admitted;
}
class VerifiedEndpoint final:public Service{
 std::unique_ptr<native_services::Endpoint> endpoint;
public:
 VerifiedEndpoint(std::string name,std::unique_ptr<native_services::Endpoint> value):Service(std::move(name)),endpoint(std::move(value)){}
 uint32_t handle(IpcCtx& c)override{
  if(!c.a.empty()||!c.b.empty()||!c.x.empty()||!c.c.empty()||!c.in_copy.empty()||!c.in_move.empty()||!c.in_objects.empty())fatal("verified policy buffer/handle transport is not admitted");
  native_services::Request request;request.command=c.cmd;request.process_id=GetCurrentProcessId();request.send_pid=c.send_pid;request.domain_payload=c.domain_payload;request.payload={reinterpret_cast<const std::byte*>(c.in),c.in_size};
  auto reply=endpoint->Prepare(request);
  if(reply.status!=native_services::Status::Ok)fatal("verified %s command %u rejected: %s",name.c_str(),c.cmd,reply.diagnostic.c_str());
  if(reply.copied_event)fatal("verified policy event export not integrated");
  c.out.resize(reply.payload.size());if(!c.out.empty())std::memcpy(c.out.data(),reply.payload.data(),c.out.size());
  if(reply.moved_endpoint)c.out_objects.push_back(std::make_shared<VerifiedEndpoint>("IParentalControlService",std::move(reply.moved_endpoint)));
  c.validate_reply=std::move(reply.validate);const auto result=reply.service_result;const auto command=c.cmd;const auto label=name;
  c.commit_error_reply=result!=0;c.commit_reply=[commit=std::move(reply.commit),label,command,result]{if(commit)commit();log("verified native policy committed service=%s command=%u result=%x",label.c_str(),command,result);};
  return result;
 }
};
}
std::shared_ptr<Service> mk8_verified_parental(const std::string& port){
 using namespace native_services;std::shared_ptr<ParentalControlContext> context;
 if(port=="pctl")context=ParentalControlContext::Unconfigured(GetCurrentProcessId(),identity());
 else{ParentalPort selected;if(port=="pctl:s")selected=ParentalPort::RestrictedPeer;else if(port=="pctl:a")selected=ParentalPort::RestrictedApplication;else if(port=="pctl:r")selected=ParentalPort::RestrictedRecovery;else fatal("unknown parental port");context=ParentalControlContext::RestrictedPeer(GetCurrentProcessId(),identity(),selected);}
 return std::make_shared<VerifiedEndpoint>(port,CreateParentalControlManager(context));
}
}
