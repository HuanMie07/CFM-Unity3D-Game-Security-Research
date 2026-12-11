#include "cfm/paradise_native.hpp"

namespace cfm {

// 待对接：Paradise 厂商驱动已从工程移除（静态库与协议头）。
// 接入前不返回任何原生会话，调用方会得到明确的“待对接”错误，
// 而不是把缺失的驱动误报成目标进程读取失败。
ParadiseFactory MakeNativeParadiseFactory() {
    return {};
}

}  // namespace cfm
