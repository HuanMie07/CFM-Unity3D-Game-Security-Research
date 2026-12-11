#pragma once
#include <cstddef>
#include <cstdint>

// CF 1.0.580.880 ARM64. See docs/LIVE_MAPPING.md and runtime evidence.
// SlotRva: module base + RVA contains Il2CppClass*. Static fields need an extra dereference.
namespace cfm::live_offsets {
namespace TypeInfo {
inline constexpr std::uint64_t WorldManagerSlotRva = 0xcc86fc8;
inline constexpr std::uint64_t GlobalEngineSlotRva = 0xcc849c0;
inline constexpr std::uint64_t PlayerCameraSlotRva = 0xcc7bc48;
inline constexpr std::uint64_t GameHandleSlotRva = 0xcc7df68; // get_IsFiring RVA 0x77e3ef4
}
namespace Class {
inline constexpr std::size_t Name = 0x10;
inline constexpr std::size_t Namespace = 0x18;
inline constexpr std::size_t Parent = 0x48; // verified live Weapon inheritance chain
inline constexpr std::size_t StaticFields = 0xa0;
}
namespace Static {
inline constexpr std::size_t WorldManagerInstance = 0x0;
inline constexpr std::size_t GlobalEngineInstance = 0x0;
inline constexpr std::size_t WorldCamera = 0x10;
inline constexpr std::size_t VRMainCamera = 0x28;
inline constexpr std::size_t IsFiring = 0x67;
inline constexpr std::size_t IsLeftFiring = 0x68;
}
namespace Field {
inline constexpr std::size_t WorldManagerGameWorld = 0x20;
inline constexpr std::size_t BaseWorldGame = 0x28;
inline constexpr std::size_t BaseGameAllPlayerPawns = 0x70;
inline constexpr std::size_t BaseEngineLocalPlayer = 0x10;
inline constexpr std::size_t LocalPlayerController = 0x28;
inline constexpr std::size_t LocalPlayerCamp = 0x20;
inline constexpr std::size_t ControllerPawn = 0x58;
inline constexpr std::size_t PawnInventory = 0x120; // Pawn.get_CurrentWeapon
inline constexpr std::size_t InventoryCurrentWeapon = 0x40;
inline constexpr std::size_t WeaponInventoryType = 0x58; // Inventory.m_InventoryType
inline constexpr std::size_t WeaponFiring = 0x238; // Weapon.mIsFiring, not the held HUD button
inline constexpr std::size_t WeaponLifetimeShots = 0x240; // survives EndFire
inline constexpr std::size_t WeaponBeginFireTime = 0x2bc;
inline constexpr std::size_t SniperBaseFov = 0x8f8; // vertical FOV
inline constexpr std::size_t SniperZooming = 0x959; // WNWeaponSniper.get_IsZooming
inline constexpr std::size_t AdsZooming = 0x949; // WNWeaponADS.get_IsAiming RVA 0x6982c74
inline constexpr std::size_t PawnPlayerInfo = 0x418;
inline constexpr std::size_t PlayerInfoCamp = 0x138;
inline constexpr std::size_t PlayerInfoNickName = 0x70;
inline constexpr std::size_t PlayerInfoArmor = 0x148;
inline constexpr std::size_t PlayerInfoMaxArmor = 0x14c;
inline constexpr std::size_t PlayerInfoHealth = 0x154;
inline constexpr std::size_t PlayerInfoMaxHealth = 0x158;
inline constexpr std::size_t PawnAlive = 0x3f8;
inline constexpr std::size_t PawnMesh = 0x468;
inline constexpr std::size_t PawnSpineSocket = 0x550;
inline constexpr std::size_t AvatarModelSpinTransform = 0x78;
}
namespace List {
inline constexpr std::size_t Items = 0x10;
inline constexpr std::size_t Size = 0x18;
}
namespace Array {
inline constexpr std::size_t Length = 0x18;
inline constexpr std::size_t Data = 0x20;
inline constexpr std::size_t PointerStride = 8;
}
namespace String {
inline constexpr std::size_t Length = 0x10;
inline constexpr std::size_t Data = 0x14;
inline constexpr std::size_t MaximumNameUnits = 64;
}
enum class Camp : std::int32_t { None=0, Guarder=1, Traitor=2, Observer=3, NPC=4, CampMax=5, Monster=6 };
namespace NativeTransform {
// Unity native Transform layout confirmed against libunity runtime and live nodes.
inline constexpr std::size_t GameObject = 0x38;
inline constexpr std::size_t Children = 0x78;
inline constexpr std::size_t ChildCount = 0x88;
inline constexpr std::size_t TransformData = 0x40;
}
namespace NativeGameObject {
// GameObject's native name is a UTF-8 pointer in this build.
inline constexpr std::size_t NameUtf8 = 0x68;
}
namespace NativeName {
inline constexpr std::uint64_t UnityObjectGetNameWrapperRva = 0x95d7c2c;
inline constexpr std::uint64_t UnityObjectGetNameIcallRva = 0xa7d030;
inline constexpr std::uint64_t TransformNameGetterRva = 0x366db4;
}
} // namespace cfm::live_offsets
