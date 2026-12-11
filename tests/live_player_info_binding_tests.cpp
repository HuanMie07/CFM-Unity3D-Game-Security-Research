#include "../src/live_player_info_binding.hpp"
#include "../src/live_network_identity.hpp"
#include <cassert>
#include <iostream>
#include <map>
using namespace cfm;
using U=std::uint64_t;
namespace {
constexpr U pawn=0x100000,native=0x110000,go=0x120000,entries=0x130000,root=0x140000,
    mesh=0x150000,module=0x160000,game=0x200000,game_info=0x210000,game_type=0x220000,
    list=0x230000,items=0x240000,info=0x300000,type=0x310000,nickname=0x320000,
    other_info=0x330000,shadow=0x400000;
struct Memory {
    std::map<U,unsigned char> bytes;
    template<class T>void put(U p,T v){auto b=reinterpret_cast<unsigned char*>(&v);for(std::size_t i=0;i<sizeof(v);++i)bytes[p+i]=b[i];}
    void text(U p,const char* s){for(std::size_t i=0;i<=std::strlen(s);++i)put(p+i,s[i]);}
    bool read(U p,void* out,std::size_t n){auto b=static_cast<unsigned char*>(out);for(std::size_t i=0;i<n;++i){auto v=bytes.find(p+i);if(v==bytes.end())return false;b[i]=v->second;}return true;}
    void shadow_on(){put(pawn+0x418,shadow);put(pawn+0x18,shadow);}
    Memory(){
        put(pawn+0x10,native);put(native+0x38,go);put(root+0x38,go);
        put(go+0x38,entries);put(go+0x48,U(2));put(entries,std::array<U,4>{114,root,50,native});
        put(pawn+0x40,game);put(pawn+0x3f8,std::uint8_t(1));put(pawn+0x468,mesh);
        put(pawn+0xe48,module);put(module+0x38,pawn);put(pawn+0x418,info);put(pawn+0x18,U(0x450000));
        put(info,type);put(info+0x70,nickname);put(info+0x138,std::int32_t(2));
        put(type+0x10,U(0x500001));put(type+0x18,U(0x500101));text(0x500001,"PlayerInfo");text(0x500101,"WNEngine");
        put(game+0x108,game_info);put(game_info,game_type);put(game_info+0x40,list);
        put(game_type+0x10,U(0x510001));put(game_type+0x18,U(0x510101));text(0x510001,"GameInfo");text(0x510101,"WNEngine");
        put(list+0x10,items);put(list+0x18,std::int32_t(2));put(list+0x1c,std::int32_t(7));
        put(items+0x18,U(2));put(items+0x20,std::array<U,2>{info,other_info});
        put(other_info+0x70,U(0x340000));put(shadow+0x70,nickname);
    }
};
}
int main(){
    Memory m;MemoryRead read=[&](U p,void* o,std::size_t n){return m.read(p,o,n);};
    ProtectedFieldsSnapshot fields;PlayerInfoBindingTracker tracker;U out=99;std::int32_t camp=99;
    assert(!tracker.ResolveShadow(read,fields,game,pawn,shadow,out,camp)&&!out&&!camp);
    tracker.Observe(read,fields,game,pawn,info);m.shadow_on();
    assert(tracker.ResolveShadow(read,fields,game,pawn,shadow,out,camp)&&out==info&&camp==2);
    m.put(info+0x138,std::int32_t(1));
    assert(tracker.ResolveShadow(read,fields,game,pawn,shadow,out,camp)&&out==info&&camp==1); // Fresh camp, not cached.
    tracker.Clear();assert(!tracker.ResolveShadow(read,fields,game,pawn,shadow,out,camp));
    const auto prepare=[&]{m=Memory{};tracker.Clear();tracker.Observe(read,fields,game,pawn,info);m.shadow_on();out=99;camp=99;};
    for(unsigned failure=0;failure<18;++failure){
        prepare();
        switch(failure){
        case 0:m.put(pawn+0x40,game+8);break;
        case 1:m.put(pawn+0x3f8,std::uint8_t(0));break;
        case 2:m.put(pawn+0x468,mesh+8);break;
        case 3:m.put(pawn+0xe48,module+8);break;
        case 4:m.put(module+0x38,pawn+8);break;
        case 5:m.put(pawn+0x18,shadow+8);break;
        case 6:m.put(pawn+0x418,shadow+8);break;
        case 7:m.put(shadow+0x70,nickname+8);break;
        case 8:m.put(info,type+8);break;
        case 9:m.put(info+0x70,nickname+8);break;
        case 10:m.put(info+0x138,std::int32_t(17));break;
        case 11:m.put(other_info+0x70,nickname);break; // Ambiguous object reference.
        case 12:m.put(items+0x28,info);break; // Duplicate membership.
        case 13:m.put(items+0x20,other_info);break; // Bound object left current roster.
        case 14:m.put(list+0x18,std::int32_t(257));break;
        case 15:m.put(items+0x18,U(1));break;
        case 16:m.put(root+0x38,go+8);break;
        case 17:m.put(0x510001,'X');break;
        }
        assert(!tracker.ResolveShadow(read,fields,game,pawn,shadow,out,camp)&&!out&&!camp);
        m=Memory{};m.shadow_on();assert(!tracker.ResolveShadow(read,fields,game,pawn,shadow,out,camp)); // Failure erased association.
    }
    prepare();fields.active=true;fields.info_count=1;
    fields.info_records[0]={pawn,pawn+0x418,other_info,shadow,protected_fields_detail::kMappingFlags};
    assert(!tracker.ResolveShadow(read,fields,game,pawn,shadow,out,camp));fields={};
    // No cached address is allowed to silently follow another player's object.
    prepare();m.put(info+0x70,U(0x340000));m.put(other_info+0x70,nickname);
    assert(!tracker.ResolveShadow(read,fields,game,pawn,shadow,out,camp));
    prepare();tracker.Prune({pawn+8});assert(!tracker.ResolveShadow(read,fields,game,pawn,shadow,out,camp));
    prepare();tracker.Invalidate(pawn);assert(!tracker.ResolveShadow(read,fields,game,pawn,shadow,out,camp));
    prepare();unsigned total=0;
    assert(tracker.ResolveShadow([&](U p,void* o,std::size_t n){++total;return m.read(p,o,n);},fields,game,pawn,shadow,out,camp));
    for(unsigned fail=1;fail<=total;++fail){
        prepare();unsigned calls=0;
        MemoryRead broken=[&](U p,void* o,std::size_t n){if(++calls==fail){std::memset(o,0xff,n);return false;}return m.read(p,o,n);};
        assert(!tracker.ResolveShadow(broken,fields,game,pawn,shadow,out,camp)&&!out&&!camp);
    }
    for(unsigned change=0;change<5;++change){
        prepare();unsigned calls=0;
        MemoryRead changing=[&](U p,void* o,std::size_t n){
            const bool ok=m.read(p,o,n);
            if(p==items+0x20&&++calls==1){
                if(change==0)m.put(list+0x1c,std::int32_t(8));
                if(change==1)m.put(info+0x138,std::int32_t(1));
                if(change==2)m.put(pawn+0x418,info);
                if(change==3)m.put(root+0x38,go+8);
                if(change==4)m.put(game+0x108,game_info+8);
            }
            return ok;
        };
        assert(!tracker.ResolveShadow(changing,fields,game,pawn,shadow,out,camp)&&!out&&!camp);
    }
    prepare();unsigned roster_reads=0;
    MemoryRead nickname_race=[&](U p,void* o,std::size_t n){
        const bool ok=m.read(p,o,n);
        if(p==items+0x20&&++roster_reads==2)m.put(other_info+0x70,nickname);
        return ok;
    };
    assert(!tracker.ResolveShadow(nickname_race,fields,game,pawn,shadow,out,camp)&&!out&&!camp);
    {
        NetworkIdentityTracker network;
        m=Memory{};fields={};m.put(info+0x48,U(77));U raw=info;
        assert(network.Resolve(read,fields,game,pawn,1000,raw,out,camp));
        assert(network.Get(pawn)->id==77&&network.Get(pawn)->since_ms==1000);
        // Equipment/animation can replace the mesh and movement component
        // without replacing the pawn's verified root or network identity.
        // That benign churn must not restart the UDP packet barrier.
        m.put(pawn+0x468,mesh+8);m.put(pawn+0xe48,module+8);m.put(module+8+0x38,pawn);
        raw=info;assert(network.Resolve(read,fields,game,pawn,1010,raw,out,camp));
        assert(network.Get(pawn)->since_ms==1000);
        m.shadow_on();raw=shadow;m.put(list+0x10,U(0));m.put(list+0x18,std::int32_t(0));
        assert(network.Resolve(read,fields,game,pawn,1020,raw,out,camp));
        assert(out==info&&network.Get(pawn)->since_ms==1000);
        m.put(info+0x48,U(78));
        assert(!network.Resolve(read,fields,game,pawn,1040,raw,out,camp));
        assert(!network.Get(pawn));
        m=Memory{};m.put(info+0x48,U(77));raw=info;
        assert(network.Resolve(read,fields,game,pawn,1060,raw,out,camp));
        m.put(pawn+0x3f8,std::uint8_t(0));
        assert(!network.Resolve(read,fields,game,pawn,1080,raw,out,camp));
        m.put(pawn+0x3f8,std::uint8_t(1));
        assert(network.Resolve(read,fields,game,pawn,1100,raw,out,camp));
        assert(network.Get(pawn)->since_ms==1100);
        network.Prune({});assert(!network.Get(pawn));
        m.shadow_on();raw=shadow;
        assert(!network.Resolve(read,fields,game,pawn,1120,raw,out,camp));
    }
    std::cout<<"player_info_binding: live identity, collision, lifecycle, mutation and "<<total<<" read-failure cases passed\n";
}
