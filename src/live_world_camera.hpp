#pragma once
#include "cfm/reader.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace cfm::detail {
namespace world_camera_detail {
inline bool Pointer(std::uint64_t address) {
    return address>=0x10000 && address<(std::uint64_t{1}<<48) && (address&7)==0;
}

template<class T>
inline bool Read(const MemoryRead& read,std::uint64_t address,std::size_t offset,T& value) {
    value={};
    constexpr auto limit=std::uint64_t{1}<<48;
    if(!read || !Pointer(address) || offset>=limit-address ||
       sizeof(T)>limit-address-offset) return false;
    if(read(address+offset,&value,sizeof(T))) return true;
    value={};
    return false;
}

struct Component {
    std::uint32_t type=0,reserved=0;
    std::uint64_t native=0;
};
static_assert(sizeof(Component)==16,"Unity GameObject component entry ABI");

struct Snapshot {
    std::uint64_t first_person=0,world=0,vr=0,player_camera=0;
    std::uint64_t controller=0,managed=0,transform=0,native_transform=0;
    std::uint64_t game_object=0,entries=0,count=0,native_camera=0;
    std::array<Component,64> components{};
};

inline bool ReadSnapshot(const MemoryRead& read,std::uint64_t fields,
                         std::uint64_t controller,Snapshot& out) {
    out={};
    // Verified PlayerCamera static/instance fields and Unity component layout.
    if(!Read(read,fields,0x8,out.first_person) ||
       !Read(read,fields,0x10,out.world) ||
       !Read(read,fields,0x28,out.vr) ||
       !Read(read,fields,0x18,out.player_camera) || !Pointer(out.player_camera) ||
       !Read(read,out.player_camera,0x68,out.controller) || out.controller!=controller ||
       !Read(read,out.player_camera,0x100,out.managed) || !Pointer(out.managed) ||
       out.managed==out.first_person ||
       (out.managed!=out.world && out.managed!=out.vr) ||
       !Read(read,out.player_camera,0x18,out.transform) || !Pointer(out.transform) ||
       !Read(read,out.transform,0x10,out.native_transform) || !Pointer(out.native_transform) ||
       !Read(read,out.native_transform,0x38,out.game_object) || !Pointer(out.game_object) ||
       !Read(read,out.game_object,0x38,out.entries) || !Pointer(out.entries) ||
       !Read(read,out.game_object,0x48,out.count) || !out.count || out.count>out.components.size())
        return false;

    const auto bytes=static_cast<std::size_t>(out.count)*sizeof(Component);
    constexpr auto limit=std::uint64_t{1}<<48;
    if(bytes>limit-out.entries || !read(out.entries,out.components.data(),bytes)) return false;
    bool has_transform=false;
    for(std::size_t i=0;i<out.count;++i) {
        const auto& component=out.components[i];
        if((component.type==114 || component.type==115) && component.native==out.native_transform)
            has_transform=true;
        if(component.type!=17) continue;
        std::uint64_t managed=0,owner=0;
        if(!Pointer(component.native) || !Read(read,component.native,0x30,managed) ||
           !Pointer(managed) || !Read(read,component.native,0x38,owner) ||
           owner!=out.game_object) return false;
        if(managed!=out.managed) continue;
        // Reject an ambiguous table instead of selecting its first camera.
        if(out.native_camera && out.native_camera!=component.native) return false;
        out.native_camera=component.native;
    }
    return has_transform && Pointer(out.native_camera);
}

inline bool Same(const Snapshot& a,const Snapshot& b) {
    if(a.first_person!=b.first_person || a.world!=b.world || a.vr!=b.vr ||
       a.player_camera!=b.player_camera || a.controller!=b.controller ||
       a.managed!=b.managed || a.transform!=b.transform ||
       a.native_transform!=b.native_transform || a.game_object!=b.game_object ||
       a.entries!=b.entries || a.count!=b.count || a.native_camera!=b.native_camera)
        return false;
    for(std::size_t i=0;i<a.count;++i)
        if(a.components[i].type!=b.components[i].type ||
           a.components[i].reserved!=b.components[i].reserved ||
           a.components[i].native!=b.components[i].native) return false;
    return true;
}
} // namespace world_camera_detail

// Fallback only: try the normal managed WorldCamera/VR matrices first. The
// current camera must explicitly match one of those static fields, never 1P.
// This recovers its native Camera from the verified world Transform's owner;
// it does not depend on a possibly protected managed Camera +0x10 pointer.
inline bool ResolveWorldCameraNative(const MemoryRead& read,std::uint64_t camera_static_fields,
                                     std::uint64_t controller,std::uint64_t& managed,
                                     std::uint64_t& native) {
    managed=0;native=0;
    if(!read || !world_camera_detail::Pointer(camera_static_fields) ||
       !world_camera_detail::Pointer(controller)) return false;
    world_camera_detail::Snapshot before,after;
    if(!world_camera_detail::ReadSnapshot(read,camera_static_fields,controller,before) ||
       !world_camera_detail::ReadSnapshot(read,camera_static_fields,controller,after) ||
       !world_camera_detail::Same(before,after)) return false;
    managed=before.managed;native=before.native_camera;
    return true;
}
} // namespace cfm::detail
