#pragma once
#include "cfm/ballistic.hpp"
#include "cfm/reader.hpp"
#include "cfm/live_offsets.hpp"
#include <cmath>
#include <cstring>
#include <unordered_set>
namespace cfm {
namespace live_ballistic_detail {
using U=std::uint64_t;
inline bool Pointer(U p){return p>=0x10000&&p<(U{1}<<48)&&(p&7)==0;}
template<class T>bool Read(const MemoryRead& read,U p,std::size_t off,T& out){
    out={};if(!read||!Pointer(p)||off>=(U{1}<<48)-p||sizeof(T)>(U{1}<<48)-p-off)return false;
    if(read(p+off,&out,sizeof(out)))return true;out={};return false;
}
inline bool Layout(const MemoryRead& read,U base){
    // Active CF 1.0.580.880 getters and the native firing calculation.
    // Do not compare the relocated setter thunk immediately after AimRotation.
    for(auto [rva,code]:std::array<std::pair<U,std::uint32_t>,12>{{
        {0x439626c,0xbd41c800},{0x4396270,0xbd41cc01},{0x4396274,0xbd41d002},
        {0x4396278,0xbd41d403},{0x439627c,0xd65f03c0},
        {0x41ada10,0xbd43326c},{0x41ada14,0xbd43366b},
        {0x41ada50,0x1e2c3929},{0x41ada54,0x1e2b294a},
        {0x41a2198,0x394f4000},{0x3d81c5c,0xf940ba60},{0x3d8212c,0xb94182a1}}}){
        std::uint32_t actual=0;if(!Read(read,base,rva,actual)||actual!=code)return false;
    }return true;
}
inline bool InstantClass(const MemoryRead& read,U type){
    std::unordered_set<U> seen;
    for(unsigned depth=0;depth<32&&Pointer(type)&&seen.insert(type).second;++depth){
        U name=0,space=0;
        std::array<char,sizeof("WeaponFireComponent_Instant")> n{};std::array<char,9> ns{};
        if(!Read(read,type,0x10,name)||!Read(read,type,0x18,space)||
           name<0x10000||name>(U{1}<<48)-n.size()||space<0x10000||space>(U{1}<<48)-ns.size()||
           !read(name,n.data(),n.size())||!read(space,ns.data(),ns.size()))return false;
        if(!std::memcmp(n.data(),"WeaponFireComponent_Instant",n.size())&&
           !std::memcmp(ns.data(),"WNEngine",ns.size()))return true;
        if(!Read(read,type,0x48,type))return false;
    }return false;
}
struct Capture {
    U global_type=0,fields=0,engine=0,local=0,controller=0,pawn_type=0,inventory=0,weapon=0,
      weapon_type=0,list=0,items=0,capacity=0,component=0,type=0;
    int mode=0,count=0,version=0,shots=0,inventory_type=0;
    std::uint8_t firing=0;
    std::array<float,4> aim{};
    std::array<float,2> punch{};
    bool SameIdentity(const Capture& b)const{
        return global_type==b.global_type&&fields==b.fields&&engine==b.engine&&local==b.local&&
            controller==b.controller&&pawn_type==b.pawn_type&&inventory==b.inventory&&weapon==b.weapon&&
            weapon_type==b.weapon_type&&list==b.list&&items==b.items&&capacity==b.capacity&&
            component==b.component&&type==b.type&&mode==b.mode&&count==b.count&&version==b.version&&
            inventory_type==b.inventory_type;
    }
    bool operator==(const Capture& b)const{
        return SameIdentity(b)&&shots==b.shots&&firing==b.firing&&aim==b.aim&&punch==b.punch;
    }
};
inline bool Collect(const MemoryRead& read,U base,const Frame& frame,Capture& c,const char*& stage){
    c={};U check=0;std::uint8_t alive=0,pubg=0;U inner=0;
    stage="world";
    if(!Read(read,frame.world_id,0x28,check)||check!=frame.game_id)return false;
    stage="local-controller";
    if(!Read(read,base,live_offsets::TypeInfo::GlobalEngineSlotRva,c.global_type)||
       !Read(read,c.global_type,0xa0,c.fields)||!Read(read,c.fields,0,c.engine)||
       !Read(read,c.engine,0x10,c.local)||!Read(read,c.local,0x28,c.controller)||
       !Read(read,c.controller,0x58,check)||check!=frame.local_pawn_id)return false;
    stage="pawn";
    if(!Read(read,frame.local_pawn_id,0,c.pawn_type)||
       !Read(read,c.pawn_type,0x990,check)||check!=base+0x439626c||
       !Read(read,frame.local_pawn_id,0x3f8,alive)||alive!=1)return false;
    stage="weapon";
    if(!Read(read,frame.local_pawn_id,0x120,c.inventory)||
       !Read(read,c.inventory,0x40,c.weapon)||c.weapon!=frame.local_weapon_id||
       !Read(read,c.weapon,0,c.weapon_type)||!Pointer(c.weapon_type)||
       !Read(read,c.weapon,0x58,c.inventory_type)||(c.inventory_type!=1&&c.inventory_type!=2)||
       !frame.weapon_type||c.inventory_type!=static_cast<int>(*frame.weapon_type))return false;
    stage="fire-mode";
    if(!Read(read,c.weapon,0x180,c.mode)||c.mode<0||c.mode>3)return false;
    stage="component-list";
    if(!Read(read,c.weapon,0x170,c.list)||!Read(read,c.list,0x10,c.items)||
       !Read(read,c.list,0x18,c.count)||c.count<=c.mode||c.count>8||
       !Read(read,c.list,0x1c,c.version)||!Read(read,c.items,0x18,c.capacity)||
       c.capacity<static_cast<U>(c.count)||c.capacity>64||
       !Read(read,c.items,0x20+c.mode*8,c.component)||!Read(read,c.component,0,c.type))return false;
    stage="component-class";
    if(!InstantClass(read,c.type)||!Read(read,c.type,0x280,check)||check!=base+0x41ad8f8||
       !Read(read,c.type,0x290,check)||check!=base+0x41adba4||
       !Read(read,c.type,0x190,check)||check!=base+0x41a2198)return false;
    stage="component-owner";
    if(!Read(read,c.component,0x10,check)||check!=c.weapon||
       !Read(read,c.component,0x28,check)||check!=frame.local_pawn_id)return false;
    stage="unsupported-component";
    if(!Read(read,c.component,0x3d0,pubg)||pubg||!Read(read,c.component,0x3d8,inner)||inner)return false;
    stage="firing-state";
    if(!Read(read,c.weapon,0x238,c.firing)||c.firing>1||!Read(read,c.weapon,0x240,c.shots)||c.shots<0)return false;
    stage="direction-input";
    if(!Read(read,frame.local_pawn_id,0x1c8,c.aim)||!Read(read,c.component,0x330,c.punch)||
       !InstantFireDirection(c.aim,{c.punch[0],c.punch[1]}))return false;
    // A disappearing local player or switched weapon must not publish even
    // if the following capture happens to find recycled allocations.
    stage="closing-identity";
    return Read(read,frame.world_id,0x28,check)&&check==frame.game_id&&
        Read(read,c.controller,0x58,check)&&check==frame.local_pawn_id&&
        Read(read,c.inventory,0x40,check)&&check==c.weapon;
}
}
inline bool ReadLiveBallisticSnapshot(const MemoryRead& read,std::uint64_t base,const Frame& frame,
                                      BallisticSnapshot& out,const char** read_stage=nullptr){
    using namespace live_ballistic_detail;out={};
    const char* unused=nullptr;auto& stage=read_stage?*read_stage:unused;
    stage="no-local-weapon";
    if(!frame.valid||!Pointer(frame.local_pawn_id)||!Pointer(frame.local_weapon_id))return false;
    stage="layout";if(!Layout(read,base))return false;
    for(unsigned attempt=0;attempt<2;++attempt){
        Capture a,b;
        if(!Collect(read,base,frame,a,stage)||!Collect(read,base,frame,b,stage))return false;
        if(!a.SameIdentity(b)){stage="identity-race";continue;}
        const bool direction_valid=a==b&&(!frame.firing.value_or(false)||frame.fire_pulse||b.firing);
        if(!direction_valid&&attempt==0)continue;
        out={frame.world_id,frame.game_id,frame.timestamp_ms,frame.local_pawn_id,frame.local_weapon_id,
             b.component,{},{}};
        out.direction_valid=direction_valid;
        if(direction_valid){
            const Vec2 recoil{b.punch[0],b.punch[1]};const auto direction=InstantFireDirection(b.aim,recoil);
            if(!direction){stage="direction-input";out={};return false;}
            out.direction=*direction;out.recoil_degrees=recoil;
        }
        // `shots` is read from weapon+0x240 in Collect().  Reuse that same
        // verified address for the optional hardware-watchpoint trigger;
        // never guess a field from an unvalidated object.
        out.shot_counter_address=b.weapon+0x240;
        stage=direction_valid?"ready":"identity-only";
        return true;
    }return false;
}
}
