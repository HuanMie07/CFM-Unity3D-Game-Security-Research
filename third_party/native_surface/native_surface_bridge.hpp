/*
 * Android native overlay surface bootstrap.
 * Adapted from the user-supplied Top-Kernel ANativeWindowCreator.h.
 * Original attribution: Bzi-Han / AFan4724 AndroidSurfaceImgui.
 * No separate license notice was present in the supplied reference.
 *
 * Resolve exported ABI variants, not an OEM model or Android release string.
 * No WindowInfo allocation, field offsets, input channel or input injection.
 * An ordinary buffer layer without input info gets NO_INPUT_CHANNEL from
 * SurfaceFlinger. Its trusted-overlay transaction prevents input occlusion.
 */
#pragma once
#include <android/native_window.h>
#include <android/log.h>
#include <dlfcn.h>
#include <sys/system_properties.h>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <vector>

namespace cfm::platform::detail {
template<class T=void> struct StrongPointer {
    // sp<T> returns indirectly on AArch64. Padding selects that convention.
    union { T* pointer; char padding[sizeof(std::max_align_t)]; };
};
struct DisplayState {
    uint32_t layer_stack=UINT32_MAX;
    int32_t rotation=0;
    struct { int32_t width=-1,height=-1; } size;
};
struct LegacyDisplayInfo {
    uint32_t w=0,h=0;
    float xdpi=0,ydpi=0,fps=0,density=0;
    uint8_t orientation=0;bool secure=false;
    int64_t app_vsync_offset=0,presentation_deadline=0;
    uint32_t viewport_w=0,viewport_h=0;
};
struct PhysicalDisplayId { uint64_t value; };

class NativeSurfaceBridge {
public:
    struct Runtime {
        void* (*open)(const char*,int)=::dlopen;
        void* (*symbol)(void*,const char*)=::dlsym;
        int (*property)(const char*,char*)=::__system_property_get;
    };
    static NativeSurfaceBridge& instance(){
        // Opaque composer/transaction objects live for the process lifetime;
        // individual Surface/SurfaceControl references are released normally.
        static auto* value=new NativeSurfaceBridge(Runtime{});return *value;
    }
    explicit NativeSurfaceBridge(Runtime runtime):runtime_(runtime){initialize();}
    NativeSurfaceBridge(const NativeSurfaceBridge&)=delete;
    NativeSurfaceBridge& operator=(const NativeSurfaceBridge&)=delete;
    bool ready()const{return ready_;}
    const std::string& error()const{return error_;}
    std::string description()const{
        return "android="+release_+" sdk="+sdk_+" create="+create_api_+
            " trusted="+(trusted_bool_?"bool":trusted_enum_?"enum":"missing")+
            " input=surfaceflinger-no-channel display="+display_api_;
    }
    bool display(DisplayState& state){
        if(!ready_)return false;
        if(display_token_.pointer){
            if(query(display_token_,state))return true;
            dec_strong_(display_token_.pointer,this);display_token_={};
        }
        const auto accept=[&](StrongPointer<> token,const char* api){
            if(!token.pointer)return false;
            if(query(token,state)){display_token_=token;display_api_=api;error_.clear();return true;}
            dec_strong_(token.pointer,this);return false;
        };
        if(physical_ids_&&physical_token_){
            for(const auto id:physical_ids_())if(accept(physical_token_(id),"physical"))return true;
        }
        if(internal_display_&&accept(internal_display_(),"internal"))return true;
        if(built_in_display_&&accept(built_in_display_(0),"built-in"))return true;
        return fail("display_query: no valid display token/state (SurfaceFlinger permission or display API)");
    }
    ANativeWindow* create(const char* name,int width,int height,void*& control){
        control=nullptr;if(!ready_)return nullptr;
        if(width<=0||height<=0){fail("create_surface: invalid dimensions");return nullptr;}
        error_.clear();
        alignas(std::max_align_t) unsigned char name_storage[1024]{},metadata_storage[1024]{};
        string_ctor_(name_storage,name);
        if(metadata_ctor_)metadata_ctor_(metadata_storage);
        void* empty_parent=nullptr;void* parent=binder_parent_?&empty_parent:nullptr;
        StrongPointer<> result{};
        // eHidden: publish visibility and trusted state in the same transaction.
        constexpr uint32_t hidden=4;
        if(create9_)result=create9_(client_,name_storage,width,height,1,hidden,parent,-1,-1);
        else if(create10_)result=create10_(client_,name_storage,width,height,1,hidden,parent,metadata_storage);
        else result=create_(client_,name_storage,width,height,1,hidden,parent,metadata_storage,nullptr);
        string_dtor_(name_storage);
        if(!result.pointer){fail("create_surface: SurfaceComposerClient returned null");return nullptr;}
        control=result.pointer;
        const int valid=validate_?validate_(control):0;
        if(valid!=0||!set_visible(result)){
            if(valid!=0)fail("validate_surface: status="+std::to_string(valid));
            disconnect_(control);dec_strong_(control,this);control=nullptr;return nullptr;
        }
        const auto surface=get_surface_(control);
        if(!surface.pointer){
            fail("get_surface: SurfaceControl returned null");
            disconnect_(control);dec_strong_(control,this);control=nullptr;return nullptr;
        }
        // Retained ARM64 Surface -> ANativeWindow base adjustment from reference.
        return reinterpret_cast<ANativeWindow*>(reinterpret_cast<uintptr_t>(surface.pointer)+sizeof(std::max_align_t)/2);
    }
    void destroy(ANativeWindow* window,void* control){
        if(window)dec_strong_(reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(window)-sizeof(std::max_align_t)/2),this);
        if(control){disconnect_(control);dec_strong_(control,this);}
    }
private:
    bool fail(std::string message){
        error_=std::move(message);__android_log_print(ANDROID_LOG_ERROR,"CFMOverlay","%s",error_.c_str());return false;
    }
    template<class T> const char* resolve(T& fn,void* lib,std::initializer_list<const char*> names){
        for(const auto* name:names){
            if(auto* address=runtime_.symbol(lib,name)){
                fn=reinterpret_cast<T>(address);return name;
            }
        }
        return nullptr;
    }
    bool query(StrongPointer<>& token,DisplayState& state){
        state={};
        if(display_state_){if(display_state_(token,&state)!=0)return false;}
        else if(display_info_){
            LegacyDisplayInfo legacy{};if(display_info_(token,&legacy)!=0)return false;
            state.size.width=legacy.w;state.size.height=legacy.h;state.rotation=legacy.orientation;state.layer_stack=0;
        }else return false;
        if(state.size.width<=0||state.size.height<=0||state.size.width>32768||state.size.height>32768||
           state.rotation<0||state.rotation>3||state.layer_stack==UINT32_MAX)return false;
        layer_stack_=state.layer_stack;return true;
    }
    bool set_visible(StrongPointer<>& control){
        set_layer_(transaction_,control,900000);
        if(set_layer_stack_)set_layer_stack_(transaction_,control,layer_stack_);
        if(trusted_bool_)trusted_bool_(transaction_,control,true);
        else if(trusted_enum_)trusted_enum_(transaction_,control,2); // gui::TrustedOverlay::ENABLED
        else return fail("trusted_overlay: no supported transaction API");
        show_(transaction_,control);
        // Never construct/set WindowInfo: its private layout varies by release
        // and OEM. No input info means no input channel on AOSP 14/15/16/17.
        const int status=apply_?apply_(transaction_,false,false):apply_old_(transaction_,false);
        return status==0||fail("apply_transaction: status="+std::to_string(status));
    }
    void initialize(){
        char value[PROP_VALUE_MAX]{};runtime_.property("ro.build.version.release",value);release_=value;
        value[0]=0;runtime_.property("ro.build.version.sdk",value);sdk_=value;
        gui_=runtime_.open("/system/lib64/libgui.so",RTLD_NOW|RTLD_LOCAL);
        utils_=runtime_.open("/system/lib64/libutils.so",RTLD_NOW|RTLD_LOCAL);
        if(!gui_||!utils_){fail("load_libraries: libgui.so/libutils.so unavailable");return;}
        resolve(inc_strong_,utils_,{"_ZNK7android7RefBase9incStrongEPKv"});
        resolve(dec_strong_,utils_,{"_ZNK7android7RefBase9decStrongEPKv"});
        resolve(string_ctor_,utils_,{"_ZN7android7String8C2EPKc","_ZN7android7String8C1EPKc"});
        resolve(string_dtor_,utils_,{"_ZN7android7String8D2Ev","_ZN7android7String8D1Ev"});
        resolve(client_ctor_,gui_,{"_ZN7android21SurfaceComposerClientC2Ev","_ZN7android21SurfaceComposerClientC1Ev"});
        resolve(client_check_,gui_,{"_ZNK7android21SurfaceComposerClient9initCheckEv"});
        // Android 17 changed LayerMetadata from by-value to const reference.
        // Both have an indirect metadata argument on ARM64, but distinct exports.
        if(resolve(create_,gui_,{"_ZN7android21SurfaceComposerClient13createSurfaceERKNS_7String8EjjiiRKNS_2spINS_7IBinderEEERKNS_3gui13LayerMetadataEPj"})){
            create_api_="gui-metadata-ref";binder_parent_=true;
        }else if(resolve(create_,gui_,{"_ZN7android21SurfaceComposerClient13createSurfaceERKNS_7String8EjjiiRKNS_2spINS_7IBinderEEENS_3gui13LayerMetadataEPj"})){
            create_api_="gui-metadata-value";binder_parent_=true;
        }
        if(create_)resolve(metadata_ctor_,gui_,{"_ZN7android3gui13LayerMetadataC2Ev","_ZN7android3gui13LayerMetadataC1Ev"});
        else {
            if(resolve(create_,gui_,{"_ZN7android21SurfaceComposerClient13createSurfaceERKNS_7String8EjjijRKNS_2spINS_7IBinderEEENS_13LayerMetadataEPj"})){
                create_api_="android-metadata-binder";binder_parent_=true;
            }else if(resolve(create_,gui_,{"_ZN7android21SurfaceComposerClient13createSurfaceERKNS_7String8EjjijPNS_14SurfaceControlENS_13LayerMetadataEPj"}))create_api_="surface-parent";
            else if(resolve(create10_,gui_,{"_ZN7android21SurfaceComposerClient13createSurfaceERKNS_7String8EjjijPNS_14SurfaceControlENS_13LayerMetadataE"}))create_api_="legacy-10";
            else if(resolve(create9_,gui_,{"_ZN7android21SurfaceComposerClient13createSurfaceERKNS_7String8EjjijPNS_14SurfaceControlEii"}))create_api_="legacy-9";
            if(!create9_)resolve(metadata_ctor_,gui_,{"_ZN7android13LayerMetadataC2Ev","_ZN7android13LayerMetadataC1Ev"});
        }
        resolve(internal_display_,gui_,{"_ZN7android21SurfaceComposerClient23getInternalDisplayTokenEv"});
        resolve(built_in_display_,gui_,{"_ZN7android21SurfaceComposerClient17getBuiltInDisplayEi"});
        resolve(display_state_,gui_,{"_ZN7android21SurfaceComposerClient15getDisplayStateERKNS_2spINS_7IBinderEEEPNS_2ui12DisplayStateE"});
        resolve(display_info_,gui_,{"_ZN7android21SurfaceComposerClient14getDisplayInfoERKNS_2spINS_7IBinderEEEPNS_11DisplayInfoE"});
        resolve(physical_ids_,gui_,{"_ZN7android21SurfaceComposerClient21getPhysicalDisplayIdsEv"});
        resolve(physical_token_,gui_,{"_ZN7android21SurfaceComposerClient23getPhysicalDisplayTokenENS_17PhysicalDisplayIdE"});
        resolve(transaction_ctor_,gui_,{"_ZN7android21SurfaceComposerClient11TransactionC2Ev","_ZN7android21SurfaceComposerClient11TransactionC1Ev"});
        resolve(set_layer_,gui_,{"_ZN7android21SurfaceComposerClient11Transaction8setLayerERKNS_2spINS_14SurfaceControlEEEi"});
        resolve(set_layer_stack_,gui_,{"_ZN7android21SurfaceComposerClient11Transaction13setLayerStackERKNS_2spINS_14SurfaceControlEEENS_2ui10LayerStackE"});
        resolve(trusted_bool_,gui_,{"_ZN7android21SurfaceComposerClient11Transaction17setTrustedOverlayERKNS_2spINS_14SurfaceControlEEEb"});
        resolve(trusted_enum_,gui_,{"_ZN7android21SurfaceComposerClient11Transaction17setTrustedOverlayERKNS_2spINS_14SurfaceControlEEENS_3gui14TrustedOverlayE"});
        resolve(show_,gui_,{"_ZN7android21SurfaceComposerClient11Transaction4showERKNS_2spINS_14SurfaceControlEEE"});
        resolve(apply_,gui_,{"_ZN7android21SurfaceComposerClient11Transaction5applyEbb"});
        resolve(apply_old_,gui_,{"_ZN7android21SurfaceComposerClient11Transaction5applyEb"});
        resolve(validate_,gui_,{"_ZNK7android14SurfaceControl8validateEv"});
        resolve(get_surface_,gui_,{"_ZN7android14SurfaceControl10getSurfaceEv","_ZNK7android14SurfaceControl10getSurfaceEv"});
        resolve(disconnect_,gui_,{"_ZN7android14SurfaceControl10disconnectEv"});
        std::string missing;
        const auto require=[&](bool ok,const char* name){if(!ok){if(!missing.empty())missing+=",";missing+=name;}};
        require(inc_strong_&&dec_strong_,"RefBase");require(string_ctor_&&string_dtor_,"String8");
        require(client_ctor_,"SurfaceComposerClient.ctor");require(transaction_ctor_,"Transaction.ctor");
        require(set_layer_&&show_,"Transaction.layer/show");require(trusted_bool_||trusted_enum_,"Transaction.trustedOverlay");
        require(apply_||apply_old_,"Transaction.apply");require(get_surface_&&disconnect_,"SurfaceControl");
        require(((create_||create10_)&&metadata_ctor_)||create9_,"createSurface/LayerMetadata");
        require(display_state_||display_info_,"displayState");
        require((physical_ids_&&physical_token_)||internal_display_||built_in_display_,"displayToken");
        if(!missing.empty()){fail("symbol_resolution: missing "+missing);return;}
        client_ctor_(client_);inc_strong_(client_,this);
        const int status=client_check_?client_check_(client_):0;
        if(status!=0){fail("composer_init: status="+std::to_string(status));return;}
        transaction_ctor_(transaction_);ready_=true;
    }
    Runtime runtime_;bool ready_=false,binder_parent_=false;
    std::string error_,release_,sdk_,create_api_="missing",display_api_="unselected";
    uint32_t layer_stack_=0;void *gui_=nullptr,*utils_=nullptr;
    alignas(std::max_align_t) unsigned char client_[4096]{},transaction_[4096]{};
    StrongPointer<> display_token_{};
    void (*inc_strong_)(void*,void*)=nullptr;void (*dec_strong_)(void*,void*)=nullptr;
    void (*string_ctor_)(void*,const char*)=nullptr;void (*string_dtor_)(void*)=nullptr;
    void (*metadata_ctor_)(void*)=nullptr;void (*client_ctor_)(void*)=nullptr;int32_t (*client_check_)(void*)=nullptr;
    StrongPointer<> (*create_)(void*,void*,uint32_t,uint32_t,int32_t,uint32_t,void*,void*,uint32_t*)=nullptr;
    StrongPointer<> (*create10_)(void*,void*,uint32_t,uint32_t,int32_t,uint32_t,void*,void*)=nullptr;
    StrongPointer<> (*create9_)(void*,void*,uint32_t,uint32_t,int32_t,uint32_t,void*,int32_t,int32_t)=nullptr;
    StrongPointer<> (*internal_display_)()=nullptr;StrongPointer<> (*built_in_display_)(int)=nullptr;
    int32_t (*display_state_)(StrongPointer<>&,DisplayState*)=nullptr;
    int32_t (*display_info_)(StrongPointer<>&,LegacyDisplayInfo*)=nullptr;
    std::vector<PhysicalDisplayId> (*physical_ids_)()=nullptr;StrongPointer<> (*physical_token_)(PhysicalDisplayId)=nullptr;
    void (*transaction_ctor_)(void*)=nullptr;
    void* (*set_layer_)(void*,StrongPointer<>&,int32_t)=nullptr;
    void* (*set_layer_stack_)(void*,StrongPointer<>&,uint32_t)=nullptr;
    void* (*trusted_bool_)(void*,StrongPointer<>&,bool)=nullptr;
    void* (*trusted_enum_)(void*,StrongPointer<>&,int32_t)=nullptr;
    void* (*show_)(void*,StrongPointer<>&)=nullptr;
    int32_t (*apply_)(void*,bool,bool)=nullptr;int32_t (*apply_old_)(void*,bool)=nullptr;
    int32_t (*validate_)(void*)=nullptr;StrongPointer<> (*get_surface_)(void*)=nullptr;void (*disconnect_)(void*)=nullptr;
};
} // namespace cfm::platform::detail
