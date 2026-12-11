#pragma once
#include "live_player_info_binding.hpp"

namespace cfm {
struct NetworkIdentity {
    player_info_binding_detail::Owner owner;
    std::uint64_t info=0,type=0,nickname=0,since_ms=0;
    std::uint32_t id=0;
    std::int32_t camp=0;
    // Last fully validated association.  `since_ms` remains the session
    // boundary used by pose samples; this timestamp is only for a bounded
    // read-side grace when one protected field is temporarily unavailable.
    std::uint64_t last_valid_ms=0;
    bool Same(const NetworkIdentity& b)const{
        return owner==b.owner&&info==b.info&&type==b.type&&nickname==b.nickname&&id==b.id;
    }
    // Mesh/module components may be replaced while a live pawn is animating
    // or changing equipment.  They are revalidated by the pose/bone gates;
    // they are not a new network identity.  Keep the UDP session boundary
    // stable across that benign component churn so an older, still-fresh
    // packet does not blank the actor for one or more render frames.
    bool StableSame(const NetworkIdentity& b) const {
        return owner.root==b.owner.root&&owner.game==b.owner.game&&
               info==b.info&&type==b.type&&nickname==b.nickname&&id==b.id;
    }
};
// GameInfo.PlayerInfoList is empty in the observed protected online session.
// Learn only from a validated live Pawn field, then prove the current shadow's
// exact object-reference bridge plus native ownership. The UDP path additionally
// requires this exact network ID in a fresh current-session server packet.
class NetworkIdentityTracker {
    std::unordered_map<std::uint64_t,NetworkIdentity> identities_;
public:
    void Clear(){identities_.clear();}
    void Invalidate(std::uint64_t pawn){identities_.erase(pawn);}
    void Prune(const std::vector<std::uint64_t>& pawns){
        for(auto i=identities_.begin();i!=identities_.end();)
            if(std::find(pawns.begin(),pawns.end(),i->first)==pawns.end())i=identities_.erase(i);else ++i;
    }
    const NetworkIdentity* Get(std::uint64_t pawn)const{
        const auto found=identities_.find(pawn);return found==identities_.end()?nullptr:&found->second;
    }
    bool Resolve(const MemoryRead& read,const ProtectedFieldsSnapshot& fields,std::uint64_t game,
                 std::uint64_t pawn,std::uint64_t now,std::uint64_t& raw,std::uint64_t& info,
                 std::int32_t& camp){
        using namespace player_info_binding_detail;
        info=0;camp=0;NetworkIdentity candidate;Owner after;
        const auto fail=[&]{Invalidate(pawn);info=0;camp=0;return false;};
        if(!now||!ReadOwner(read,game,pawn,candidate.owner))return fail();
        std::uint64_t id=0,again=0;std::int32_t current_camp=-1;
        const bool direct=ResolveStablePlayerInfo(read,fields,pawn,raw,candidate.info,current_camp)&&
            Read(read,candidate.info,0,candidate.type)&&ClassIs(read,candidate.type,"PlayerInfo");
        if(!direct){
            const auto prior=Get(pawn);if(!prior||!(candidate.owner==prior->owner))return fail();
            candidate=*prior;
            if(!Pointer(candidate.nickname)||!Read(read,pawn,0x18,again)||again!=raw||
               !Read(read,raw,0x70,again)||again!=candidate.nickname)return fail();
            if(fields.info_count>fields.info_records.size())return fail();
            for(std::size_t i=0;i<fields.info_count;++i){const auto& entry=fields.info_records[i];
                if(entry.pawn==pawn&&(entry.original!=candidate.info||entry.field!=pawn+0x418||
                   entry.flags!=protected_fields_detail::kMappingFlags))return fail();
            }
        }
        if(!Read(read,candidate.info,0,again)||again!=candidate.type||!ClassIs(read,candidate.type,"PlayerInfo")||
           !Read(read,candidate.info,0x48,id)||!id||id>UINT32_MAX||
           (!direct&&id!=candidate.id)||!Read(read,candidate.info,0x70,again)||
           (!direct&&again!=candidate.nickname))return fail();
        candidate.id=static_cast<std::uint32_t>(id);candidate.nickname=again;
        if(!Read(read,candidate.info,0x138,current_camp)||current_camp<0||current_camp>6||
           !Read(read,candidate.info,0x48,again)||again!=id||
           !Read(read,candidate.info,0,again)||again!=candidate.type||
           !Read(read,candidate.info,0x70,again)||again!=candidate.nickname||
           !Read(read,pawn,0x418,again)||again!=raw||
           !ReadOwner(read,game,pawn,after)||!(after==candidate.owner))return fail();
        if(!direct&&(!Read(read,pawn,0x18,again)||again!=raw||
           !Read(read,raw,0x70,again)||again!=candidate.nickname))return fail();
        const auto previous=Get(pawn);
        candidate.since_ms=previous&&previous->StableSame(candidate)?previous->since_ms:now;
        candidate.camp=current_camp;candidate.last_valid_ms=now;
        identities_[pawn]=candidate;info=candidate.info;camp=current_camp;return true;
    }

    // UDP scenes are sampled while the protected PlayerInfo bridge is being
    // updated.  The strict resolver above intentionally fails closed (and is
    // kept strict for callers/tests that need a hard proof), but a single
    // transient read must not erase an otherwise stable network identity and
    // make every UDP actor disappear for one frame.  Reuse is bounded by the
    // last successful proof and still checks the pawn's current native owner;
    // a new owner or a readable changed network id therefore never follows
    // the old mapping.
    bool ResolveGrace(const MemoryRead& read,const ProtectedFieldsSnapshot& fields,std::uint64_t game,
                      std::uint64_t pawn,std::uint64_t now,std::uint64_t& raw,std::uint64_t& info,
                      std::int32_t& camp,std::uint64_t maximum_grace_ms=350){
        const auto previous=Get(pawn)?std::optional<NetworkIdentity>(*Get(pawn)):std::nullopt;
        if(Resolve(read,fields,game,pawn,now,raw,info,camp))return true;
        if(!previous||!previous->last_valid_ms||now<previous->last_valid_ms||
           now-previous->last_valid_ms>maximum_grace_ms)return false;
        player_info_binding_detail::Owner owner;
        if(!player_info_binding_detail::ReadOwner(read,game,pawn,owner) ||
           owner.game!=previous->owner.game || !(owner.root==previous->owner.root))return false;
        // If the original object is readable, a changed network id is a hard
        // lifecycle event rather than a transient bridge miss.  If that read
        // itself is unavailable, the owner proof and short grace are the only
        // evidence available and the prior id is retained for this bounded
        // interval.
        std::uint64_t current_id=0;
        if(player_info_binding_detail::Read(read,previous->info,0x48,current_id)&&
           (!current_id||current_id>UINT32_MAX||current_id!=previous->id))return false;
        std::uint64_t current_raw=raw,current_raw_read=0;
        if(player_info_binding_detail::Read(read,pawn,0x418,current_raw_read))current_raw=current_raw_read;
        if(!player_info_binding_detail::Pointer(current_raw))return false;
        if(fields.active){
            bool mapped=false;
            for(std::size_t i=0;i<fields.info_count&&i<fields.info_records.size();++i){
                const auto& record=fields.info_records[i];
                if(record.pawn!=pawn)continue;
                mapped=record.original==previous->info&&record.field==pawn+0x418&&
                       record.flags==protected_fields_detail::kMappingFlags&&
                       (current_raw==record.alias||current_raw==record.original);
                break;
            }
            if(!mapped)return false;
        }
        raw=current_raw;info=previous->info;camp=previous->camp;
        // Preserve the last verified camp when the current PlayerInfo read is
        // unavailable.  If it is readable and valid, prefer that fresh value.
        std::int32_t current_camp=0;
        if(player_info_binding_detail::Read(read,previous->info,0x138,current_camp)&&current_camp>=0&&current_camp<=6)
            camp=current_camp;
        // Preserve the stable association while carrying forward the current
        // component pointers.  BoneMapCurrent() will rebuild a replaced mesh
        // and the final scene gate still rejects a genuine owner change.
        auto refreshed=*previous;
        refreshed.owner=owner;
        refreshed.last_valid_ms=now;
        identities_[pawn]=std::move(refreshed);
        return true;
    }
};
} // namespace cfm
