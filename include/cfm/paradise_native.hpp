#pragma once

#include "cfm/paradise_driver.hpp"

namespace cfm {

// 待对接：厂商 Paradise 原生 API 尚未接入。
// 工厂当前返回空会话；接入驱动后在此返回真实 ParadiseApi 实现。
// 该实现保持独立，避免 host 侧单元测试依赖 Android 归档。
ParadiseFactory MakeNativeParadiseFactory();

}  // namespace cfm
