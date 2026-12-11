#include "../src/live_pawn_root.hpp"
#include <cassert>
#include <iostream>
#include <map>
using U=std::uint64_t;
namespace {
std::map<U,std::uint8_t> memory;
template<class T>void Put(U p,const T& t){const auto* b=reinterpret_cast<const std::uint8_t*>(&t);for(std::size_t i=0;i<sizeof(t);++i)memory[p+i]=b[i];}
bool Read(U p,void* out,std::size_t n){auto* b=static_cast<std::uint8_t*>(out);for(std::size_t i=0;i<n;++i){auto it=memory.find(p+i);if(it==memory.end())return false;b[i]=it->second;}return true;}
constexpr U pawn=0x10000,native=0x20000,object=0x30000,entries=0x40000,root=0x50000;
void Setup(){memory.clear();Put(pawn+0x10,native);Put(native+0x38,object);Put(object+0x38,entries);Put(object+0x48,U(2));Put(entries,std::array<U,4>{114,root,50,native});Put(root+0x38,object);}
}
int main(){
 Setup();cfm::PawnRootIdentity good,out;assert(cfm::ReadPawnRootIdentity(Read,pawn,good));
 assert(good.pawn==pawn&&good.native==native&&good.object==object&&good.entries==entries&&good.count==2&&good.transform==root);
 const auto fail=[&](cfm::MemoryRead read=Read){out=good;assert(!cfm::ReadPawnRootIdentity(read,pawn,out)&&out==cfm::PawnRootIdentity{});};
 for(auto [offset,value]:std::array<std::pair<U,U>,10>{{{pawn+0x10,0},{native+0x38,0},{object+0x38,0},{object+0x48,0},{object+0x48,257},{entries,113},{entries+8,0},{entries+24,root},{root+0x38,object+8},{entries+8,native}}}){Setup();Put(offset,value);fail();}
 Setup();Put(entries,U(115));assert(cfm::ReadPawnRootIdentity(Read,pawn,out)&&out==good);
 Setup();Put(entries+16,U(114));fail(); // duplicate root
 // No managed root, class pointer, or cached XYZ is consulted.
 Setup();Put(pawn+0x18,U(0xdeadbeef));assert(cfm::ReadPawnRootIdentity(Read,pawn,out)&&out==good);
 unsigned count=0;Setup();assert(cfm::ReadPawnRootIdentity([&](U p,void* out,std::size_t n){++count;return Read(p,out,n);},pawn,out));
 for(unsigned at=1;at<=count;++at){Setup();unsigned calls=0;fail([&](U p,void* out,std::size_t n){if(++calls==at){std::memset(out,0xff,n);return false;}return Read(p,out,n);});}
 for(U changed:{pawn+0x10,native+0x38,object+0x38,object+0x48,entries+8,root+0x38}){
  Setup();bool mutate=true;fail([&](U p,void* out,std::size_t n){bool ok=Read(p,out,n);if(p==entries&&mutate){mutate=false;Put(changed,U(0x60000));}return ok;});
 }
 for(U invalid:{U(0),U(0x10001),U(1ULL<<48)}){Setup();out=good;assert(!cfm::ReadPawnRootIdentity(Read,invalid,out)&&out==cfm::PawnRootIdentity{});}
 std::cout<<"PawnRoot: native ownership, RTTI, double collection, mutation and read failures passed\n";
}
