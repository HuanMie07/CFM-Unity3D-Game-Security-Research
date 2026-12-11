#pragma once
#include "live_protected_fields.hpp"
#include <algorithm>
#include <unordered_map>
#include <vector>

namespace cfm {
namespace player_info_binding_detail {
using protected_fields_detail::Pointer;
using protected_fields_detail::Read;
inline bool ClassIs(const MemoryRead& read,std::uint64_t type,const char* wanted) {
    for(unsigned depth=0;depth<16&&Pointer(type);++depth){
        std::uint64_t name=0,space=0;std::array<char,32> n{};std::array<char,9> ns{};
        const auto length=std::strlen(wanted)+1;
        if(length>n.size()||!Read(read,type,0x10,name)||!Read(read,type,0x18,space)||
           name<0x10000||name>=(1ULL<<48)-length||space<0x10000||space>=(1ULL<<48)-ns.size()||
           !read(name,n.data(),length)||!read(space,ns.data(),ns.size()))return false;
        if(!std::memcmp(n.data(),wanted,length)&&!std::memcmp(ns.data(),"WNEngine",9))return true;
        if(!Read(read,type,0x48,type))return false;
    }
    return false;
}
struct Owner {
    PawnRootIdentity root;
    std::uint64_t game=0,mesh=0,module=0;
    bool operator==(const Owner& other)const{return root==other.root&&game==other.game&&mesh==other.mesh&&module==other.module;}
};
inline bool ReadOwner(const MemoryRead& read,std::uint64_t game,std::uint64_t pawn,Owner& out){
    Owner candidate;std::uint64_t module_owner=0;std::uint8_t alive=0;
    if(!Pointer(game)||!ReadPawnRootIdentity(read,pawn,candidate.root)||
       !Read(read,pawn,0x40,candidate.game)||candidate.game!=game||
       !Read(read,pawn,0x3f8,alive)||alive!=1||
       !Read(read,pawn,0x468,candidate.mesh)||!Pointer(candidate.mesh)||
       !Read(read,pawn,0xe48,candidate.module)||!Pointer(candidate.module)||
       !Read(read,candidate.module,0x38,module_owner)||module_owner!=pawn)return false;
    out=candidate;return true;
}
struct Roster {
    std::uint64_t game_info=0,type=0,list=0,items=0,capacity=0;
    std::int32_t count=0,version=0;
    std::vector<std::uint64_t> infos;
    bool operator==(const Roster& b)const{
        return game_info==b.game_info&&type==b.type&&list==b.list&&items==b.items&&
            capacity==b.capacity&&count==b.count&&version==b.version&&infos==b.infos;
    }
};
inline bool ReadRoster(const MemoryRead& read,std::uint64_t game,Roster& out){
    Roster candidate;
    if(!Read(read,game,0x108,candidate.game_info)||!Read(read,candidate.game_info,0,candidate.type)||
       !ClassIs(read,candidate.type,"GameInfo")||!Read(read,candidate.game_info,0x40,candidate.list)||
       !Read(read,candidate.list,0x10,candidate.items)||!Read(read,candidate.list,0x18,candidate.count)||
       candidate.count<1||candidate.count>256||!Read(read,candidate.list,0x1c,candidate.version)||
       !Read(read,candidate.items,0x18,candidate.capacity)||
       candidate.capacity<static_cast<std::uint64_t>(candidate.count)||candidate.capacity>4096)return false;
    candidate.infos.resize(static_cast<std::size_t>(candidate.count));
    if(!read(candidate.items+0x20,candidate.infos.data(),candidate.infos.size()*8))return false;
    for(auto info:candidate.infos)if(!Pointer(info))return false;
    out=std::move(candidate);return true;
}
} // namespace player_info_binding_detail

// Stores only an association learned from a normally validated live field,
// NEVER camp, XYZ or joints. A shadow may use that association only after
// re-proving native ownership and unique current GameInfo roster membership.
// Its live nickname OBJECT reference must match the bound live PlayerInfo;
// string text is not read, compared, or used as an identifier.
class PlayerInfoBindingTracker {
    struct Binding {
        player_info_binding_detail::Owner owner;
        std::uint64_t info=0,type=0,nickname=0;
    };
    std::unordered_map<std::uint64_t,Binding> bindings_;
public:
    void Clear(){bindings_.clear();}
    void Invalidate(std::uint64_t pawn){bindings_.erase(pawn);}
    void Prune(const std::vector<std::uint64_t>& pawns){
        for(auto it=bindings_.begin();it!=bindings_.end();)
            if(std::find(pawns.begin(),pawns.end(),it->first)==pawns.end())it=bindings_.erase(it);else ++it;
    }
    void Observe(const MemoryRead& read,const ProtectedFieldsSnapshot& fields,std::uint64_t game,
                 std::uint64_t pawn,std::uint64_t info){
        using namespace player_info_binding_detail;
        const auto found=bindings_.find(pawn);
        if(found!=bindings_.end()&&found->second.owner.game==game&&found->second.info==info)return;
        Invalidate(pawn);Binding b;Owner after;std::uint64_t raw=0,resolved=0,again=0;
        if(!ReadOwner(read,game,pawn,b.owner)||!Read(read,info,0,b.type)||!ClassIs(read,b.type,"PlayerInfo")||
           !Read(read,info,0x70,b.nickname)||!Pointer(b.nickname)||!Read(read,pawn,0x418,raw)||
           !ResolveProtectedPlayerInfo(read,fields,pawn,raw,resolved)||resolved!=info||
           !Read(read,info,0,again)||again!=b.type||!Read(read,info,0x70,again)||again!=b.nickname||
           !ReadOwner(read,game,pawn,after)||!(after==b.owner))return;
        b.info=info;bindings_[pawn]=b;
    }
    bool ResolveShadow(const MemoryRead& read,const ProtectedFieldsSnapshot& fields,std::uint64_t game,
                       std::uint64_t pawn,std::uint64_t raw,std::uint64_t& info,std::int32_t& camp){
        using namespace player_info_binding_detail;
        info=0;camp=0;const auto found=bindings_.find(pawn);if(found==bindings_.end())return false;
        const auto b=found->second;
        const auto fail=[&]{Invalidate(pawn);return false;};
        Owner owner,after;std::uint64_t check=0;std::int32_t current_camp=-1,again_camp=-1;
        if(!Pointer(raw)||!ReadOwner(read,game,pawn,owner)||!(owner==b.owner)||
           !Read(read,pawn,0x18,check)||check!=raw||!Read(read,pawn,0x418,check)||check!=raw||
           !Read(read,raw,0x70,check)||check!=b.nickname||
           !Read(read,b.info,0,check)||check!=b.type||!Read(read,b.info,0x70,check)||check!=b.nickname||
           !Read(read,b.info,0x138,current_camp)||current_camp<0||current_camp>6)return fail();
        // A validated bridge record, when present, remains authoritative.
        if(fields.info_count>fields.info_records.size())return fail();
        for(std::size_t i=0;i<fields.info_count;++i)if(fields.info_records[i].pawn==pawn&&
            (fields.info_records[i].original!=b.info||fields.info_records[i].field!=pawn+0x418||
             fields.info_records[i].flags!=protected_fields_detail::kMappingFlags))return fail();
        Roster roster,again;unsigned matches=0;std::vector<std::uint64_t> nicknames;
        if(!ReadRoster(read,game,roster))return fail();
        nicknames.reserve(roster.infos.size());
        for(auto entry:roster.infos){
            std::uint64_t nickname=0;if(!Read(read,entry,0x70,nickname))return fail();
            nicknames.push_back(nickname);
            if(nickname==b.nickname){if(entry!=b.info)return fail();++matches;}
        }
        if(matches!=1||!ReadRoster(read,game,again)||!(roster==again))return fail();
        // List version does not cover in-place mutation of an entry's fields.
        // Recheck the references used to prove uniqueness as well as membership.
        for(std::size_t i=0;i<roster.infos.size();++i)
            if(!Read(read,roster.infos[i],0x70,check)||check!=nicknames[i])return fail();
        if(!Read(read,b.info,0,check)||check!=b.type||!Read(read,b.info,0x70,check)||check!=b.nickname||
           !Read(read,b.info,0x138,again_camp)||again_camp!=current_camp||
           !Read(read,raw,0x70,check)||check!=b.nickname||!Read(read,pawn,0x18,check)||check!=raw||
           !Read(read,pawn,0x418,check)||check!=raw||
           !ReadOwner(read,game,pawn,after)||!(owner==after))return fail();
        info=b.info;camp=current_camp;return true;
    }
};
} // namespace cfm
