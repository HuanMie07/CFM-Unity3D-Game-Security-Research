#pragma once
#include <cstddef>
#include <cstdint>

// CF 1.0.580.880 ARM64. Cross-checked against dump.cs and fields.csv.
// Metadata layout only; live pointers and native Unity layout require validation.
namespace cfm::sdk {
inline constexpr char kVersion[] = "1.0.580.880";
inline constexpr char kPackage[] = "com.tencent.tmgp.cf";
inline constexpr std::size_t kPointerSize = 8;

// WNEngine.Pawn
namespace Pawn {
inline constexpr std::size_t m_AnimationEventHandler = 0x158; // dump.cs:909941; fields.csv:79432
inline constexpr std::size_t m_AvatarModelComponent = 0x1e8; // dump.cs:909960; fields.csv:79451
inline constexpr std::size_t m_HeadTransform = 0x428; // dump.cs:910091; fields.csv:79574
inline constexpr std::size_t m_Mesh = 0x468; // dump.cs:910100; fields.csv:79583
inline constexpr std::size_t m_MeshRenderers = 0x478; // dump.cs:910102; fields.csv:79585
inline constexpr std::size_t m_HeadBoneTransform = 0x590; // dump.cs:910167; fields.csv:79650
inline constexpr std::size_t m_NeckBoneTransform = 0x598; // dump.cs:910168; fields.csv:79651
inline constexpr std::size_t m_HipsBoneTransform = 0x5a0; // dump.cs:910169; fields.csv:79652
inline constexpr std::size_t m_LeftAnkleBoneTransform = 0x5a8; // dump.cs:910170; fields.csv:79653
inline constexpr std::size_t m_RightAnkleBoneTransform = 0x5b0; // dump.cs:910171; fields.csv:79654
inline constexpr std::size_t m_SpineSocket = 0x550; // dump.cs:910148; fields.csv:79631
inline constexpr std::size_t m_ThirdPersonModelSocket = 0x538; // dump.cs:910145; fields.csv:79628
inline constexpr std::size_t m_IsAlive = 0x3f8; // dump.cs:910076; fields.csv:79565
} // namespace Pawn

// WNEngine.AnimationEventHandler
namespace AnimationEventHandler {
inline constexpr std::size_t m_Owner = 0x18; // dump.cs:908759; fields.csv:79206
inline constexpr std::size_t BipedTargets = 0x20; // dump.cs:908760; fields.csv:79207
} // namespace AnimationEventHandler

// RootMotion.BipedReferences
namespace BipedReferences {
inline constexpr std::size_t root = 0x10; // dump.cs:744741; fields.csv:52322
inline constexpr std::size_t pelvis = 0x18; // dump.cs:744742; fields.csv:52323
inline constexpr std::size_t leftThigh = 0x20; // dump.cs:744743; fields.csv:52324
inline constexpr std::size_t leftCalf = 0x28; // dump.cs:744744; fields.csv:52325
inline constexpr std::size_t leftFoot = 0x30; // dump.cs:744745; fields.csv:52326
inline constexpr std::size_t rightThigh = 0x38; // dump.cs:744746; fields.csv:52327
inline constexpr std::size_t rightCalf = 0x40; // dump.cs:744747; fields.csv:52328
inline constexpr std::size_t rightFoot = 0x48; // dump.cs:744748; fields.csv:52329
inline constexpr std::size_t leftUpperArm = 0x50; // dump.cs:744749; fields.csv:52330
inline constexpr std::size_t leftForearm = 0x58; // dump.cs:744750; fields.csv:52331
inline constexpr std::size_t leftHand = 0x60; // dump.cs:744751; fields.csv:52332
inline constexpr std::size_t rightUpperArm = 0x68; // dump.cs:744752; fields.csv:52333
inline constexpr std::size_t rightForearm = 0x70; // dump.cs:744753; fields.csv:52334
inline constexpr std::size_t rightHand = 0x78; // dump.cs:744754; fields.csv:52335
inline constexpr std::size_t head = 0x80; // dump.cs:744755; fields.csv:52336
inline constexpr std::size_t spine = 0x88; // dump.cs:744756; fields.csv:52337
inline constexpr std::size_t eyes = 0x90; // dump.cs:744757; fields.csv:52338
} // namespace BipedReferences

// WNEngine.PlayerCamera
namespace PlayerCamera {
inline constexpr std::size_t m_CurCamera = 0x100; // dump.cs:952807; fields.csv:85919
namespace Static { // relative to type static storage, never module base
inline constexpr std::size_t m_FirstPersonCamera = 0x8; // dump.cs:952770; fields.csv:85885
inline constexpr std::size_t m_WorldCamera = 0x10; // dump.cs:952771; fields.csv:85886
inline constexpr std::size_t m_WorldPlayerCamera = 0x18; // dump.cs:952772; fields.csv:85887
inline constexpr std::size_t m_WorldCameraPosition = 0x3c; // dump.cs:952779; fields.csv:85894
inline constexpr std::size_t m_WorldCameraForwardDir = 0x48; // dump.cs:952780; fields.csv:85895
inline constexpr std::size_t m_WorldCameraFOV = 0x54; // dump.cs:952781; fields.csv:85896
} // namespace Static
} // namespace PlayerCamera

// WNEngine.AvatarModelComponent
namespace AvatarModelComponent {
inline constexpr std::size_t m_LocalPlayer1PMesh = 0x28; // dump.cs:909631; fields.csv:79362
inline constexpr std::size_t m_LocalPlayer3PMesh = 0x30; // dump.cs:909632; fields.csv:79363
inline constexpr std::size_t m_HeadTransform = 0x80; // dump.cs:909643; fields.csv:79374
inline constexpr std::size_t m_SpinTransform = 0x78; // dump.cs:909642; fields.csv:79373
} // namespace AvatarModelComponent

// WNEngine.AvatarSkinnedMeshRendererData
namespace AvatarSkinnedMeshRendererData {
inline constexpr std::size_t m_BoneList = 0x18; // dump.cs:1029865; fields.csv:104468
inline constexpr std::size_t m_RootBone = 0x20; // dump.cs:1029866; fields.csv:104469
} // namespace AvatarSkinnedMeshRendererData

// WNGameBase.GPUSkinRenderer
namespace GPUSkinRenderer {
inline constexpr std::size_t bones = 0x20; // dump.cs:1371226; fields.csv:184434
} // namespace GPUSkinRenderer

// GPUSkinRendererAnyBones
namespace GPUSkinRendererAnyBones {
inline constexpr std::size_t m_Bones = 0x20; // dump.cs:1371346; fields.csv:184455
inline constexpr std::size_t m_BindPoses = 0x30; // dump.cs:1371348; fields.csv:184457
inline constexpr std::size_t m_BonePalette = 0x38; // dump.cs:1371349; fields.csv:184458
} // namespace GPUSkinRendererAnyBones

// WNPVPGame.PVPPlayerPawn
namespace PVPPlayerPawn {
inline constexpr std::size_t m_RagdollBoneInfos = 0x1318; // dump.cs:1906398; fields.csv:268972
inline constexpr std::size_t m_PuppetMasterComponent = 0x12e8; // dump.cs:1906388; fields.csv:268962
} // namespace PVPPlayerPawn

namespace ManagedTransformArray {
// Proven by captured AddBoneToHierarchy code (RVA 0x7E17844).
inline constexpr std::size_t length = 0x18;
inline constexpr std::size_t data = 0x20;
inline constexpr std::size_t stride = 8;
}

// Semantic Animator API IDs, NOT mesh bone array indices.
enum class HumanBodyBone : std::int32_t {
    Hips = 0,
    LeftUpperLeg = 1,
    RightUpperLeg = 2,
    LeftLowerLeg = 3,
    RightLowerLeg = 4,
    LeftFoot = 5,
    RightFoot = 6,
    Spine = 7,
    Chest = 8,
    UpperChest = 54,
    Neck = 9,
    Head = 10,
    LeftShoulder = 11,
    RightShoulder = 12,
    LeftUpperArm = 13,
    RightUpperArm = 14,
    LeftLowerArm = 15,
    RightLowerArm = 16,
    LeftHand = 17,
    RightHand = 18,
    LeftToes = 19,
    RightToes = 20,
    LeftEye = 21,
    RightEye = 22,
    Jaw = 23,
    LeftThumbProximal = 24,
    LeftThumbIntermediate = 25,
    LeftThumbDistal = 26,
    LeftIndexProximal = 27,
    LeftIndexIntermediate = 28,
    LeftIndexDistal = 29,
    LeftMiddleProximal = 30,
    LeftMiddleIntermediate = 31,
    LeftMiddleDistal = 32,
    LeftRingProximal = 33,
    LeftRingIntermediate = 34,
    LeftRingDistal = 35,
    LeftLittleProximal = 36,
    LeftLittleIntermediate = 37,
    LeftLittleDistal = 38,
    RightThumbProximal = 39,
    RightThumbIntermediate = 40,
    RightThumbDistal = 41,
    RightIndexProximal = 42,
    RightIndexIntermediate = 43,
    RightIndexDistal = 44,
    RightMiddleProximal = 45,
    RightMiddleIntermediate = 46,
    RightMiddleDistal = 47,
    RightRingProximal = 48,
    RightRingIntermediate = 49,
    RightRingDistal = 50,
    RightLittleProximal = 51,
    RightLittleIntermediate = 52,
    RightLittleDistal = 53,
    LastBone = 55,
};

namespace Methods { // code RVAs, not memory field offsets
inline constexpr std::uint64_t Transform_get_position = 0x92B8A70;
inline constexpr std::uint64_t Transform_INTERNAL_get_position = 0x92B8AA0;
inline constexpr std::uint64_t Transform_get_parent = 0x92B94B0;
inline constexpr std::uint64_t Transform_get_localToWorldMatrix = 0x92B976C;
inline constexpr std::uint64_t Transform_INTERNAL_get_localToWorldMatrix = 0x92B97B8;
inline constexpr std::uint64_t Camera_get_worldToCameraMatrix = 0x959908C;
inline constexpr std::uint64_t Camera_INTERNAL_get_worldToCameraMatrix = 0x95990D8;
inline constexpr std::uint64_t Camera_get_projectionMatrix = 0x9599220;
inline constexpr std::uint64_t Camera_INTERNAL_get_projectionMatrix = 0x959926C;
inline constexpr std::uint64_t Camera_WorldToScreenPoint = 0x959A628;
inline constexpr std::uint64_t Camera_INTERNAL_CALL_WorldToScreenPoint = 0x959A668;
inline constexpr std::uint64_t SkinnedMeshRenderer_get_bones = 0x9689F1C;
inline constexpr std::uint64_t SkinnedMeshRenderer_get_rootBone = 0x9689FEC;
inline constexpr std::uint64_t Animator_GetBoneTransform = 0x8E1EA80;
inline constexpr std::uint64_t Pawn_get_HeadBoneTransform = 0x43AF5F0;
inline constexpr std::uint64_t Pawn_get_NeckBoneTransform = 0x43AF6A4;
inline constexpr std::uint64_t Pawn_get_HipsBoneTransform = 0x43AF744;
inline constexpr std::uint64_t Pawn_get_LeftAnkleBoneTransform = 0x43AF7E4;
inline constexpr std::uint64_t Pawn_get_RightAnkleBoneTransform = 0x43AF884;
inline constexpr std::uint64_t BipedReferences_AutoDetectReferences = 0x7E16508;
inline constexpr std::uint64_t BipedReferences_AssignHumanoidReferences = 0x7E166A8;
inline constexpr std::uint64_t BipedReferences_AddBoneToHierarchy = 0x7E17844;
inline constexpr std::uint64_t AnimationEventHandler_AutoDetectBipedReferences = 0x893FA34;
inline constexpr std::uint64_t AnimationEventHandler_CheckAutoDetectBipedReferences = 0x893FDC0;
} // namespace Methods
} // namespace cfm::sdk
