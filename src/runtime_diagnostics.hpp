#pragma once
#include "cfm/binding_status.hpp"
#include "cfm/reader.hpp"
#include "cfm/udp_live.hpp"
#include "cfm/tracking.hpp"
#include "cfm/ballistic.hpp"
#include "json.hpp"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string_view>

// Export only known, typed telemetry. Never copy an entire nested object from
// runtime_status: later features may put unrelated data there.
namespace cfm::diagnostics {
using Json=nlohmann::json;
inline bool Unsigned(const Json& from,const char* key,std::uint64_t& value){
    if(!from.is_object())return false;
    const auto it=from.find(key);
    if(it==from.end()||!it->is_number_integer())return false;
    if(it->is_number_unsigned()){value=it->get<std::uint64_t>();return true;}
    const auto n=it->get<std::int64_t>();if(n<0)return false;
    value=static_cast<std::uint64_t>(n);return true;
}
inline void Counters(Json& to,const Json& from,std::initializer_list<const char*> keys){
    for(const auto* key:keys){std::uint64_t value=0;if(Unsigned(from,key,value))to[key]=value;}
}
inline void Booleans(Json& to,const Json& from,std::initializer_list<const char*> keys){
    if(!from.is_object())return;
    for(const auto* key:keys){const auto it=from.find(key);if(it!=from.end()&&it->is_boolean())to[key]=*it;}
}
inline void Choice(Json& to,const Json& from,const char* key,std::initializer_list<const char*> values){
    if(!from.is_object())return;
    const auto it=from.find(key);if(it==from.end()||!it->is_string())return;
    for(const auto* value:values)if(*it==value){to[key]=value;return;}
}
// Old releases contain a free-form read_error. Only map known literals; do
// not export a vendor exception, address, player name or authentication text.
inline const char* ReaderErrorCode(const Json& from){
    if(!from.is_object())return "unavailable";
    const auto it=from.find("read_error");if(it==from.end()||!it->is_string())return "unavailable";
    const auto& text=it->get_ref<const std::string&>();
    if(text.empty())return "none";
    if(text=="Live scene/Transform resolver is not verified for this build")return "reader_unverified";
    if(text=="Scene snapshot failed")return "scene_snapshot";
    if(text=="Scene changed during pose sampling")return "scene_changed";
    if(text=="Actor count exceeds 256")return "roster_limit";
    if(text=="Live camera resolver is not verified for this build")return "camera_unverified";
    if(text=="Camera refresh failed")return "camera_read";
    if(text=="Atomic pose requires the sampled scene camera")return "atomic_camera";
    if(text=="游戏进程已退出或身份发生变化")return "process_changed";
    return "unclassified";
}
inline void Scalars(Json& to,const Json& from,std::initializer_list<const char*> keys){
    if(!from.is_object())return;
    for(const auto* key:keys){
        const auto it=from.find(key);
        if(it==from.end())continue;
        if(it->is_boolean() || (it->is_number()&&std::isfinite(it->get<double>())))to[key]=*it;
    }
}
inline void Strings(Json& to,const Json& from,std::initializer_list<const char*> keys){
    if(!from.is_object())return;
    for(const auto* key:keys){
        const auto it=from.find(key);
        if(it!=from.end()&&it->is_string()&&it->get_ref<const std::string&>().size()<=1024)to[key]=*it;
    }
}
inline const Json& Object(const Json& from,const char* key){
    static const Json empty=Json::object();
    if(!from.is_object())return empty;
    const auto it=from.find(key);return it!=from.end()&&it->is_object()?*it:empty;
}
inline bool Is(const Json& from,const char* key,bool value){
    const auto it=from.find(key);return it!=from.end()&&it->is_boolean()&&*it==value;
}
inline void Numbers(Json& to,const Json& from,std::initializer_list<const char*> keys){
    if(!from.is_object())return;
    for(const auto* key:keys){const auto it=from.find(key);
        if(it!=from.end()&&it->is_number()&&std::isfinite(it->get<double>()))to[key]=*it;
    }
}
inline void HasTarget(Json& to,const Json& from){
    std::uint64_t target=0;if(Unsigned(from,"target",target))to["has_target"]=target!=0;
}
inline bool Digits(std::string_view text){
    return !text.empty()&&text.size()<=20&&text.find_first_not_of("0123456789")==std::string_view::npos;
}
inline std::string SceneStage(std::string_view text){
    if(text.size()>128)return {};
    for(const auto* stage:{"actor_roster","base_game","controller","controller_pawn","engine_instance",
        "final_camera","final_controller","final_local_player","final_pawn_protection","final_protected_fields",
        "final_roster_header","final_roster_items","final_world","game_world","local_camp_read","local_camp_value",
        "local_player","ok","pawn_protection","protected_fields","raw_roster","roster_header_or_camera",
        "roster_items","scene_roots","static_slots","udp_begin","world_manager_instance"})
        if(text==stage)return stage;
    std::string prefix;
    for(const auto* root:{"protected_fields.","final_protected_fields."}){
        const std::string_view p=root;
        if(text.substr(0,p.size())==p){prefix=p;text.remove_prefix(p.size());break;}
    }
    if(prefix.empty())return {};
    if(text=="snapshot_mismatch")return prefix+"snapshot_mismatch";
    if(text.substr(0,6)=="first."){prefix+="first.";text.remove_prefix(6);}
    else if(text.substr(0,7)=="second."){prefix+="second.";text.remove_prefix(7);}
    else return {};
    for(const auto* stage:{"route_entry_read","route_entry_pattern","route_entry_return","route_thunk_read",
        "route_thunk_pattern","route_handler_pointer","route_handler_read","route_handler_pattern",
        "route_thunk_address","route_owner_read","route_link1_read","route_link2_read","route_bridge_read",
        "route_bridge_pointer","current_game","bridge_read","roster_field","roster_flags","roster_container_pointer",
        "roster_alias_pointer","roster_raw_read","roster_alias_mismatch","roster_list_read","roster_list_pointer","info_duplicate"})
        if(text==stage)return prefix+stage;
    // Collapse indices/counts to finite categories; never relay arbitrary text.
    if(text.substr(0,11)=="info_count."&&Digits(text.substr(11)))return prefix+"info_count";
    if(text.substr(0,5)=="info["){
        const auto end=text.find(']');
        if(end!=std::string_view::npos&&Digits(text.substr(5,end-5)))
            for(const auto* leaf:{".pawn",".field",".original",".alias",".flags"})
                if(text.substr(end+1)==leaf)return prefix+"info"+leaf;
    }
    return {};
}
inline void SceneField(Json& to,const Json& from){
    const auto it=from.find("scene_failure_stage");
    if(it!=from.end()&&it->is_string()){
        auto stage=SceneStage(it->get_ref<const std::string&>());
        if(!stage.empty())to["scene_failure_stage"]=std::move(stage);
    }
}
inline Json AimStatus(const Json& from){
    Json to=Json::object();
    Booleans(to,from,{"enabled","effective","gyro_ready","paused","triggered","profile_enabled",
        "cover_check","smoke_check","cover_ready","smoke_ready","ballistic_aim","ballistic_ready",
        "ballistic_active","curve_aim","curve_active"});
    Choice(to,from,"trigger",{"always","fire","scope","scope-or-fire"});
    Choice(to,from,"part",{"head","chest","abdomen","nearest"});
    Choice(to,from,"priority",{"crosshair","distance"});
    Choice(to,from,"weapon_profile",{"main","sidearm","melee"});
    Counters(to,from,{"gyro_packets","gyro_stops","gyro_write_failures","smoke_volumes","range_ready","max_frame_age_ms"});
    Numbers(to,from,{"radius_pixels","max_distance","gyro_x","gyro_y"});
    HasTarget(to,from);return to;
}
inline Json TrackingStatus(const Json& from){
    Json to=Json::object(),selection=Json::object();
    Booleans(to,from,{"enabled","armed","active","supported","foreground","cover_check","smoke_check"});
    Choice(to,from,"trigger",{"cpu-hardware-breakpoint","fire-pulse"});
    Choice(to,from,"activation",{"always","fire","scope","scope-or-fire"});
    Choice(to,from,"part",{"head","chest","abdomen","nearest"});
    Choice(to,from,"priority",{"crosshair","distance"});
    Counters(to,from,{"hits","accepted","rejected","verified","last_event_count","last_event_ms",
        "hold_ms","probability_percent","expires_ms","lease_timeouts","updates","retry_waits",
        "publish_attempts","publish_expired","publish_failures","record_failures","record_failure_streak","binding_only_updates","direction_updates_avoided"});
    Choice(to,from,"record_stage",{"not-checked","ready","read","count","trace-pc","downstream-pc","counter-regressed","component"});
    Choice(to,from,"last_record_failure",{"none","read","count","trace-pc","downstream-pc","counter-regressed","component"});
    Numbers(to,from,{"range_pixels","max_distance","max_update_ms","max_publish_ms"});
    Choice(to,from,"runtime_gate",{"not-evaluated","lease-expired","cleanup","disabled","input-unavailable",
        "configuration","selection","retry-wait","path-unverified","record-failure","publish-expired",
        "publish-driver-failure","ready","probability-skipped"});
    HasTarget(to,from);
    const auto& s=Object(from,"selection");
    Json counts=Json::object();
    for(const auto* gate:kTrackingSelectionGates){
        Choice(selection,s,"gate",{gate});Counters(counts,Object(from,"selection_counts"),{gate});
    }
    if(!counts.empty())to["selection_counts"]=std::move(counts);
    Choice(selection,s,"point_name",{"none","head","chest","abdomen","nearest","neck","pelvis",
        "left-shoulder","left-upper-arm","left-elbow","left-hand","right-shoulder","right-upper-arm","right-elbow",
        "right-hand","left-thigh","left-knee","left-ankle","right-thigh","right-knee","right-ankle","left-toes","right-toes"});
    Booleans(selection,s,{"cover_ready","smoke_ready","cover_fallback","has_coordinate_age",
        "fire_component_ready","ballistic_direction_ready","activation_ready"});
    Counters(selection,s,{"frame_age_ms","eligible_targets","fresh_targets","newest_coordinate_age_ms"});
    if(!selection.empty())to["selection"]=std::move(selection);
    Json prediction=Json::object();const auto& p=Object(from,"prediction");
    Booleans(prediction,p,{"enabled","applied"});
    Counters(prediction,p,{"intervals"});Numbers(prediction,p,{"adjust_ms","lead_ms","speed"});
    Choice(prediction,p,"stage",{"disabled","no-target","unavailable","warming","ready","stationary",
        "discontinuity","zero-lead","invalid-point","outside-range","cover","smoke","applied"});
    if(!prediction.empty())to["prediction"]=std::move(prediction);
    return to;
}
inline Json RuntimeStatus(const Json& from){
    Json to=Json::object();
    Scalars(to,from,{"schema","timestamp_ms","overlay_pid","game_pid","game_starttime_ticks",
        "reader_bound","fps","target_fps","configured_fps","surface_width","surface_height","rotation",
        "menu_expanded","frame_valid","frame_age_ms","frame_actors","boxes","skeleton_segments",
        "head_markers","imgui_vertices","local_camp","observer_or_replay"});
    Strings(to,from,{"reader_revision","driver","coordinate_mode"});
    Json draw=Json::object(),sample=Json::object(),window=Json::object(),rejects=Json::object();
    Json udp=Json::object(),binding=Json::object();
    const auto& network=Object(from,"udp");
    Choice(udp,network,"state",{"等待 UDP 会话","UDP 坐标接收正常","游戏进程已变化","游戏网络布局未匹配",
        "当前对局会话尚未就绪","未找到已验证的 IPv4 游戏 UDP 连接","系统未开放 UDP 只读收包能力","等待新鲜 UDP 人物坐标"});
    Counters(udp,network,{"epoch","datagrams","decoded","position_records","accepted_records",
        "decode_errors","stale_packets","last_position_ms","system_error","session_failures"});
    for(unsigned i=0;i<static_cast<unsigned>(cfm::udp::SessionStage::Count);++i)
        Choice(udp,network,"session_stage",{cfm::udp::SessionStageName(static_cast<cfm::udp::SessionStage>(i))});
    std::uint64_t pass=0;if(Unsigned(network,"session_pass",pass)&&pass<=2)udp["session_pass"]=pass;
    const auto& bind=Object(from,"binding");
    Choice(binding,bind,"stage",{"waiting_process","process_identity","driver_attach","module_base",
        "module_read","module_elf","proc_memory","identity_recheck","reader_create","ready","process_lost"});
    Booleans(binding,bind,{"failed"});
    Counters(binding,bind,{"attempted_pid","attempts","failures","last_attempt_ms","last_success_ms"});
    Scalars(draw,Object(from,"draw_config"),{"boxes","skeleton","top_lines","enemy_count","free_for_all"});
    Choice(draw,Object(from,"draw_config"),"faction",{"defender","infiltrator"});
    Scalars(sample,Object(from,"sample"),{"attempts","successes","last_ms","max_ms","mean_ms",
        "slow_reads_100ms","scene_ok","frame_committed","actors","alive","enemies","attempted","ready","published"});
    Counters(sample,Object(from,"sample"),{"smoke_requested_samples","smoke_collected_samples",
        "ballistic_requested_samples","ballistic_collected_samples"});
    for(std::size_t i=0;i<kReaderRejectReasonCount;++i){
        Choice(sample,Object(from,"sample"),"reject",{ReaderRejectReasonName(static_cast<ReaderRejectReason>(i))});
        Choice(to,from,"last_reject",{ReaderRejectReasonName(static_cast<ReaderRejectReason>(i))});
    }
    SceneField(sample,Object(from,"sample"));SceneField(to,from);
    Scalars(window,Object(from,"window"),{"elapsed_ms","rendered_frames","valid_frames","frames_with_pose",
        "frames_with_drawing","future_drops","stale_drops","samples","read_total_ms","slow_reads_100ms",
        "scene_ok","committed","ready","published"});
    Counters(window,Object(from,"window"),{"smoke_requested_samples","smoke_collected_samples",
        "ballistic_requested_samples","ballistic_collected_samples"});
    for(const char* group:{"sample","window"}){
        Json stages=Json::object();const auto& source=Object(from,group);
        for(const auto* stage:kBallisticReadStages){
            Counters(stages,Object(source,"ballistic_stages"),{stage});
            if(!std::strcmp(group,"sample"))Choice(sample,source,"ballistic_read_stage",{stage});
        }
        if(!stages.empty())(std::strcmp(group,"sample")?window:sample)["ballistic_stages"]=std::move(stages);
    }
    for(std::size_t i=1;i<kReaderRejectReasonCount;++i){
        Scalars(rejects,Object(Object(from,"window"),"rejected"),
            {ReaderRejectReasonName(static_cast<ReaderRejectReason>(i))});
    }
    window["rejected"]=std::move(rejects);
    to["draw_config"]=std::move(draw);to["sample"]=std::move(sample);to["window"]=std::move(window);
    const auto& camps=Object(from,"camp_counts");
    if(camps.is_object()){
        Json safe=Json::object();
        for(const auto* key:{"0","1","2","3","4","5","6"}){
            std::uint64_t count=0;if(Unsigned(camps,key,count))safe[key]=count;
        }
        to["camp_counts"]=std::move(safe);
    }
    // Empty objects mean this runtime did not publish the new fields. Do not
    // manufacture Ready/zero values for older binaries.
    to["udp"]=std::move(udp);to["binding"]=std::move(binding);
    Json roster=Json::object();
    Booleans(roster,Object(from,"roster"),{"controller_known","marker_differs"});
    Counters(roster,Object(from,"roster"),{"raw_entries","self_excluded",
        "nonlocal_marker_retained","nonlocal_marker_with_pose"});
    to["roster"]=std::move(roster);
    to["aim"]=AimStatus(Object(from,"aim"));to["tracking"]=TrackingStatus(Object(from,"tracking"));
    to["reader_error_code"]=ReaderErrorCode(from);
    return to;
}
inline Json SurfaceStatus(const Json& from){
    if(!from.is_object())return nullptr;
    Json to=Json::object(),device=Json::object(),gl=Json::object();
    Scalars(to,from,{"schema","timestamp_ms","pid","ok","width","height","rotation"});
    Strings(to,from,{"revision","source","error","bridge"});
    Strings(device,Object(from,"device"),{"model","manufacturer","android","sdk","build","abi"});
    Scalars(device,Object(from,"device"),{"page_size"});
    Strings(gl,Object(from,"gl"),{"vendor","renderer","version"});
    to["device"]=std::move(device);to["gl"]=std::move(gl);return to;
}
template<class IsAlive>
Json Capture(const Json& state,std::uint64_t now,IsAlive alive){
    Json result={{"collected_ms",now},{"fresh",false}};
    if(!state.is_object())return result;
    result["status"]=RuntimeStatus(state);
    std::uint64_t pid=0,stamp=0;
    if(!Unsigned(state,"overlay_pid",pid)||!pid||pid>2147483647||!Unsigned(state,"timestamp_ms",stamp))return result;
    const bool process_alive=alive(static_cast<int>(pid));
    result["process_alive"]=process_alive;
    // Monotonic milliseconds: reject stale files, future clocks and dead PIDs.
    result["fresh"]=process_alive&&now>=stamp&&now-stamp<=2500;
    if(now>=stamp)result["status_age_ms"]=now-stamp;
    return result;
}
inline Json Assessment(const Json& capture){
    const auto reason=[](const char* code,const char* message){return Json{{"code",code},{"message",message}};};
    // Assess only the current run, never old status left on shared storage.
    if(!capture.is_object()||!capture.contains("fresh")||capture["fresh"]!=true)
        return reason("D00","未采到当前项目的新鲜状态；旧状态不能作为本次故障证据");
    const auto& state=Object(capture,"status");
    if(!state.contains("reader_bound")||!state["reader_bound"].is_boolean())
        return reason("D01","运行版本未提供读取器状态，需核对成品版本");
    if(state["reader_bound"]==false){
        const auto& bind=Object(state,"binding");
        if(bind.contains("stage")&&bind["stage"].is_string()){
            for(const auto stage:{BindingStage::Waiting,BindingStage::Identity,BindingStage::DriverAttach,
                BindingStage::Module,BindingStage::MemoryRead,BindingStage::Elf,BindingStage::ProcOpen,
                BindingStage::IdentityCheck,BindingStage::Provider,BindingStage::Lost})
                if(bind["stage"]==BindingStageCode(stage))return reason("D10",BindingStageMessage(stage));
        }
        return reason("D11","游戏读取器未绑定；当前版本未记录具体绑定阶段");
    }
    const auto& sample=Object(state,"sample");
    if(state.contains("reader_error_code")&&state["reader_error_code"]=="reader_unverified")
        return reason("D20","当前版本的人物读取器未通过布局验证");
    if(sample.contains("scene_ok")&&sample["scene_ok"]==false)
        return reason("D21","读取器已绑定，但对局场景未读取成功；需结合 UDP 状态和局内复测判断");
    const auto& udp=Object(state,"udp");
    if(state.contains("coordinate_mode")&&state["coordinate_mode"]=="udp"&&
       udp.contains("state")&&udp["state"]!="UDP 坐标接收正常")
        return reason("D30","UDP 尚未就绪，报告已保留收包、解码计数和系统错误码");
    std::uint64_t published=0,boxes=0,bones=0;
    if(Unsigned(sample,"published",published)&&!published)
        return reason("D31","当前样本没有可发布人物，需核对人物名单与坐标拒绝统计");
    const auto& draw=Object(state,"draw_config");
    if(draw.contains("boxes")&&draw["boxes"]==false&&draw.contains("skeleton")&&draw["skeleton"]==false)
        return reason("D40","方框与骨骼绘制开关均为关闭");
    if((Unsigned(state,"boxes",boxes)&&boxes)||(Unsigned(state,"skeleton_segments",bones)&&bones))
        return reason("D50","项目已输出方框或骨骼数据；不代表屏幕实际可见，仍需用户确认");
    return reason("D41","未输出方框或骨骼；不能仅凭接收成功判定绘制正常");
}
inline Json AimAssessment(const Json& capture){
    const auto reason=[](const char* code,const char* message){return Json{{"code",code},{"message",message}};};
    if(!Is(capture,"fresh",true))return reason("A00","没有当前运行的新鲜自瞄状态");
    const auto& state=Object(capture,"status");const auto& aim=Object(state,"aim");
    if(!aim.contains("enabled"))return reason("A01","运行版本未提供有效的自瞄状态");
    if(Is(aim,"enabled",false))return reason("A10","自瞄开关当前关闭；不能据此判定设备不支持");
    if(Is(aim,"paused",true))return reason("A11","菜单或调整界面正在暂停自瞄");
    if(Is(aim,"gyro_ready",false))return reason("A12","陀螺仪输出通道未就绪；需核对驱动能力与初始化");
    if(Is(aim,"profile_enabled",false))return reason("A13","当前武器配置未启用自瞄");
    if(Is(state,"reader_bound",false)||Is(state,"frame_valid",false))
        return reason("A20","尚无有效对局读取帧，自瞄暂不具备输入条件");
    std::uint64_t age=0,limit=0;
    if(Unsigned(state,"frame_age_ms",age)&&Unsigned(aim,"max_frame_age_ms",limit)&&age>limit)
        return reason("A21","本地对局帧已超过自瞄有效期");
    if(Is(aim,"effective",false))return reason("A14","自瞄已开启但当前未生效；需结合进程身份和武器配置");
    if(Is(aim,"triggered",false))return reason("A30","尚未满足当前开火／开镜触发条件");
    if(Is(aim,"cover_check",true)&&Is(aim,"cover_ready",false))return reason("A31","PhysX 掩体快照未就绪");
    if(Is(aim,"smoke_check",true)&&Is(aim,"smoke_ready",false))return reason("A32","烟雾快照未就绪");
    if(Is(aim,"has_target",false))return reason("A40","当前未选中目标；需结合范围、部位、坐标时效和过滤状态，不等于驱动失效");
    if(Is(aim,"has_target",true))return reason("A50","当前已选中目标；输出计数不能替代实际转向效果验证");
    return reason("A01","缺少判断自瞄状态所需的字段");
}
// Transitions describe observations, not causes (a match ending may also
// remove all drawing). Missing/old samples break continuity explicitly.
inline Json Transitions(const Json& previous,const Json& current){
    Json events=Json::array();if(!previous.is_object()||previous.empty())return events;
    const bool was=Is(previous,"fresh",true),now=Is(current,"fresh",true);
    if(was!=now)events.push_back(now?"status-resumed":"status-unavailable");
    if(!was||!now)return events;
    const auto& a=Object(previous,"status");const auto& b=Object(current,"status");
    const auto changed=[&](const char* key){std::uint64_t x=0,y=0;return Unsigned(a,key,x)&&Unsigned(b,key,y)&&x!=y;};
    if(changed("overlay_pid")){events.push_back("overlay-process-changed");return events;}
    if(changed("game_pid")||changed("game_starttime_ticks")){events.push_back("game-identity-changed");return events;}
    const auto before=Assessment(previous)["code"],after=Assessment(current)["code"];
    if(before=="D50"&&after!="D50")events.push_back("drawing-output-lost");
    if(before!="D50"&&after=="D50")events.push_back("drawing-output-resumed");
    const auto& old_udp=Object(a,"udp");const auto& new_udp=Object(b,"udp");
    for(const auto* field:{"state","session_stage"})
        if(old_udp.contains(field)&&new_udp.contains(field)&&old_udp[field]!=new_udp[field]){
            events.push_back("udp-status-changed");break;
        }
    return events;
}
} // namespace cfm::diagnostics
