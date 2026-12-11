#pragma once
#include "cfm/reader.hpp"
#include "live_pawn_root.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace cfm {

struct ProtectedRosterMapping {
    std::uint64_t field=0;
    std::uint64_t original_container=0;
    std::uint64_t alias=0;
    std::uint64_t flags=0;
    bool operator==(const ProtectedRosterMapping& other) const {
        return field==other.field&&original_container==other.original_container&&
            alias==other.alias&&flags==other.flags;
    }
};

struct ProtectedPlayerInfoRecord {
    std::uint64_t pawn=0;
    std::uint64_t field=0;
    std::uint64_t original=0;
    std::uint64_t alias=0;
    std::uint64_t flags=0;
    bool operator==(const ProtectedPlayerInfoRecord& other) const {
        return pawn==other.pawn&&field==other.field&&original==other.original&&
            alias==other.alias&&flags==other.flags;
    }
};

struct ProtectedFieldsSnapshot {
    bool active=false;
    // thunk, handler, owner, first link, second link, bridge.
    std::array<std::uint64_t,6> route{};
    ProtectedRosterMapping roster{};
    std::uint64_t info_count=0;
    // The bridge stores records in the 0x120..0x4f0 window.  The old parser
    // capped this at six entries because the first capture happened to have
    // six mappings.  A team/replay transition can temporarily expose the
    // complete roster (well above six players), making info_count look
    // malformed and rejecting every scene forever.  Keep the bound derived
    // from the captured bridge size so all records can be validated without
    // reading past the already verified snapshot.
    // The roster mapping begins at 0x4f0, so it is not part of the record
    // area even though the enclosing bridge read continues to 0x520.
    static constexpr std::size_t kMaxInfoRecords=(0x4f0-0x120)/0x28;
    std::array<ProtectedPlayerInfoRecord,kMaxInfoRecords> info_records{};
    std::uint64_t list=0;
    bool operator==(const ProtectedFieldsSnapshot& other) const {
        return active==other.active&&route==other.route&&roster==other.roster&&
            info_count==other.info_count&&info_records==other.info_records&&list==other.list;
    }
};

namespace protected_fields_detail {
inline constexpr std::uint64_t kAllPawnsRva=0x63e7268;
inline constexpr std::uint64_t kMappingFlags=0x100000001ULL;
inline constexpr std::size_t kRosterField=0x70;
inline constexpr std::size_t kPlayerInfoField=0x418;

inline bool Pointer(std::uint64_t value) {
    return value>=0x10000&&value<(1ULL<<48)&&(value&7)==0;
}
template<class T>
inline bool Read(const MemoryRead& read,std::uint64_t pointer,std::size_t offset,T& out) {
    out={};
    if(!read||!Pointer(pointer)||offset>=(1ULL<<48)-pointer||
       sizeof(T)>(1ULL<<48)-pointer-offset)return false;
    if(read(pointer+offset,&out,sizeof(out)))return true;
    out={};
    return false;
}
template<class T,std::size_t N>
inline T Field(const std::array<std::uint8_t,N>& bytes,std::size_t offset) {
    T value{};
    std::memcpy(&value,bytes.data()+offset,sizeof(value));
    return value;
}

// CF 1.0.580.880 ARM64 captures: AllPawns.bin, AllPawns-thunk.bin and
// AllPawns-handler.bin. The literal handler address is the only relocated
// value in the captured thunk window. The handler uses its own page via ADRP.
inline bool Route(const MemoryRead& read,std::uint64_t base,ProtectedFieldsSnapshot& out,
                  std::string* failure=nullptr) {
    const auto fail=[&](const char* stage){if(failure)*failure=stage;return false;};
    std::array<std::uint32_t,7> entry{};
    constexpr std::array<std::uint32_t,7> original{
        0xb9409809,0xf9403808,0x320003ea,0x331f792a,
        0xb900980a,0xaa0803e0,0xd65f03c0};
    constexpr std::array<std::uint32_t,4> patched{
        0xb9409809,0xf9403808,0x58000050,0xd61f0200};
    if(!Read(read,base,kAllPawnsRva,entry))return fail("route_entry_read");
    if(entry==original)return true;
    for(std::size_t i=0;i<patched.size();++i)if(entry[i]!=patched[i])return fail("route_entry_pattern");
    if(entry[6]!=0xd65f03c0)return fail("route_entry_return");
    std::memcpy(&out.route[0],entry.data()+4,sizeof(out.route[0]));
    const auto thunk=out.route[0];
    constexpr std::array<std::uint32_t,64> thunk_code{
        0xa93e77fe,0xa93d77fc,0xa93c6ffa,0xa93b67f8,
        0xa93a5ff6,0xa93957f4,0xa9384ff2,0xa93747f0,
        0xa9363fee,0xa93537ec,0xa9342fea,0xa93327e8,
        0xa9321fe6,0xa93117e4,0xa9300fe2,0xa92f07e0,
        0xad36fffe,0xad35f7fc,0xad34effa,0xad33e7f8,
        0xad32dff6,0xad31d7f4,0xad30cff2,0xad2fc7f0,
        0xad2ebfee,0xad2db7ec,0xad2cafea,0xad2ba7e8,
        0xad2a9fe6,0xad2997e4,0xad288fe2,0xad2787e0,
        0xd53b4201,0xf81f03e1,0xd10c43ff,0x58fffb60,
        0x910003e1,0x100000be,0x58000050,0xd61f0200,
        0,0,0x910c43ff,0xf85f03e1,
        0xa97e77fe,0xa97d77fc,0xa97c6ffa,0xa97b67f8,
        0xa97a5ff6,0xa97957f4,0xa9784ff2,0xa97747f0,
        0xa9763fee,0xa97537ec,0xa9742fea,0xa97327e8,
        0xa9721fe6,0xa97117e4,0xa9700fe2,0xad76fffe,
        0xad75f7fc,0xad74effa,0xad73e7f8,0xad72dff6};
    std::array<std::uint32_t,64> actual_thunk{};
    if(!Read(read,thunk,0,actual_thunk))return fail("route_thunk_read");
    for(std::size_t i=0;i<thunk_code.size();++i)
        if(i!=40&&i!=41&&actual_thunk[i]!=thunk_code[i])return fail("route_thunk_pattern");
    std::memcpy(&out.route[1],actual_thunk.data()+40,sizeof(out.route[1]));
    const auto handler=out.route[1];
    if(!Pointer(handler)||(handler&0xfff)!=0)return fail("route_handler_pointer");
    constexpr std::array<std::uint32_t,60> handler_code{
        0xd503201f,0xd503201f,0xd503201f,0xd503201f,
        0xd503201f,0xd503201f,0xd503201f,0xd503201f,
        0xd503201f,0xd503201f,0xd503201f,0xd503201f,
        0xd503201f,0xd503201f,0xd503201f,0xd503201f,
        0xd503201f,0xd503201f,0x90000008,0xf9409909,
        0xb4000049,0x14000016,0xf9401009,0xf9009909,
        0x14000013,0xe7f000f0,0x90000008,0xf9409908,
        0xf9401903,0xd61f0060,0x90000008,0xf9409908,
        0xf9401503,0xd61f0060,0x90000008,0xf9409908,
        0xaa0103e2,0x2a1f03e1,0xf9401503,0xd61f0060,
        0x90000008,0xf9409900,0xd65f03c0,0xf9400808,
        0xf9400908,0xf9400108,0xf140051f,0x54000169,
        0xb9450d09,0x7100053f,0x54000101,0xf9427d08,
        0xf140051f,0x540000a9,0xf9403908,0xf140051f,
        0x54000049,0xf9012028,0xd65f03c0,0xd503201f};
    std::array<std::uint32_t,60> actual_handler{};
    if(!Read(read,handler,0,actual_handler))return fail("route_handler_read");
    if(actual_handler!=handler_code)return fail("route_handler_pattern");
    if(thunk<0x10008)return fail("route_thunk_address");
    if(!Read(read,thunk-8,0,out.route[2]))return fail("route_owner_read");
    if(!Read(read,out.route[2],0x10,out.route[3]))return fail("route_link1_read");
    if(!Read(read,out.route[3],0x10,out.route[4]))return fail("route_link2_read");
    if(!Read(read,out.route[4],0,out.route[5]))return fail("route_bridge_read");
    if(!Pointer(out.route[5]))return fail("route_bridge_pointer");
    out.active=true;
    return true;
}

inline bool ReadOnce(const MemoryRead& read,std::uint64_t base,std::uint64_t current_game,
                     ProtectedFieldsSnapshot& out,std::string* failure=nullptr) {
    const auto fail=[&](const char* stage){if(failure)*failure=stage;return false;};
    out={};
    if(!Pointer(current_game)||current_game>(1ULL<<48)-kRosterField-8||
       !Route(read,base,out,failure)) {
        if(failure&&failure->empty())*failure="current_game";
        return false;
    }
    if(!out.active)return true;
    std::array<std::uint8_t,0x520> bridge{};
    if(!Read(read,out.route[5],0,bridge))return fail("bridge_read");
    out.roster={Field<std::uint64_t>(bridge,0x4f0),Field<std::uint64_t>(bridge,0x4f8),
        Field<std::uint64_t>(bridge,0x500),Field<std::uint64_t>(bridge,0x508)};
    std::uint64_t raw_list=0;
    if(out.roster.field!=current_game+kRosterField)return fail("roster_field");
    if(out.roster.flags!=kMappingFlags)return fail("roster_flags");
    if(!Pointer(out.roster.original_container))return fail("roster_container_pointer");
    if(!Pointer(out.roster.alias))return fail("roster_alias_pointer");
    if(!Read(read,current_game,kRosterField,raw_list))return fail("roster_raw_read");
    if(raw_list!=out.roster.alias)return fail("roster_alias_mismatch");
    if(!Read(read,out.roster.original_container,kRosterField,out.list))return fail("roster_list_read");
    if(!Pointer(out.list))return fail("roster_list_pointer");
    out.info_count=Field<std::uint64_t>(bridge,0x118);
    if(out.info_count>out.info_records.size()) {
        if(failure)*failure="info_count."+std::to_string(out.info_count);
        return false;
    }
    for(std::size_t i=0;i<out.info_count;++i){
        const auto offset=0x120+i*0x28;
        auto& record=out.info_records[i];
        record={Field<std::uint64_t>(bridge,offset),Field<std::uint64_t>(bridge,offset+8),
            Field<std::uint64_t>(bridge,offset+16),Field<std::uint64_t>(bridge,offset+24),
            Field<std::uint64_t>(bridge,offset+32)};
        if(!Pointer(record.pawn)||record.pawn>(1ULL<<48)-kPlayerInfoField-8){
            if(failure)*failure="info["+std::to_string(i)+"].pawn";return false;
        }
        if(record.field!=record.pawn+kPlayerInfoField){
            if(failure)*failure="info["+std::to_string(i)+"].field";return false;
        }
        if(!Pointer(record.original)){
            if(failure)*failure="info["+std::to_string(i)+"].original";return false;
        }
        if(!Pointer(record.alias)){
            if(failure)*failure="info["+std::to_string(i)+"].alias";return false;
        }
        if(record.flags!=kMappingFlags){
            if(failure)*failure="info["+std::to_string(i)+"].flags";return false;
        }
        for(std::size_t j=0;j<i;++j)
            if(out.info_records[j].pawn==record.pawn){
                if(failure)*failure="info_duplicate";return false;
            }
    }
    return true;
}
} // namespace protected_fields_detail

// A normal, unpatched getter succeeds with active=false. A different patch,
// invalid mapping, short read or changing route fails without publishing it.
// Callers also compare snapshots around the complete scene read.
inline bool ReadProtectedFields(const MemoryRead& read,std::uint64_t base,
                                std::uint64_t current_game,ProtectedFieldsSnapshot& out,
                                std::string* failure=nullptr) {
    out={};
    ProtectedFieldsSnapshot first,again;
    std::string detail;
    if(!protected_fields_detail::ReadOnce(read,base,current_game,first,&detail)){
        if(failure)*failure="first."+detail;return false;
    }
    detail.clear();
    if(!protected_fields_detail::ReadOnce(read,base,current_game,again,&detail)){
        if(failure)*failure="second."+detail;return false;
    }
    if(!(first==again)){
        if(failure)*failure="snapshot_mismatch";return false;
    }
    out=first;
    return true;
}

// The transient shadow is used for BOTH cached Transform and PlayerInfo.
// It is not a PlayerInfo object. Recover only a live, validated bridge record
// for this pawn/game, backed by the current native ownership graph.
inline bool ProtectedInfoShadow(const MemoryRead& read,const ProtectedFieldsSnapshot& snapshot,
                                const ProtectedPlayerInfoRecord& record,std::uint64_t raw) {
    using namespace protected_fields_detail;
    std::uint64_t root=0,game=0,type=0;
    PawnRootIdentity owner;
    if(!snapshot.active||snapshot.roster.flags!=kMappingFlags||
       !Pointer(snapshot.roster.field)||!Pointer(raw)||snapshot.roster.field<kRosterField||
       !Read(read,record.pawn,0x18,root)||root!=raw||
       !Read(read,record.pawn,0x40,game)||game!=snapshot.roster.field-kRosterField||
       !ReadPawnRootIdentity(read,record.pawn,owner)||!Read(read,record.original,0,type)||!Pointer(type))return false;
    const auto original_type=type;
    bool player_info=false;
    for(unsigned depth=0;depth<16&&Pointer(type);++depth){
        std::uint64_t name=0,ns=0;std::array<char,11> n{};std::array<char,9> space{};
        if(!Read(read,type,0x10,name)||!Read(read,type,0x18,ns)||(name<0x10000||name>=(1ULL<<48)-11)||(ns<0x10000||ns>=(1ULL<<48)-9))return false;
        // Metadata strings are not object fields and need not be aligned.
        if(!read(name,n.data(),n.size())||!read(ns,space.data(),space.size()))return false;
        if(!std::memcmp(n.data(),"PlayerInfo",11)&&!std::memcmp(space.data(),"WNEngine",9)){player_info=true;break;}
        if(!Read(read,type,0x48,type))return false;
    }
    std::int32_t camp=-1;std::uint64_t again=0;PawnRootIdentity owner_after;
    return player_info&&Read(read,record.original,0,again)&&again==original_type&&
        Read(read,record.original,0x138,camp)&&camp>=0&&camp<=6&&
        Read(read,record.pawn,0x18,again)&&again==raw&&
        Read(read,record.pawn,0x40,again)&&again==game&&
        ReadPawnRootIdentity(read,record.pawn,owner_after)&&owner==owner_after;
}

// A mapping can be temporarily installed or restored for one actor while the
// bridge metadata remains stable. Validate that actor's live field here, so
// an unavailable actor cannot reject the other actors' metadata snapshot.
// Unknown mapped values fail closed unless the live shadow, current native
// owner, game and original PlayerInfo type all validate; unmapped actors
// retain their normal data path and never borrow another record.
inline bool ResolveProtectedPlayerInfo(const MemoryRead& read,const ProtectedFieldsSnapshot& snapshot,
                                      std::uint64_t pawn,std::uint64_t raw_info,std::uint64_t& out) {
    using namespace protected_fields_detail;
    out=raw_info;
    if(!snapshot.active)return true;
    if(snapshot.info_count>snapshot.info_records.size()){out=0;return false;}
    for(std::size_t i=0;i<snapshot.info_count;++i){
        const auto& record=snapshot.info_records[i];
        if(record.pawn!=pawn)continue;
        out=0;
        if(!Pointer(pawn)||pawn>(1ULL<<48)-kPlayerInfoField-8||
           record.field!=pawn+kPlayerInfoField||record.flags!=kMappingFlags||
           !Pointer(record.original)||!Pointer(record.alias)||
           (raw_info!=record.alias&&raw_info!=record.original&&
            !ProtectedInfoShadow(read,snapshot,record,raw_info)))return false;
        std::uint64_t current=0;
        if(!Read(read,pawn,kPlayerInfoField,current)||current!=raw_info)return false;
        out=record.original;
        return true;
    }
    return true;
}

// The caller supplied a freshly read field. If that field switches while we
// validate it, retry the ENTIRE metadata resolution once using the new live
// value. Never reuse an earlier camp or original pointer, and never retry an
// unchanged invalid shadow/owner. Scene finalization still checks that the
// resulting info identity and camp match the beginning of the pose read.
inline bool ResolveStablePlayerInfo(const MemoryRead& read,const ProtectedFieldsSnapshot& snapshot,
                                   std::uint64_t pawn,std::uint64_t& raw_info,
                                   std::uint64_t& out,std::int32_t& camp) {
    using namespace protected_fields_detail;
    out=0;camp=0;
    for(unsigned attempt=0;attempt<2;++attempt){
        std::uint64_t candidate=0,current=0;std::int32_t candidate_camp=-1;
        const bool valid=ResolveProtectedPlayerInfo(read,snapshot,pawn,raw_info,candidate)&&
            Read(read,candidate,0x138,candidate_camp)&&candidate_camp>=0&&candidate_camp<=6;
        if(!Read(read,pawn,kPlayerInfoField,current))return false;
        if(valid&&current==raw_info){out=candidate;camp=candidate_camp;return true;}
        if(attempt||current==raw_info||!Pointer(current))return false;
        raw_info=current;
    }
    return false;
}

} // namespace cfm
