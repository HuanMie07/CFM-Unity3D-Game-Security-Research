#pragma once
#include <cstddef>
#include <cstdint>
// Verified from live libunity ARM64 code; CF 1.0.580.880, Unity 5.6.
namespace cfm::unity_offsets {
inline constexpr std::size_t ManagedNative = 0x10;
namespace Transform {
inline constexpr std::size_t Data = 0x40;
inline constexpr std::size_t Index = 0x48; // low uint32 of the native 64-bit handle
}
namespace Data {
inline constexpr std::size_t Trs = 0x8;
inline constexpr std::size_t Parents = 0x10;
}
namespace Trs {
inline constexpr std::size_t Stride = 0x28;
inline constexpr std::size_t Position = 0;
inline constexpr std::size_t Quaternion = 0xc;
inline constexpr std::size_t Scale = 0x1c;
}
namespace Camera {
inline constexpr std::size_t View = 0x48;
inline constexpr std::size_t Projection = 0x88;
inline constexpr std::size_t ViewDirty = 0x520;
inline constexpr std::size_t ProjectionDirty = 0x521;
inline constexpr std::size_t ViewAutomatic = 0x525;
inline constexpr std::size_t ProjectionAutomatic = 0x526;
}
namespace Code {
inline constexpr std::uint64_t ManagedNative = 0x81ce64;
inline constexpr std::uint64_t PositionWrapper = 0xa7bbd4;
inline constexpr std::uint64_t NativePosition = 0x90e3e4;
inline constexpr std::uint64_t ResolvePosition = 0x2c504c;
inline constexpr std::uint64_t ViewGetter = 0x376ca8;
inline constexpr std::uint64_t ProjectionGetter = 0x379158;
}
}
