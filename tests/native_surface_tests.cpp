#include "native_surface_bridge.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <algorithm>
using namespace cfm::platform::detail;
namespace {
std::unordered_map<std::string,void*> symbols;
std::vector<std::string> events;
std::string release="16",sdk="36";
int init_status=0,apply_status=0,validate_status=0,create_calls=0,disconnects=0,releases=0;
bool empty_displays=false,bad_dimensions=false,null_control=false,null_surface=false;
int control_object=0,token_object=0,surface_object[16]{};
constexpr const char* create_value="_ZN7android21SurfaceComposerClient13createSurfaceERKNS_7String8EjjiiRKNS_2spINS_7IBinderEEENS_3gui13LayerMetadataEPj";
constexpr const char* create_ref="_ZN7android21SurfaceComposerClient13createSurfaceERKNS_7String8EjjiiRKNS_2spINS_7IBinderEEERKNS_3gui13LayerMetadataEPj";
constexpr const char* trust_bool="_ZN7android21SurfaceComposerClient11Transaction17setTrustedOverlayERKNS_2spINS_14SurfaceControlEEEb";
constexpr const char* trust_enum="_ZN7android21SurfaceComposerClient11Transaction17setTrustedOverlayERKNS_2spINS_14SurfaceControlEEENS_3gui14TrustedOverlayE";
StrongPointer<> Ptr(void* p){StrongPointer<> result{};result.pointer=p;return result;}
void* Open(const char*,int){return &symbols;}
void* Find(void*,const char* name){auto it=symbols.find(name);return it==symbols.end()?nullptr:it->second;}
int Property(const char* name,char* value){const auto& s=std::string(name)=="ro.build.version.sdk"?sdk:release;std::strcpy(value,s.c_str());return s.size();}
void Construct(void*){}
void Inc(void*,void*){}
void Dec(void*,void*){++releases;}
void String(void*,const char*){}
int Init(void*){return init_status;}
std::vector<PhysicalDisplayId> Ids(){return empty_displays?std::vector<PhysicalDisplayId>{}:std::vector<PhysicalDisplayId>{{1}};}
StrongPointer<> Token(PhysicalDisplayId){return Ptr(&token_object);}
StrongPointer<> Internal(){return Ptr(&token_object);}
int State(StrongPointer<>&,DisplayState* out){out->layer_stack=3;out->rotation=1;out->size={bad_dimensions?0:2400,1080};return 0;}
StrongPointer<> Create(void*,void*,uint32_t w,uint32_t h,int32_t format,uint32_t flags,void* parent,void*,uint32_t*){
    assert(w==2400&&h==1080&&format==1&&flags==4);assert(parent&&!*static_cast<void**>(parent));
    ++create_calls;events.push_back("create-hidden");return Ptr(null_control?nullptr:&control_object);
}
int Validate(void*){return validate_status;}
void* Layer(void* transaction,StrongPointer<>&,int32_t z){assert(z==900000);events.push_back("layer");return transaction;}
void* LayerStack(void* transaction,StrongPointer<>&,uint32_t stack){assert(stack==3);events.push_back("stack");return transaction;}
void* TrustedBool(void* transaction,StrongPointer<>&,bool trusted){assert(trusted);events.push_back("trusted");return transaction;}
void* TrustedEnum(void* transaction,StrongPointer<>&,int32_t trusted){assert(trusted==2);events.push_back("trusted-enum");return transaction;}
void* Show(void* transaction,StrongPointer<>&){events.push_back("show");return transaction;}
int Apply(void*,bool,bool){events.push_back("apply");return apply_status;}
StrongPointer<> Surface(void*){events.push_back("surface");return Ptr(null_surface?nullptr:surface_object);}
void Disconnect(void*){++disconnects;}
template<class T> void Set(const char* name,T pointer){symbols[name]=reinterpret_cast<void*>(pointer);}
void Setup(bool ref=false,bool enumeration=false){
    symbols.clear();events.clear();init_status=apply_status=validate_status=create_calls=disconnects=releases=0;
    empty_displays=bad_dimensions=null_control=null_surface=false;
    Set("_ZNK7android7RefBase9incStrongEPKv",Inc);Set("_ZNK7android7RefBase9decStrongEPKv",Dec);
    Set("_ZN7android7String8C2EPKc",String);Set("_ZN7android7String8D2Ev",Construct);
    Set("_ZN7android21SurfaceComposerClientC2Ev",Construct);Set("_ZNK7android21SurfaceComposerClient9initCheckEv",Init);
    Set("_ZN7android3gui13LayerMetadataC2Ev",Construct);Set(ref?create_ref:create_value,Create);
    Set("_ZN7android21SurfaceComposerClient21getPhysicalDisplayIdsEv",Ids);
    Set("_ZN7android21SurfaceComposerClient23getPhysicalDisplayTokenENS_17PhysicalDisplayIdE",Token);
    Set("_ZN7android21SurfaceComposerClient15getDisplayStateERKNS_2spINS_7IBinderEEEPNS_2ui12DisplayStateE",State);
    Set("_ZN7android21SurfaceComposerClient11TransactionC2Ev",Construct);
    Set("_ZN7android21SurfaceComposerClient11Transaction8setLayerERKNS_2spINS_14SurfaceControlEEEi",Layer);
    Set("_ZN7android21SurfaceComposerClient11Transaction13setLayerStackERKNS_2spINS_14SurfaceControlEEENS_2ui10LayerStackE",LayerStack);
    if(enumeration)Set(trust_enum,TrustedEnum);else Set(trust_bool,TrustedBool);
    Set("_ZN7android21SurfaceComposerClient11Transaction4showERKNS_2spINS_14SurfaceControlEEE",Show);
    Set("_ZN7android21SurfaceComposerClient11Transaction5applyEbb",Apply);
    Set("_ZNK7android14SurfaceControl8validateEv",Validate);
    Set("_ZN7android14SurfaceControl10getSurfaceEv",Surface);Set("_ZN7android14SurfaceControl10disconnectEv",Disconnect);
    // Deliberately no WindowInfoHandle / setInputConfig / setInputWindowInfo.
}
NativeSurfaceBridge::Runtime Runtime(){return {Open,Find,Property};}
void Successful(){
    for(int version:{14,15,16,17})for(bool enumeration:{false,true}){
        release=std::to_string(version);sdk=std::to_string(version+20);Setup(version==17,enumeration);
        NativeSurfaceBridge bridge(Runtime());assert(bridge.ready());DisplayState state;assert(bridge.display(state));
        assert(bridge.description().find(version==17?"gui-metadata-ref":"gui-metadata-value")!=std::string::npos);
        void* control=nullptr;auto* window=bridge.create("test",state.size.width,state.size.height,control);
        assert(window&&control&&create_calls==1);
        const std::vector<std::string> expected={"create-hidden","layer","stack",enumeration?"trusted-enum":"trusted","show","apply","surface"};
        assert(events==expected);bridge.destroy(window,control);assert(disconnects==1&&releases==2);
    }
    // The export, not release text or numeric SDK, selects the ABI.
    release="OEM Preview";sdk="37";Setup(false);NativeSurfaceBridge bridge(Runtime());assert(bridge.ready());
    assert(bridge.description().find("gui-metadata-value")!=std::string::npos);
    Setup(true);Set(create_value,Create);NativeSurfaceBridge both(Runtime());assert(both.description().find("gui-metadata-ref")!=std::string::npos);
}
void Failures(){
    Setup();symbols.erase(trust_bool);NativeSurfaceBridge missing(Runtime());
    assert(!missing.ready()&&missing.error().find("trustedOverlay")!=std::string::npos&&create_calls==0);
    Setup();symbols.erase(create_value);NativeSurfaceBridge no_create(Runtime());assert(!no_create.ready());
    Setup();symbols.erase("_ZN7android3gui13LayerMetadataC2Ev");NativeSurfaceBridge metadata(Runtime());assert(!metadata.ready());
    Setup();init_status=-13;NativeSurfaceBridge no_permission(Runtime());assert(!no_permission.ready()&&no_permission.error().find("-13")!=std::string::npos);
    Setup();bad_dimensions=true;NativeSurfaceBridge bad_display(Runtime());DisplayState info;assert(!bad_display.display(info));
    Setup();empty_displays=true;Set("_ZN7android21SurfaceComposerClient23getInternalDisplayTokenEv",Internal);
    NativeSurfaceBridge fallback(Runtime());assert(fallback.display(info)&&fallback.description().find("display=internal")!=std::string::npos);
    for(int stage=0;stage<4;++stage){
        Setup();NativeSurfaceBridge bridge(Runtime());assert(bridge.display(info));
        if(stage==0)null_control=true;else if(stage==1)validate_status=-1;else if(stage==2)apply_status=-13;else null_surface=true;
        void* control=nullptr;assert(!bridge.create("test",2400,1080,control)&&!control);
        const char* expected[]={"create_surface","validate_surface","apply_transaction","get_surface"};
        assert(bridge.error().find(expected[stage])!=std::string::npos);
        assert(disconnects==(stage==0?0:1));
    }
}
}
int main(){Successful();Failures();std::puts("native_surface_tests: ABI candidates, no WindowInfo dependency, atomic visibility and errors passed");}
