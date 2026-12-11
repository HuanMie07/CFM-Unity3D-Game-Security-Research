#include "../src/live_protected_fields.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <vector>
// Independent runtime captures from CF 1.0.580.880. The instructions are
// intentionally loaded from fixture bytes rather than copied from the parser.
using namespace cfm;
using U=std::uint64_t;
struct Memory {
 std::map<U,unsigned char> bytes;
 U denied=0,changing=0; int changes=0;
 template<class T> void put(U a,T v){auto p=reinterpret_cast<unsigned char*>(&v);for(size_t i=0;i<sizeof(v);i++)bytes[a+i]=p[i];}
 void block(U a,const std::vector<unsigned char>& b){for(size_t i=0;i<b.size();i++)bytes[a+i]=b[i];}
 bool read(U a,void* o,size_t n){
  auto p=static_cast<unsigned char*>(o);
  if(a==denied){if(n)p[0]=0xff;return false;}
  for(size_t i=0;i<n;i++){auto v=bytes.find(a+i);if(v==bytes.end())return false;p[i]=v->second;}
  if(a==changing&&++changes==2){U v=0x680000;assert(n==8);std::memcpy(o,&v,8);}
  return true;
 }
};
std::vector<unsigned char> load(const std::string& p){std::ifstream f(p,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};}
template<class T>T value(const std::vector<unsigned char>& b,size_t a){T r;std::memcpy(&r,b.data()+a,sizeof(r));return r;}
int main(){
 const std::string fixtures=std::string(CFM_PROTECTED_FIELDS_FIXTURE_DIR)+"/";
 auto entry=load(fixtures+"AllPawns.bin"),thunk_bytes=load(fixtures+"AllPawns-thunk.bin"),handler_bytes=load(fixtures+"AllPawns-handler.bin"),bridge_bytes=load(fixtures+"AllPawns-bridge.bin");
 const U base=0x10000000,addr=base+0x63e7268,thunk=value<U>(entry,16),handler=value<U>(thunk_bytes,0xa0),owner=0x200000,a=0x300000,b=0x400000,bridge=0x500000;
 const U game=value<U>(bridge_bytes,0x4f0)-0x70,container=value<U>(bridge_bytes,0x4f8),alias=value<U>(bridge_bytes,0x500),list=0x600000;
 Memory seed;seed.block(addr,entry);seed.block(thunk,thunk_bytes);seed.block(handler,handler_bytes);seed.block(bridge,bridge_bytes);
 seed.put(thunk-8,owner);seed.put(owner+0x10,a);seed.put(a+0x10,b);seed.put(b,bridge);seed.put(game+0x70,alias);seed.put(container+0x70,list);
 for(size_t i=0;i<value<U>(bridge_bytes,0x118);i++)seed.put(value<U>(bridge_bytes,0x128+0x28*i),value<U>(bridge_bytes,0x138+0x28*i));
 ProtectedFieldsSnapshot empty,good,out; auto run=[&](Memory& m,ProtectedFieldsSnapshot& s,U g=0){MemoryRead r=[&](U p,void* d,size_t n){return m.read(p,d,n);};return ReadProtectedFields(r,base,g?g:game,s);};
 auto reject=[&](Memory m){out=good;assert(!run(m,out));assert(out==empty);};
 Memory m=seed;assert(run(m,good));assert(good.active&&good.list==list&&good.info_count==5&&good.route[5]==bridge);assert(good.roster.alias==alias);
 size_t tests=1;
 // Captured fingerprints are independent fixtures: alter every non-relocated word.
 for(size_t i:{size_t(0),size_t(1),size_t(2),size_t(3),size_t(6)}){m=seed;m.put(addr+i*4,value<std::uint32_t>(entry,i*4)^1U);reject(m);tests++;}
 for(size_t i=0;i<64;i++)if(i!=40&&i!=41){m=seed;m.put(thunk+i*4,value<std::uint32_t>(thunk_bytes,i*4)^1U);reject(m);tests++;}
 for(size_t i=0;i<60;i++){m=seed;m.put(handler+i*4,value<std::uint32_t>(handler_bytes,i*4)^1U);reject(m);tests++;}
 // Original unpatched getter clears a formerly active snapshot.
 m=seed;std::array<std::uint32_t,7> original{0xb9409809,0xf9403808,0x320003ea,0x331f792a,0xb900980a,0xaa0803e0,0xd65f03c0};m.put(addr,original);out=good;assert(run(m,out)&&out==empty);tests++;
 // Handler relocation is accepted only with its full verified body.
 m=seed;const U relocated=0x720000;m.put(thunk+0xa0,relocated);m.block(relocated,handler_bytes);assert(run(m,out)&&out.active&&out.route[1]==relocated);tests++;
 for(U bad:{U(0),U(0x10001),U(1ULL<<48)}){m=seed;m.put(b,bad);reject(m);tests++;}
 for(U offset:{U(0x4f0),U(0x4f8),U(0x500),U(0x508)}){m=seed;m.put(bridge+offset,U(0));reject(m);tests++;}
 m=seed;m.put(game+0x70,U(0x680000));reject(m);tests++;
 m=seed;m.put(container+0x70,U(0));reject(m);tests++;
 m=seed;m.put(bridge+0x118,U(ProtectedFieldsSnapshot::kMaxInfoRecords+1));reject(m);tests++;
 // A full bridge window is valid. This is the transition case that used to
 // be rejected when the parser was hard-coded to six records.
 m=seed;
 m.put(bridge+0x118,U(ProtectedFieldsSnapshot::kMaxInfoRecords));
 for(size_t i=0;i<ProtectedFieldsSnapshot::kMaxInfoRecords;i++){
  const U pawn=0xa00000+static_cast<U>(i)*0x1000;
  const U original=0xb00000+static_cast<U>(i)*0x1000;
  const U alias=0xc00000+static_cast<U>(i)*0x1000;
  m.put(bridge+0x120+0x28*i,pawn);
  m.put(bridge+0x128+0x28*i,pawn+0x418);
  m.put(bridge+0x130+0x28*i,original);
  m.put(bridge+0x138+0x28*i,alias);
  m.put(bridge+0x140+0x28*i,protected_fields_detail::kMappingFlags);
  m.put(pawn+0x418,alias);
 }
 std::string full_detail; MemoryRead full_read=[&](U p,void* d,size_t n){return m.read(p,d,n);};
 const bool full_ok=ReadProtectedFields(full_read,base,game,out,&full_detail);
 if(!full_ok)std::cerr<<"full bridge rejected: "<<full_detail<<"\\n";
 assert(full_ok&&out.info_count==ProtectedFieldsSnapshot::kMaxInfoRecords);tests++;
 for(U offset:{U(0x120),U(0x128),U(0x130),U(0x138),U(0x140)}){m=seed;m.put(bridge+offset,U(0));reject(m);tests++;}
 m=seed;for(size_t i=0;i<0x28;i++)m.bytes[bridge+0x148+i]=m.bytes[bridge+0x120+i];reject(m);tests++;
 // A temporary field value affects only its actor, not the stable bridge.
 m=seed;m.put(good.info_records[0].field,U(0x680000));assert(run(m,out)&&out==good);tests++;
 m=seed;out=good;assert(!run(m,out,game+8)&&out==empty);tests++;
 for(U fail:{addr,thunk,handler,thunk-8,owner+0x10,a+0x10,b,bridge,game+0x70,container+0x70}){m=seed;m.denied=fail;reject(m);tests++;}
 m=seed;m.changing=container+0x70;reject(m);tests++;
 m=seed;m.put(bridge+0x118,U(0));assert(run(m,out)&&out.info_count==0&&out.info_records==empty.info_records);tests++;
 // All snapshot members participate in equality.
 out=good;out.active=false;assert(!(out==good));tests++;
 for(size_t i=0;i<6;i++){out=good;out.route[i]^=8;assert(!(out==good));tests++;}
 out=good;out.roster.field^=8;assert(!(out==good));out=good;out.roster.original_container^=8;assert(!(out==good));out=good;out.roster.alias^=8;assert(!(out==good));out=good;out.roster.flags^=8;assert(!(out==good));tests+=4;
 out=good;out.info_count--;assert(!(out==good));out=good;out.list^=8;assert(!(out==good));tests+=2;
 for(size_t i=0;i<6;i++){out=good;out.info_records[i].pawn^=8;assert(!(out==good));out=good;out.info_records[i].field^=8;assert(!(out==good));out=good;out.info_records[i].original^=8;assert(!(out==good));out=good;out.info_records[i].alias^=8;assert(!(out==good));out=good;out.info_records[i].flags^=8;assert(!(out==good));tests+=5;}
 m=seed;MemoryRead read=[&](U p,void* d,size_t n){return m.read(p,d,n);};U resolved=0;
 for(size_t i=0;i<good.info_count;i++){const auto& r=good.info_records[i];assert(ResolveProtectedPlayerInfo(read,good,r.pawn,r.alias,resolved)&&resolved==r.original);tests++;}
 assert(ResolveProtectedPlayerInfo(read,good,0x750000,0x760000,resolved)&&resolved==0x760000);tests++;
 const auto& r=good.info_records[0];assert(!ResolveProtectedPlayerInfo(read,good,r.pawn,0x760000,resolved)&&resolved==0);tests++;
 assert(ResolveProtectedPlayerInfo(read,empty,r.pawn,r.alias,resolved)&&resolved==r.alias);tests++;
 m.denied=r.field;assert(!ResolveProtectedPlayerInfo(read,good,r.pawn,r.alias,resolved)&&resolved==0);tests++;
 m=seed;m.put(r.field,U(0x680000));assert(!ResolveProtectedPlayerInfo(read,good,r.pawn,r.alias,resolved)&&resolved==0);tests++;
 auto malformed=good;malformed.info_count=ProtectedFieldsSnapshot::kMaxInfoRecords+1;
 m=seed;assert(!ResolveProtectedPlayerInfo(read,malformed,r.pawn,r.alias,resolved)&&resolved==0);tests++;
 // Restored fields are accepted only when both the supplied and current
 // values equal the original pointer from the verified bridge record.
 m=seed;m.put(r.field,r.original);assert(run(m,out)&&out==good);tests++;
 assert(ResolveProtectedPlayerInfo(read,out,r.pawn,r.original,resolved)&&resolved==r.original);tests++;
 assert(!ResolveProtectedPlayerInfo(read,out,r.pawn,r.alias,resolved)&&resolved==0);tests++;
 m=seed;assert(!ResolveProtectedPlayerInfo(read,good,r.pawn,r.original,resolved)&&resolved==0);tests++;
 // Unknown or unreadable mapped fields do not suppress healthy actors.
 const auto& healthy=good.info_records[1];
 for(bool unreadable:{false,true}){
  m=seed;
  if(unreadable)m.denied=r.field;else m.put(r.field,U(0x680000));
  assert(run(m,out)&&out==good);tests++;
  assert(!ResolveProtectedPlayerInfo(read,out,r.pawn,unreadable?r.alias:U(0x680000),resolved)&&resolved==0);tests++;
  assert(ResolveProtectedPlayerInfo(read,out,healthy.pawn,healthy.alias,resolved)&&resolved==healthy.original);tests++;
 }
 // A field changed between the caller's read and resolution is rejected.
 m=seed;m.changing=r.field;m.changes=1;
 assert(!ResolveProtectedPlayerInfo(read,good,r.pawn,r.alias,resolved)&&resolved==0);tests++;
 // A matching pawn with malformed mapping metadata cannot fall through to
 // the unprotected path, including when raw_info is already the original.
 for(U field:{U(0),r.field+8}){
  m=seed;malformed=good;malformed.info_records[0].field=field;
  assert(!ResolveProtectedPlayerInfo(read,malformed,r.pawn,r.alias,resolved)&&resolved==0);tests++;
 }
 for(U flags:{U(0),U(1)}){
  m=seed;malformed=good;malformed.info_records[0].flags=flags;
  assert(!ResolveProtectedPlayerInfo(read,malformed,r.pawn,r.alias,resolved)&&resolved==0);tests++;
 }
 // Verified current shadow fallback: no prior coordinates, fields or IDs.
 const U shadow=0x810000,native_pawn=0x820000,go=0x830000,components=0x840000,
     native_root=0x850000,child_type=0x860000,base_type=0x870000;
 auto shadow_seed=seed;
 shadow_seed.put(r.field,shadow);shadow_seed.put(r.pawn+0x18,shadow);
 shadow_seed.put(r.pawn+0x40,game);shadow_seed.put(r.pawn+0x10,native_pawn);
 shadow_seed.put(native_pawn+0x38,go);shadow_seed.put(native_root+0x38,go);
 shadow_seed.put(go+0x38,components);shadow_seed.put(go+0x48,U(2));
 shadow_seed.put(components,std::array<U,4>{114,native_root,50,native_pawn});
 shadow_seed.put(r.original,child_type);shadow_seed.put(r.original+0x138,std::int32_t(2));
 shadow_seed.put(child_type+0x10,U(0x880001));shadow_seed.put(child_type+0x18,U(0x880101));shadow_seed.put(child_type+0x48,base_type);
 shadow_seed.put(base_type+0x10,U(0x881001));shadow_seed.put(base_type+0x18,U(0x881101));
 const auto text=[&](U p,const char* t){for(size_t i=0;i<=std::strlen(t);++i)shadow_seed.put(p+i,t[i]);};
 text(0x880001,"PVPPlayerInfo");text(0x880101,"WNEngine");
 text(0x881001,"PlayerInfo");text(0x881101,"WNEngine");
 m=shadow_seed;assert(run(m,out)&&out==good);
 assert(ResolveProtectedPlayerInfo(read,out,r.pawn,shadow,resolved)&&resolved==r.original);tests++;
 // The shadow itself need not contain any usable native pointer or XYZ.
 m.put(shadow+0x10,U(0x7f800000));
 assert(ResolveProtectedPlayerInfo(read,good,r.pawn,shadow,resolved)&&resolved==r.original);tests++;
 for(auto [address,replacement]:std::array<std::pair<U,U>,10>{{
     {r.pawn+0x18,shadow+8},{r.pawn+0x40,game+8},{r.pawn+0x10,0},
     {native_pawn+0x38,go+8},{native_root+0x38,go+8},{components+8,native_pawn},
     {r.original,0},{child_type+0x48,0},{r.field,shadow+8},{go+0x48,257}}}){
  m=shadow_seed;m.put(address,replacement);
  assert(!ResolveProtectedPlayerInfo(read,good,r.pawn,shadow,resolved)&&resolved==0);tests++;
 }
 m=shadow_seed;m.put(r.original+0x138,std::int32_t(17));
 assert(!ResolveProtectedPlayerInfo(read,good,r.pawn,shadow,resolved)&&resolved==0);tests++;
 m=shadow_seed;m.put(0x881001,'X');
 assert(!ResolveProtectedPlayerInfo(read,good,r.pawn,shadow,resolved)&&resolved==0);tests++;
 m=shadow_seed;m.denied=r.original+0x138;
 assert(!ResolveProtectedPlayerInfo(read,good,r.pawn,shadow,resolved)&&resolved==0);tests++;
 m=shadow_seed;m.changing=r.field;m.changes=1;
 assert(!ResolveProtectedPlayerInfo(read,good,r.pawn,shadow,resolved)&&resolved==0);tests++;
 m=shadow_seed;malformed=good;malformed.roster.field=game+8+0x70;
 assert(!ResolveProtectedPlayerInfo(read,malformed,r.pawn,shadow,resolved)&&resolved==0);tests++;
 m=shadow_seed;malformed=good;malformed.roster.flags=0;
 assert(!ResolveProtectedPlayerInfo(read,malformed,r.pawn,shadow,resolved)&&resolved==0);tests++;
 // Bounded metadata reread: only a demonstrably changed live pointer can
 // trigger a retry; original/alias/shadow all validate from scratch.
 U raw=0;std::int32_t camp=0;
 for(U first:{r.original,r.alias,shadow,U(0x890000)}){
  m=shadow_seed;m.put(r.field,r.alias);raw=first;
  assert(ResolveStablePlayerInfo(read,good,r.pawn,raw,resolved,camp)&&resolved==r.original&&camp==2&&raw==r.alias);tests++;
 }
 m=shadow_seed;raw=r.alias;
 assert(ResolveStablePlayerInfo(read,good,r.pawn,raw,resolved,camp)&&resolved==r.original&&camp==2&&raw==shadow);tests++;
 m=shadow_seed;m.put(r.field,r.original);raw=r.alias;
 assert(ResolveStablePlayerInfo(read,good,r.pawn,raw,resolved,camp)&&resolved==r.original&&camp==2&&raw==r.original);tests++;
 // Repeated switching cannot turn two incomplete validations into success.
 m=shadow_seed;m.put(r.field,r.alias);raw=r.alias;unsigned calls=0;
 MemoryRead switching=[&](U p,void* d,size_t n){
  const bool ok=m.read(p,d,n);
  if(p==r.field){++calls;m.put(r.field,calls%2?r.original:r.alias);}
  return ok;
 };
 resolved=99;camp=99;
 assert(!ResolveStablePlayerInfo(switching,good,r.pawn,raw,resolved,camp)&&resolved==0&&camp==0&&calls<=4);tests++;
 for(unsigned failure=0;failure<5;++failure){
  m=shadow_seed;raw=shadow;resolved=99;camp=99;
  if(failure==0)m.put(r.pawn+0x40,game+8);
  if(failure==1)m.denied=r.field;
  if(failure==2)m.put(r.original+0x138,std::int32_t(17));
  if(failure==3){m.put(r.field,U(0x890000));raw=0x890000;}
  if(failure==4)m.put(native_root+0x38,go+8);
  assert(!ResolveStablePlayerInfo(read,good,r.pawn,raw,resolved,camp)&&resolved==0&&camp==0);tests++;
 }
 // Unmapped actors may reread a current field, never borrow a bridge record.
 m=seed;const U normal=0x910000,old_info=0x920000,new_info=0x930000;
 m.put(normal+0x418,new_info);m.put(new_info+0x138,std::int32_t(1));raw=old_info;
 assert(ResolveStablePlayerInfo(read,good,normal,raw,resolved,camp)&&resolved==new_info&&camp==1);tests++;
 std::cout<<"ProtectedFields: "<<tests<<" assertions/groups passed using captured entry/thunk/handler/bridge fixtures\n";
}
