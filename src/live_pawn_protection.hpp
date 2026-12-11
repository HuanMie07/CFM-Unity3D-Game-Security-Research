#pragma once
#include "cfm/live_offsets.hpp"
#include "cfm/reader.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace cfm {
namespace pawn_protection_detail {
inline bool Ptr(std::uint64_t p){return p>=0x10000&&p<(1ULL<<48)&&(p&7)==0;}
template<class T> inline bool Read(const MemoryRead& read,std::uint64_t p,std::size_t off,T& out){
    out={};return read&&Ptr(p)&&off<(1ULL<<48)-p&&read(p+off,&out,sizeof(out));
}
} // namespace pawn_protection_detail

// CF 1.0.580.880 can store encoded references in AllPlayerPawns. Resolve
// the live List<Pawn>.get_Item route; never retain an address from a previous
// process or run any of the target's code in the overlay.
struct PawnProtection {
    bool encoded=false;
    std::array<std::uint64_t,6> route{}; // thunk, record, handler, object, entry, key
    std::array<std::uint64_t,9> context{}; // identity, module, two lists/modes, local pawn, item arrays
    bool operator==(const PawnProtection& other) const {
        return encoded==other.encoded&&route==other.route&&context==other.context;
    }
};

// The protected getter's route is scoped to the current world/list/key.  The
// local pawn is also copied into the decoder context, but that one field is
// expected to change when the controller is replaced by a side-switch or a
// death-replay observer.  Treating the pawn as part of the session identity
// makes an otherwise stable roster fail closed for the entire transition.
// Keep the strict equality operator above for ordinary snapshot checks and
// use this compatibility predicate only in the explicit-faction transition
// path.
inline bool SamePawnProtectionSession(const PawnProtection& a,
                                      const PawnProtection& b) {
    if(a.encoded!=b.encoded||a.route!=b.route)return false;
    for(std::size_t i=0;i<a.context.size();++i){
        if(i==6)continue; // route-bound local pawn/controller identity
        if(a.context[i]!=b.context[i])return false;
    }
    return true;
}
inline bool ReadPawnProtection(const MemoryRead& read,std::uint64_t base,std::uint64_t list,
                        std::uint64_t localpawn,PawnProtection& out) {
    using pawn_protection_detail::Read;
    using pawn_protection_detail::Ptr;
    out={};
    std::array<std::uint32_t,6> load{};
    constexpr std::array<std::uint32_t,4> patched_load{
        0x8b33ce88,0xf9401100,0x58000050,0xd61f0200};
    if(!Read(read,base,0x306c568,load))return false;
    if(!std::equal(patched_load.begin(),patched_load.end(),load.begin()))return true;
    std::memcpy(&out.route[0],load.data()+4,8);
    const auto thunk=out.route[0];
    constexpr std::array<std::uint32_t,4> thunk_prologue{
        0xa93e77fe,0xa93d77fc,0xa93c6ffa,0xa93b67f8};
    constexpr std::array<std::uint32_t,5> thunk_call{
        0xd10c43ff,0x910003e0,0x58000621,0xf9400423,0xd63f0060};
    std::array<std::uint32_t,4> prologue{};
    std::array<std::uint32_t,5> call{};
    if(!Read(read,thunk,0,prologue)||prologue!=thunk_prologue||
       !Read(read,thunk,0x88,call)||call!=thunk_call||
       !Read(read,thunk,0x154,out.route[1])||
       !Read(read,out.route[1],8,out.route[2])||!Ptr(out.route[2])||
       !Read(read,out.route[1],0x18,out.route[3])||
       !Read(read,out.route[3],0x68,out.route[4])||!Ptr(out.route[4]))return false;
    const auto entry=out.route[4];
    std::array<std::uint8_t,0x1a4> decoder{};
    std::array<std::uint64_t,8> targets{};
    std::array<std::uint32_t,8> main{};
    constexpr std::array<std::uint32_t,8> main_prologue{
        0xa9ba7bfd,0xa9016ffc,0x910003fd,0xa90267fa,
        0xa9035ff8,0xa90457f6,0xa9054ff4,0xd10543ff};
    if(!Read(read,entry,0x408,decoder)||!Read(read,entry,0x5ac,main)||
       main!=main_prologue||!Read(read,entry,0x1c30+19*8,targets))return false;
    // The fingerprint covers the complete integer decoder, including its
    // constants and instructions. Its relocated branch table is checked too.
    std::uint64_t hash=14695981039346656037ULL;
    for(auto byte:decoder)hash=(hash^byte)*1099511628211ULL;
    if(hash!=0x55db851551567cb4ULL)return false;
    constexpr std::array<std::uint64_t,8> target_offsets{
        0x468,0x4ec,0x47c,0x4bc,0x4d4,0x48c,0x5a0,0x504};
    for(std::size_t i=0;i<targets.size();++i)
        if(targets[i]!=entry+target_offsets[i])return false;
    if(!Read(read,entry,0x1c08,out.route[5]))return false;
    constexpr std::array<std::size_t,7> fields{0,0x20,0x28,0x30,0x38,0x40,0x48};
    for(std::size_t i=0;i<fields.size();++i)
        if(!Read(read,out.route[5],fields[i],out.context[i]))return false;
    if(out.context[4]>1||out.context[5]>1)return false;
    std::uint64_t items=0;
    if(!Read(read,list,live_offsets::List::Items,items)||!Ptr(items))return false;
    for(std::size_t i=0;i<2;++i){
        if(!out.context[4+i])continue;
        if(out.context[1]!=base||!Read(read,out.context[2+i],live_offsets::List::Items,out.context[7+i])||
           !Ptr(out.context[7+i]))return false;
        // The runtime compares the shared item allocation, not List identity.
        if(out.context[7+i]==items){
            // Zero requests only decoder/list validation. Its passthrough
            // marker is not proof of the current controlled pawn and must not
            // independently hide a player. A supplied expected pawn is checked.
            if(!Ptr(out.context[6])||(Ptr(localpawn)&&out.context[6]!=localpawn))return false;
            out.encoded=true;
        }
    }
    return true;
}
inline std::uint64_t DecodePawn(std::uint64_t value,std::uint64_t key) {
    value^=key*0xd6e8feb86659fd93ULL;
    for(int round=3;round>=0;--round){
        const unsigned shift=static_cast<unsigned>(round)+5;
        value=(value>>shift)|(value<<(64-shift));
        const std::uint64_t k=key+static_cast<std::uint64_t>(round)*0x94d049bb133111ebULL;
        const std::uint64_t a=static_cast<std::uint32_t>(value)^k;
        const auto b=static_cast<std::uint32_t>((a*0xa3b1953555c34a2fULL)>>51)|
                     (static_cast<std::uint32_t>(a)*0x6945e000U);
        const auto mixed=b^static_cast<std::uint32_t>((k>>3)|(k<<7));
        value^=static_cast<std::uint64_t>(mixed)<<32;
    }
    return value;
}
} // namespace cfm
