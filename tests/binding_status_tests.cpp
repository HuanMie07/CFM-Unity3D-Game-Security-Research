#include "cfm/binding_status.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
int main(){
    cfm::BindingStatus status;
    assert(status.stage==cfm::BindingStage::Waiting&&!status.failed);
    status.Begin(23,1000);status.stage=cfm::BindingStage::DriverAttach;status.Fail();
    assert(status.attempted_pid==23&&status.attempts==1&&status.failures==1&&status.failed);
    assert(std::strstr(cfm::BindingStageMessage(status.stage),"B02"));
    // Retry retains the failure stage until a new attempt, not Waiting.
    assert(status.stage!=cfm::BindingStage::Waiting);
    status.Begin(23,6000);assert(!status.failed&&status.failures==1);
    status.Ready(6010);assert(status.last_success_ms==6010&&status.attempts==2);
    status.Lost();assert(status.stage==cfm::BindingStage::Lost&&!status.failed);
    status.Missing();assert(status.attempted_pid==0&&status.stage==cfm::BindingStage::Waiting);
    assert(cfm::DriverAttachFailureStage("Paradise BASE returned zero for module libil2cpp.so")==cfm::BindingStage::Module);
    assert(cfm::DriverAttachFailureStage("BASE ioctl(603) failed: permission denied (errno=13)")==cfm::BindingStage::Module);
    assert(cfm::DriverAttachFailureStage("READ ioctl(0x801) 失败: Input/output error")==cfm::BindingStage::MemoryRead);
    assert(cfm::DriverAttachFailureStage("Paradise READ failed while probing libil2cpp.so ELF header")==cfm::BindingStage::MemoryRead);
    assert(cfm::DriverAttachFailureStage("ATTACH probe is not an ARM64 little-endian ELF64 header")==cfm::BindingStage::Elf);
    assert(cfm::DriverAttachFailureStage("Paradise ATTACH exception: unknown private text")==cfm::BindingStage::DriverAttach);
    std::puts("binding_status_tests: bind failure, retry, success and process-loss stages passed");
}
