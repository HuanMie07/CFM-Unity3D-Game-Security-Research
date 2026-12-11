#include "cfm/config.hpp"
#include "json.hpp"
#include <cerrno>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cfm {
namespace {
using Json=nlohmann::json;
bool Range(float value,float low,float high){return std::isfinite(value)&&value>=low&&value<=high;}
const Json& Group(const Json& root,const char* name){
    static const Json empty=Json::object();
    const auto it=root.find(name);if(it==root.end())return empty;
    if(!it->is_object())throw std::invalid_argument(name);
    return *it;
}
void Boolean(const Json& root,const char* name,bool& value){
    const auto it=root.find(name);if(it==root.end())return;
    if(!it->is_boolean())throw std::invalid_argument(name);
    value=it->get<bool>();
}
void Float(const Json& root,const char* name,float& value){
    const auto it=root.find(name);if(it==root.end())return;
    if(!it->is_number())throw std::invalid_argument(name);
    value=it->get<float>();
}
void Integer(const Json& root,const char* name,int& value){
    const auto it=root.find(name);if(it==root.end())return;
    if(!it->is_number_integer())throw std::invalid_argument(name);
    const auto n=it->get<std::int64_t>();
    if(n<INT32_MIN||n>INT32_MAX)throw std::invalid_argument(name);
    value=static_cast<int>(n);
}
template<typename Enum> void Choice(const Json& root,const char* name,Enum& value,
                                    std::initializer_list<const char*> names){
    const auto it=root.find(name);if(it==root.end())return;
    if(!it->is_string())throw std::invalid_argument(name);
    int index=0;for(const auto* option:names){
        if(*it==option){value=static_cast<Enum>(index);return;}++index;
    }
    throw std::invalid_argument(name);
}
Json EncodeWeapon(const AimWeaponConfig& p){
    const auto& g=p.gyro;
    return {{"part",AimPartName(p.part)},{"trigger",AimTriggerName(p.trigger)},
        {"priority",AimPriorityName(p.priority)},{"cover_check",p.cover_check},
        {"smoke_check",p.smoke_check},{"ballistic_aim",p.ballistic_aim},{"curve_aim",p.curve_aim},
        {"radius_pixels",p.radius_pixels},{"max_distance",p.max_distance},
        {"max_frame_age_ms",p.max_frame_age_ms},
        {"gyro",{{"aim_speed",g.aim_speed},{"sensitivity",g.sensitivity},
            {"multiplier",g.multiplier},{"rotation",g.rotation},
            {"auto_orientation",g.auto_orientation},{"invert_x",g.invert_x},
            {"invert_y",g.invert_y},{"swap_xy",g.swap_xy}}}};
}
void DecodeWeapon(const Json& root,AimWeaponConfig& p){
    if(!root.is_object())throw std::invalid_argument("weapon profile");
    Boolean(root,"cover_check",p.cover_check);Boolean(root,"smoke_check",p.smoke_check);
    Boolean(root,"ballistic_aim",p.ballistic_aim);
    Boolean(root,"curve_aim",p.curve_aim);
    Choice(root,"part",p.part,{"head","chest","abdomen","nearest"});
    Choice(root,"trigger",p.trigger,{"always","fire","scope","scope-or-fire"});
    Choice(root,"priority",p.priority,{"crosshair","distance"});
    Float(root,"radius_pixels",p.radius_pixels);Float(root,"max_distance",p.max_distance);
    int age=static_cast<int>(p.max_frame_age_ms);Integer(root,"max_frame_age_ms",age);
    if(age<1)throw std::invalid_argument("max_frame_age_ms");
    p.max_frame_age_ms=static_cast<std::uint64_t>(age);
    const auto& gyro=Group(root,"gyro");
    Float(gyro,"aim_speed",p.gyro.aim_speed);Integer(gyro,"sensitivity",p.gyro.sensitivity);
    Float(gyro,"multiplier",p.gyro.multiplier);Integer(gyro,"rotation",p.gyro.rotation);
    Boolean(gyro,"auto_orientation",p.gyro.auto_orientation);
    Boolean(gyro,"invert_x",p.gyro.invert_x);Boolean(gyro,"invert_y",p.gyro.invert_y);
    Boolean(gyro,"swap_xy",p.gyro.swap_xy);
}
Json Encode(const AppConfig& c){
    const auto& d=c.draw;
    const auto& a=c.aim;
    const auto& g=a.gyro;

    Json root=Json::object();
    root["schema_version"]=1;
    root["app"]="HUANMIE-CFM";
    root["coordinates"]={{"mode",CoordinateModeName(c.coordinate_mode)},
                           {"render_delay_ms",c.udp_render_delay_ms}};
    root["drawing"]={
        {"skeleton",d.skeleton},{"boxes",d.boxes},{"top_lines",d.top_lines},
        {"health",d.health},{"armor",d.armor},{"names",d.names},{"distances",d.distances},
        {"enemy_count",d.enemy_count},{"free_for_all",d.free_for_all},
        {"faction",FactionSelectionName(d.faction)}};
    root["aim"]={
        {"enabled",a.enabled},{"show_radius",a.show_radius},{"cover_check",a.cover_check},
        {"smoke_check",a.smoke_check},{"ballistic_aim",a.ballistic_aim},{"curve_aim",a.curve_aim},
        {"part",AimPartName(a.part)},{"trigger",AimTriggerName(a.trigger)},
        {"priority",AimPriorityName(a.priority)},{"radius_pixels",a.radius_pixels},
        {"max_distance",a.max_distance},{"max_frame_age_ms",a.max_frame_age_ms},
        {"gyro",{
            {"aim_speed",g.aim_speed},{"sensitivity",g.sensitivity},{"multiplier",g.multiplier},
            {"rotation",g.rotation},{"auto_orientation",g.auto_orientation},
            {"invert_x",g.invert_x},{"invert_y",g.invert_y},{"swap_xy",g.swap_xy}}},
        {"weapons",{
            {"main",EncodeWeapon(a.WeaponProfile(AimWeaponProfile::Main))},
            {"sidearm",EncodeWeapon(a.WeaponProfile(AimWeaponProfile::Sidearm))},
            {"melee",EncodeWeapon(a.WeaponProfile(AimWeaponProfile::Melee))}}}};
    root["trigger"]={
        {"enabled",c.trigger.enabled},{"release_fire",c.trigger.release_fire},
        {"tap_fire",c.trigger.tap_fire},{"show_radius",c.trigger.show_radius},
        {"cover_check",c.trigger.cover_check},{"smoke_check",c.trigger.smoke_check},
        {"require_scope",c.trigger.require_scope},{"fire_configured",c.trigger.fire_configured},
        {"activation_configured",c.trigger.activation_configured},{"show_activation",c.trigger.show_activation},
        {"fire_button_radius",c.trigger.fire_button_radius},{"fire_touch_radius",c.trigger.fire_touch_radius},
        {"activation_button_radius",c.trigger.activation_button_radius},
        {"activation_radius",c.trigger.activation_radius},{"radius_pixels",c.trigger.radius_pixels},
        {"max_distance",c.trigger.max_distance},{"confirm_ms",c.trigger.confirm_ms},
        {"interval_ms",c.trigger.interval_ms},{"tap_ms",c.trigger.tap_ms},
        {"scope_delay_ms",c.trigger.scope_delay_ms},{"fire_x",c.trigger.fire_position.x},
        {"fire_y",c.trigger.fire_position.y},{"activation_x",c.trigger.activation_position.x},
        {"activation_y",c.trigger.activation_position.y}};
    const auto& tracking=c.tracking;
    root["tracking"]={
        {"enabled",tracking.enabled},{"show_range",tracking.show_range},
        {"cover_check",tracking.cover_check},{"smoke_check",tracking.smoke_check},
        {"prediction_enabled",tracking.prediction_enabled},{"prediction_adjust_ms",tracking.prediction_adjust_ms},
        {"trigger",TrackingTriggerName(tracking.trigger)},
        {"activation",AimTriggerName(tracking.activation)},
        {"part",AimPartName(tracking.part)},{"priority",AimPriorityName(tracking.priority)},
        {"range_pixels",tracking.range_pixels},{"max_distance",tracking.max_distance},
        {"probability_percent",tracking.probability_percent},{"target_age_ms",tracking.hold_ms}};
    root["display"]={{"frame_rate",c.frame_rate},{"menu_scale",c.menu_scale}};
    return root;
}
void Decode(const Json& j,AppConfig& c){
    if(!j.is_object()||!j.contains("schema_version")||!j["schema_version"].is_number_integer()||
       j["schema_version"]!=1)throw std::invalid_argument("schema_version");
    if(j.contains("app")&&j["app"]!="HUANMIE-CFM")throw std::invalid_argument("app");
    const auto& coordinates=Group(j,"coordinates");
    Choice(coordinates,"mode",c.coordinate_mode,{"none","algorithm","udp"});
    int render_delay=static_cast<int>(c.udp_render_delay_ms);
    Integer(coordinates,"render_delay_ms",render_delay);
    if(render_delay<0||render_delay>300)throw std::invalid_argument("render_delay_ms");
    c.udp_render_delay_ms=static_cast<std::uint32_t>(render_delay);
    const bool migrated_algorithm=c.coordinate_mode==CoordinateMode::Algorithm;
    if(migrated_algorithm)c.coordinate_mode=CoordinateMode::Udp;
    auto& d=c.draw;auto& a=c.aim;auto& g=a.gyro;
    const auto& draw=Group(j,"drawing");
    Boolean(draw,"skeleton",d.skeleton);Boolean(draw,"boxes",d.boxes);Boolean(draw,"top_lines",d.top_lines);
    Boolean(draw,"health",d.health);Boolean(draw,"armor",d.armor);Boolean(draw,"names",d.names);
    Boolean(draw,"distances",d.distances);Boolean(draw,"enemy_count",d.enemy_count);
    Boolean(draw,"free_for_all",d.free_for_all);
    // Accept the retired value for backwards compatibility, but never carry
    // its local-player-relative semantics into the live configuration.
    Choice(draw,"faction",d.faction,{"opposite","defender","infiltrator"});
    if(d.faction==FactionSelection::Opposite)d.faction=FactionSelection::Defender;
    const auto& aim=Group(j,"aim");
    Boolean(aim,"enabled",a.enabled);Boolean(aim,"show_radius",a.show_radius);Boolean(aim,"cover_check",a.cover_check);
    Boolean(aim,"smoke_check",a.smoke_check);
    Boolean(aim,"ballistic_aim",a.ballistic_aim);
    Boolean(aim,"curve_aim",a.curve_aim);
    Choice(aim,"part",a.part,{"head","chest","abdomen","nearest"});
    Choice(aim,"trigger",a.trigger,{"always","fire","scope","scope-or-fire"});
    Choice(aim,"priority",a.priority,{"crosshair","distance"});
    Float(aim,"radius_pixels",a.radius_pixels);Float(aim,"max_distance",a.max_distance);
    int age=static_cast<int>(a.max_frame_age_ms);Integer(aim,"max_frame_age_ms",age);
    if(age<1)throw std::invalid_argument("max_frame_age_ms");
    a.max_frame_age_ms=static_cast<std::uint64_t>(age);
    const auto& gyro=Group(aim,"gyro");
    Float(gyro,"aim_speed",g.aim_speed);Integer(gyro,"sensitivity",g.sensitivity);Float(gyro,"multiplier",g.multiplier);
    Integer(gyro,"rotation",g.rotation);Boolean(gyro,"auto_orientation",g.auto_orientation);
    Boolean(gyro,"invert_x",g.invert_x);Boolean(gyro,"invert_y",g.invert_y);Boolean(gyro,"swap_xy",g.swap_xy);
    const auto weapons_it=aim.find("weapons");
    if(weapons_it!=aim.end()){
        if(!weapons_it->is_object())throw std::invalid_argument("weapons");
        DecodeWeapon(Group(*weapons_it,"main"),a.weapon_profiles[static_cast<std::size_t>(AimWeaponProfile::Main)]);
        DecodeWeapon(Group(*weapons_it,"sidearm"),a.weapon_profiles[static_cast<std::size_t>(AimWeaponProfile::Sidearm)]);
        DecodeWeapon(Group(*weapons_it,"melee"),a.weapon_profiles[static_cast<std::size_t>(AimWeaponProfile::Melee)]);
        a.weapon_profiles_initialized=true;
    }
    const auto& trigger=Group(j,"trigger");
    Boolean(trigger,"enabled",c.trigger.enabled);
    Boolean(trigger,"release_fire",c.trigger.release_fire);
    Boolean(trigger,"tap_fire",c.trigger.tap_fire);
    Boolean(trigger,"show_radius",c.trigger.show_radius);
    Boolean(trigger,"cover_check",c.trigger.cover_check);
    Boolean(trigger,"smoke_check",c.trigger.smoke_check);
    Boolean(trigger,"require_scope",c.trigger.require_scope);
    Boolean(trigger,"fire_configured",c.trigger.fire_configured);
    Boolean(trigger,"activation_configured",c.trigger.activation_configured);
    Boolean(trigger,"show_activation",c.trigger.show_activation);
    Float(trigger,"fire_button_radius",c.trigger.fire_button_radius);
    Float(trigger,"fire_touch_radius",c.trigger.fire_touch_radius);
    Float(trigger,"activation_button_radius",c.trigger.activation_button_radius);
    Float(trigger,"activation_radius",c.trigger.activation_radius);
    Float(trigger,"radius_pixels",c.trigger.radius_pixels);
    Float(trigger,"max_distance",c.trigger.max_distance);
    Integer(trigger,"confirm_ms",c.trigger.confirm_ms);
    Integer(trigger,"interval_ms",c.trigger.interval_ms);
    Integer(trigger,"tap_ms",c.trigger.tap_ms);
    Integer(trigger,"scope_delay_ms",c.trigger.scope_delay_ms);
    Float(trigger,"fire_x",c.trigger.fire_position.x);
    Float(trigger,"fire_y",c.trigger.fire_position.y);
    Float(trigger,"activation_x",c.trigger.activation_position.x);
    Float(trigger,"activation_y",c.trigger.activation_position.y);
    auto& tracking=c.tracking;
    const auto& tracking_json=Group(j,"tracking");
    Boolean(tracking_json,"enabled",tracking.enabled);
    Boolean(tracking_json,"show_range",tracking.show_range);
    Boolean(tracking_json,"cover_check",tracking.cover_check);
    Boolean(tracking_json,"smoke_check",tracking.smoke_check);
    Boolean(tracking_json,"prediction_enabled",tracking.prediction_enabled);
    Integer(tracking_json,"prediction_adjust_ms",tracking.prediction_adjust_ms);
    Choice(tracking_json,"trigger",tracking.trigger,{"cpu-hardware-breakpoint","fire-pulse"});
    tracking.trigger=TrackingTrigger::CpuHardwareBreakpoint;
    Choice(tracking_json,"activation",tracking.activation,{"always","fire","scope","scope-or-fire"});
    Choice(tracking_json,"part",tracking.part,{"head","chest","abdomen","nearest"});
    Choice(tracking_json,"priority",tracking.priority,{"crosshair","distance"});
    Float(tracking_json,"range_pixels",tracking.range_pixels);
    Float(tracking_json,"max_distance",tracking.max_distance);
    Integer(tracking_json,"probability_percent",tracking.probability_percent);
    Integer(tracking_json,"hold_ms",tracking.hold_ms);
    Integer(tracking_json,"target_age_ms",tracking.hold_ms);
    const auto& display=Group(j,"display");Integer(display,"frame_rate",c.frame_rate);Float(display,"menu_scale",c.menu_scale);
    // A changed coordinate source never silently resumes saved automatic input.
    if(migrated_algorithm){c.aim.enabled=false;c.trigger.enabled=false;}
}
}
bool ValidateConfig(const AppConfig& c,std::string& error){
    const auto& a=c.aim;const auto& g=a.gyro;
    const auto& tracking=c.tracking;
    const auto valid_aim=[](const AimWeaponConfig& p){
        return Range(p.radius_pixels,1,10000)&&Range(p.max_distance,1,100000)&&
            p.max_frame_age_ms>=1&&p.max_frame_age_ms<=1000&&Range(p.gyro.aim_speed,1,1000)&&
            p.gyro.sensitivity>=1&&p.gyro.sensitivity<=10000&&Range(p.gyro.multiplier,0,10)&&
            p.gyro.rotation>=0&&p.gyro.rotation<=3&&static_cast<int>(p.part)>=0&&static_cast<int>(p.part)<=3&&
            static_cast<int>(p.trigger)>=0&&static_cast<int>(p.trigger)<=3&&
            static_cast<int>(p.priority)>=0&&static_cast<int>(p.priority)<=1;
    };
    const auto main=a.WeaponProfile(AimWeaponProfile::Main);
    const auto sidearm=a.WeaponProfile(AimWeaponProfile::Sidearm);
    const auto melee=a.WeaponProfile(AimWeaponProfile::Melee);
    if(!ValidateTriggerConfig(c.trigger)||(c.coordinate_mode!=CoordinateMode::None&&c.coordinate_mode!=CoordinateMode::Udp)||
       c.udp_render_delay_ms>300||
       (c.frame_rate!=0&&(c.frame_rate<30||c.frame_rate>240))||!Range(c.menu_scale,0.8f,1.3f)||
       !Range(a.radius_pixels,1,10000)||!Range(a.max_distance,1,100000)||
       a.max_frame_age_ms<1||a.max_frame_age_ms>1000||!Range(g.aim_speed,1,1000)||
       g.sensitivity<1||g.sensitivity>10000||!Range(g.multiplier,0,10)||g.rotation<0||g.rotation>3||
       static_cast<int>(a.part)<0||static_cast<int>(a.part)>3||
       static_cast<int>(a.trigger)<0||static_cast<int>(a.trigger)>3||
       static_cast<int>(a.priority)<0||static_cast<int>(a.priority)>1||
       static_cast<int>(tracking.trigger)<0||static_cast<int>(tracking.trigger)>1||
       static_cast<int>(tracking.activation)<0||static_cast<int>(tracking.activation)>3||
       static_cast<int>(tracking.part)<0||static_cast<int>(tracking.part)>3||
       static_cast<int>(tracking.priority)<0||static_cast<int>(tracking.priority)>1||
       !Range(tracking.range_pixels,1,10000)||!Range(tracking.max_distance,1,100000)||
       tracking.probability_percent<0||tracking.probability_percent>100||
       tracking.prediction_adjust_ms<-50||tracking.prediction_adjust_ms>50||
       tracking.hold_ms<1||tracking.hold_ms>500||
       static_cast<int>(c.draw.faction)<1||static_cast<int>(c.draw.faction)>2||
       !valid_aim(main)||!valid_aim(sidearm)||!valid_aim(melee)){
        error="配置数值超出允许范围";return false;
    }
    error.clear();return true;
}
ConfigLoad LoadConfig(const std::string& path,AppConfig& out,std::string& error){
    error.clear();const int fd=::open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0){if(errno==ENOENT)return ConfigLoad::Missing;error="无法读取配置："+std::string(std::strerror(errno));return ConfigLoad::Invalid;}
    struct stat st{};
    if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_size>65536){::close(fd);error="配置文件类型或大小不正确";return ConfigLoad::Invalid;}
    std::string data;char buffer[4096];bool ok=true;
    for(;;){const auto n=::read(fd,buffer,sizeof(buffer));
        if(n<0){if(errno==EINTR)continue;ok=false;break;}if(!n)break;
        data.append(buffer,static_cast<std::size_t>(n));if(data.size()>65536){ok=false;break;}}
    ::close(fd);if(!ok){error="配置读取失败";return ConfigLoad::Invalid;}
    try {
        AppConfig candidate;Decode(Json::parse(data),candidate);
        if(!ValidateConfig(candidate,error))return ConfigLoad::Invalid;
        out=candidate;return ConfigLoad::Loaded;
    }catch(const std::exception&){error="配置文件格式无效，保留当前设置";return ConfigLoad::Invalid;}
}
bool SaveConfig(const std::string& path,const AppConfig& c,std::string& error){
    if(!ValidateConfig(c,error))return false;
    const std::filesystem::path destination(path);auto folder=destination.parent_path();if(folder.empty())folder=".";
    std::error_code ec;const bool created=std::filesystem::create_directories(folder,ec);
    if(ec){error="无法创建配置目录："+ec.message();return false;}
    if(created&&::chmod(folder.c_str(),0700)){error="无法设置配置目录权限";return false;}
    const auto text=Encode(c).dump(2)+"\n";
    std::string temporary=(folder/(destination.filename().string()+".tmp.XXXXXX")).string();
    const int fd=::mkstemp(temporary.data());
    if(fd<0){error="无法创建配置临时文件："+std::string(std::strerror(errno));return false;}
    bool ok=::fchmod(fd,0600)==0;std::size_t offset=0;
    while(ok&&offset<text.size()){
        const auto n=::write(fd,text.data()+offset,text.size()-offset);
        if(n<0&&errno==EINTR)continue;
        if(n<=0){ok=false;break;}
        offset+=static_cast<std::size_t>(n);
    }
    if(ok)ok=::fsync(fd)==0;
    if(::close(fd))ok=false;
    if(ok)ok=::rename(temporary.c_str(),destination.c_str())==0;
    if(!ok){const int reason=errno;::unlink(temporary.c_str());error="配置保存失败："+std::string(std::strerror(reason));return false;}
    const int directory=::open(folder.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(directory>=0){::fsync(directory);::close(directory);}
    error.clear();return true;
}
} // namespace cfm
