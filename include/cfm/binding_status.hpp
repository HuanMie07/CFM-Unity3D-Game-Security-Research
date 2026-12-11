#pragma once
#include <cstdint>
#include <string_view>

namespace cfm {
// UI-thread state only. Export stages, never arbitrary vendor error strings.
enum class BindingStage { Waiting, Identity, DriverAttach, Module, MemoryRead,
                          Elf, ProcOpen, IdentityCheck, Provider, Ready, Lost };
// attach() performs its own module/read/ELF probe. Preserve that known probe
// stage without exporting the vendor's free-form error or exception suffix.
inline BindingStage DriverAttachFailureStage(std::string_view error) {
    const auto starts=[&](std::string_view prefix){return error.substr(0,prefix.size())==prefix;};
    if(starts("Paradise BASE returned zero for module ")||starts("BASE returned zero for module ")||
       starts("BASE ioctl("))return BindingStage::Module;
    if(starts("Paradise READ failed while probing ")||starts("READ ioctl("))return BindingStage::MemoryRead;
    if(error=="Paradise ATTACH probe is not an ARM64 little-endian ELF64 header"||
       error=="ATTACH probe is not an ARM64 little-endian ELF64 header"||
       error=="ATTACH 读取结果不是 ARM64 little-endian ELF64 头")return BindingStage::Elf;
    return BindingStage::DriverAttach;
}
inline const char* BindingStageCode(BindingStage stage) {
    switch(stage) {
    case BindingStage::Waiting:return "waiting_process";
    case BindingStage::Identity:return "process_identity";
    case BindingStage::DriverAttach:return "driver_attach";
    case BindingStage::Module:return "module_base";
    case BindingStage::MemoryRead:return "module_read";
    case BindingStage::Elf:return "module_elf";
    case BindingStage::ProcOpen:return "proc_memory";
    case BindingStage::IdentityCheck:return "identity_recheck";
    case BindingStage::Provider:return "reader_create";
    case BindingStage::Ready:return "ready";
    case BindingStage::Lost:return "process_lost";
    }
    return "unknown";
}
inline const char* BindingStageMessage(BindingStage stage) {
    switch(stage) {
    case BindingStage::Waiting:return "等待游戏主进程（B00）";
    case BindingStage::Identity:return "游戏进程身份校验未通过（B01）";
    case BindingStage::DriverAttach:return "所选驱动绑定失败（B02）";
    case BindingStage::Module:return "游戏模块尚未加载或驱动未返回地址（B03）";
    case BindingStage::MemoryRead:return "驱动无法读取游戏模块（B04）";
    case BindingStage::Elf:return "模块读取结果或游戏架构不匹配（B05）";
    case BindingStage::ProcOpen:return "进程内存读取未就绪（B06）";
    case BindingStage::IdentityCheck:return "绑定过程中游戏进程已变化（B07）";
    case BindingStage::Provider:return "人物读取器创建未完成（B08）";
    case BindingStage::Ready:return "游戏读取器已绑定（B09）";
    case BindingStage::Lost:return "游戏进程已变化，等待自动重新获取（B10）";
    }
    return "绑定状态未知（B99）";
}
struct BindingStatus {
    BindingStage stage=BindingStage::Waiting;
    int attempted_pid=0;
    bool failed=false;
    std::uint64_t attempts=0,failures=0,last_attempt_ms=0,last_success_ms=0;
    void Begin(int pid,std::uint64_t now) {
        attempted_pid=pid;last_attempt_ms=now;++attempts;
        stage=BindingStage::Identity;failed=false;
    }
    void Fail() { failed=true;++failures; }
    void Ready(std::uint64_t now) {stage=BindingStage::Ready;failed=false;last_success_ms=now;}
    void Missing() {stage=BindingStage::Waiting;attempted_pid=0;failed=false;}
    void Lost() {stage=BindingStage::Lost;failed=false;}
};
} // namespace cfm
