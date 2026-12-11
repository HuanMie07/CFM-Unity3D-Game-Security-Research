#include "../src/runtime_diagnostics.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
#include <tuple>
using namespace cfm::diagnostics;
int main(){
    Json state={{"schema",1},{"overlay_pid",42},{"timestamp_ms",1000},
        {"reader_revision","test"},{"driver","Paradise"},{"coordinate_mode","algorithm"},
        {"frame_valid",true},{"fps",120.0},{"card","not-exported"},{"read_error","not-exported"},
        {"aim",{{"target",123}}},{"sample",{{"last_ms",140.0},{"slow_reads_100ms",2},{"card","not-exported"}}},
        {"window",{{"stale_drops",3},{"rejected",{{"pose_snapshot",4},{"secret",999}}}}}};
    const auto alive=[](int pid){return pid==42;};
    auto result=Capture(state,3500,alive);assert(result["fresh"]==true&&result["status_age_ms"]==2500);
    assert(!Capture(state,3501,alive)["fresh"].get<bool>());
    assert(!Capture(state,999,alive)["fresh"].get<bool>());
    assert(!Capture(state,1001,[](int){return false;})["fresh"].get<bool>());
    const auto filtered=result["status"];
    assert(!filtered.contains("card")&&!filtered.contains("read_error"));
    assert(filtered["aim"].size()==1&&filtered["aim"]["has_target"]==true);
    assert(!filtered["sample"].contains("card")&&filtered["sample"]["last_ms"]==140.0);
    assert(filtered["window"]["rejected"]["pose_snapshot"]==4&&!filtered["window"]["rejected"].contains("secret"));
    assert(filtered["roster"].empty()); // No fabricated fields for older runtimes.
    assert(!filtered["tracking"].contains("prediction")&&!filtered["sample"].contains("ballistic_stages"));
    assert(!filtered["tracking"].contains("activation"));
    auto activating=state;activating["tracking"]["selection"]["gate"]="ready";
    assert(!RuntimeStatus(activating)["tracking"]["selection"].contains("activation_ready"));
    activating["tracking"]["selection"]["gate"]="activation";
    activating["tracking"]["selection_counts"]={{"activation",7},{"secret",99}};
    for(const auto* activation:{"always","fire","scope","scope-or-fire"})for(bool ready:{false,true}){
        activating["tracking"]["activation"]=activation;
        activating["tracking"]["selection"]["activation_ready"]=ready;
        const auto safe=RuntimeStatus(activating)["tracking"];
        assert(safe["activation"]==activation&&safe["selection"]["activation_ready"]==ready);
        assert(safe["selection"]["gate"]=="activation"&&safe["selection_counts"]["activation"]==7);
        assert(safe["selection_counts"].size()==1&&safe.dump().find("secret")==std::string::npos);
    }
    for(const auto& bad:{Json(nullptr),Json(1),Json(true),Json("secret"),Json{{"secret","hidden"}},Json::array()}){
        activating["tracking"]["activation"]=bad;
        assert(!RuntimeStatus(activating)["tracking"].contains("activation"));
    }
    for(const auto& bad:{Json(nullptr),Json(1),Json(-1),Json("false"),Json{{"secret","hidden"}},Json::array()}){
        activating["tracking"]["selection"]["activation_ready"]=bad;
        assert(!RuntimeStatus(activating)["tracking"]["selection"].contains("activation_ready"));
    }
    for(const auto& bad:{Json(nullptr),Json(-1),Json(true),Json(1.5),Json("7"),Json{{"secret","hidden"}}}){
        activating["tracking"]["selection_counts"]["activation"]=bad;
        assert(!RuntimeStatus(activating)["tracking"].contains("selection_counts"));
    }
    auto predictive=state;
    predictive["tracking"]["prediction"]={{"enabled",true},{"adjust_ms",-25},{"stage","applied"},
        {"applied",true},{"intervals",2},{"lead_ms",32.5},{"speed",6.0},{"address",123},{"name","secret"}};
    const auto safe_prediction=RuntimeStatus(predictive)["tracking"]["prediction"];
    assert(safe_prediction.size()==7&&safe_prediction["adjust_ms"]==-25&&safe_prediction["stage"]=="applied");
    assert(safe_prediction.dump().find("secret")==std::string::npos);
    for(const auto* group:{"sample","window"})for(const auto* stage:cfm::kBallisticReadStages){
        predictive[group]["ballistic_stages"]={{stage,17},{"secret",22}};
        predictive["sample"]["ballistic_read_stage"]=stage;
        auto safe=RuntimeStatus(predictive);
        assert(safe[group]["ballistic_stages"].size()==1&&safe[group]["ballistic_stages"][stage]==17);
        assert(safe["sample"]["ballistic_read_stage"]==stage);
        for(const auto& bad:{Json(true),Json(-1),Json(1.5),Json("secret"),Json::object()}){
            predictive[group]["ballistic_stages"][stage]=bad;
            assert(!RuntimeStatus(predictive)[group].contains("ballistic_stages"));
        }
    }
    predictive["sample"]["ballistic_read_stage"]="secret";
    predictive["tracking"]["prediction"]["stage"]="secret";
    predictive["tracking"]["prediction"]["adjust_ms"]="secret";
    predictive["tracking"]["prediction"]["speed"]=std::numeric_limits<double>::infinity();
    assert(RuntimeStatus(predictive).dump().find("secret")==std::string::npos);
    assert(!RuntimeStatus(predictive)["tracking"]["prediction"].contains("speed"));
    auto with_roster=state;
    with_roster["roster"]={{"raw_entries",10},{"self_excluded",1},{"controller_known",true},
        {"marker_differs",true},{"nonlocal_marker_retained",1},{"nonlocal_marker_with_pose",1},
        {"controller_address",123456},{"marker_address",567890},{"name","not-exported"}};
    const auto safe_roster=RuntimeStatus(with_roster)["roster"];
    assert(safe_roster.size()==6&&safe_roster["raw_entries"]==10&&safe_roster["nonlocal_marker_retained"]==1);
    assert(safe_roster["marker_differs"]==true&&!safe_roster.contains("controller_address")&&!safe_roster.contains("name"));
    for(const auto* key:{"raw_entries","self_excluded","nonlocal_marker_retained","nonlocal_marker_with_pose"}){
        for(const auto& bad:{Json(-1),Json(true),Json(1.5),Json("1"),Json{{"secret","hidden"}}}){
            auto malformed=with_roster;malformed["roster"][key]=bad;
            assert(!RuntimeStatus(malformed)["roster"].contains(key));
        }
    }
    for(const auto* key:{"controller_known","marker_differs"}){
        auto malformed=with_roster;malformed["roster"][key]=1;
        assert(!RuntimeStatus(malformed)["roster"].contains(key));
    }
    for(const auto* group:{"sample","window"})
        for(const auto* counter:{"smoke_requested_samples","smoke_collected_samples",
            "ballistic_requested_samples","ballistic_collected_samples"}){
            assert(!filtered[group].contains(counter)); // Older runtime: unknown, not zero.
            auto with_counter=state;with_counter[group][counter]=17;
            assert(RuntimeStatus(with_counter)[group][counter]==17);
            for(const auto& bad:{Json(-1),Json(true),Json(1.5),Json("17"),Json::array(),Json{{"secret","hidden"}}}){
                with_counter[group][counter]=bad;
                assert(!RuntimeStatus(with_counter)[group].contains(counter));
            }
        }
    for(Json invalid:{Json(nullptr),Json::array(),Json("bad")})assert(!Capture(invalid,1001,alive)["fresh"].get<bool>());
    for(Json bad:{Json(-1),Json(0),Json(2147483648ULL),Json(std::numeric_limits<std::uint64_t>::max()),Json("42"),Json(42.0),Json(nullptr)}){
        auto wrong=state;wrong["overlay_pid"]=bad;
        assert(!Capture(wrong,1001,[](int){assert(false);return true;})["fresh"].get<bool>());
    }
    for(Json bad:{Json(-1),Json("1000"),Json(1000.0),Json(nullptr)}){
        auto wrong=state;wrong["timestamp_ms"]=bad;assert(!Capture(wrong,1001,alive)["fresh"].get<bool>());
    }
    auto nested=state;nested["fps"]=Json{{"card","hidden"}};nested["sample"]=Json::array();
    nested["window"]["rejected"]["scene"]=Json{{"card","hidden"}};
    assert(!RuntimeStatus(nested).contains("fps"));assert(RuntimeStatus(nested)["sample"].empty());
    assert(!RuntimeStatus(nested)["window"]["rejected"].contains("scene"));
    const Json surface={{"ok",true},{"revision","test"},{"error","stage=eglInitialize"},{"card","hidden"},
        {"device",{{"model","fixture"},{"serial","hidden"}}},{"gl",{{"renderer","fixture"},{"card","hidden"}}}};
    const auto safe=SurfaceStatus(surface);assert(safe["ok"]==true&&!safe.contains("card"));
    assert(!safe["device"].contains("serial")&&!safe["gl"].contains("card"));
    assert(SurfaceStatus(nullptr).is_null());
    auto udp_state=state;udp_state["reader_bound"]=true;udp_state["coordinate_mode"]="udp";
    udp_state["read_error"]="Scene snapshot failed";
    udp_state["udp"]={{"state","当前对局会话尚未就绪"},{"epoch",2},{"datagrams",10},
        {"session_stage","disconnected"},{"session_pass",1},{"session_failures",4},
        {"decoded",9},{"position_records",20},{"accepted_records",18},{"decode_errors",1},
        {"stale_packets",0},{"last_position_ms",999},{"system_error",13},
        {"key","secret-key"},{"payload","secret-payload"},{"address","hidden-endpoint"},
        {"session",{{"key","nested-key"}}}};
    udp_state["binding"]={{"stage","driver_attach"},{"failed",true},{"attempted_pid",20},
        {"attempts",3},{"failures",2},{"last_attempt_ms",900},{"last_success_ms",100},
        {"error","untrusted-secret"}};
    const auto saved=RuntimeStatus(udp_state);
    assert(saved["udp"]["datagrams"]==10&&saved["udp"]["system_error"]==13&&saved["udp"].size()==13);
    assert(saved["udp"]["session_stage"]=="disconnected"&&saved["udp"]["session_failures"]==4);
    assert(saved["binding"]["stage"]=="driver_attach"&&saved["binding"]["failed"]==true);
    assert(saved["binding"].size()==7&&saved["reader_error_code"]=="scene_snapshot");
    assert(saved.dump().find("secret")==std::string::npos&&saved.dump().find("endpoint")==std::string::npos);
    assert(RuntimeStatus(state)["udp"].empty()&&RuntimeStatus(state)["binding"].empty());
    for(const Json& bad:{Json(true),Json(-1),Json("4"),Json(4.5),Json::array(),Json{{"key","hidden"}}}){
        auto malformed=udp_state;malformed["udp"]["decoded"]=bad;malformed["binding"]["attempts"]=bad;
        const auto safe=RuntimeStatus(malformed);
        assert(!safe["udp"].contains("decoded")&&!safe["binding"].contains("attempts"));
    }
    auto malformed=udp_state;malformed["udp"]["state"]="secret-key";
    malformed["binding"]["stage"]="vendor exception with secret";malformed["binding"]["failed"]=1;
    malformed["read_error"]="unexpected text with secret";
    auto safe_status=RuntimeStatus(malformed);
    assert(!safe_status["udp"].contains("state")&&!safe_status["binding"].contains("stage"));
    assert(!safe_status["binding"].contains("failed")&&safe_status["reader_error_code"]=="unclassified");
    assert(safe_status.dump().find("secret")==std::string::npos);
    malformed["udp"]["session_stage"]="secret-value";malformed["udp"]["session_pass"]=3;
    safe_status=RuntimeStatus(malformed);
    assert(!safe_status["udp"].contains("session_stage")&&!safe_status["udp"].contains("session_pass"));
    for(unsigned i=0;i<static_cast<unsigned>(cfm::udp::SessionStage::Count);++i){
        const auto* name=cfm::udp::SessionStageName(static_cast<cfm::udp::SessionStage>(i));
        malformed["udp"]["session_stage"]=name;assert(RuntimeStatus(malformed)["udp"]["session_stage"]==name);
    }
    assert(Assessment(Capture(udp_state,3501,alive))["code"]=="D00");
    udp_state["reader_bound"]=false;
    assert(Assessment(Capture(udp_state,1001,alive))["message"]==cfm::BindingStageMessage(cfm::BindingStage::DriverAttach));
    udp_state.erase("binding");assert(Assessment(Capture(udp_state,1001,alive))["code"]=="D11");
    udp_state["reader_bound"]=true;udp_state["sample"]["scene_ok"]=false;
    assert(Assessment(Capture(udp_state,1001,alive))["code"]=="D21");
    udp_state["read_error"]="Live scene/Transform resolver is not verified for this build";
    assert(Assessment(Capture(udp_state,1001,alive))["code"]=="D20");
    udp_state["read_error"]="";udp_state["sample"]["scene_ok"]=true;
    assert(Assessment(Capture(udp_state,1001,alive))["code"]=="D30");
    udp_state["udp"]["state"]="UDP 坐标接收正常";udp_state["sample"]["published"]=0;
    assert(Assessment(Capture(udp_state,1001,alive))["code"]=="D31");
    udp_state["sample"]["published"]=3;udp_state["draw_config"]={{"boxes",false},{"skeleton",false}};
    assert(Assessment(Capture(udp_state,1001,alive))["code"]=="D40");
    udp_state["draw_config"]["boxes"]=true;udp_state["boxes"]=2;
    assert(Assessment(Capture(udp_state,1001,alive))["code"]=="D50");
    udp_state["boxes"]=0;assert(Assessment(Capture(udp_state,1001,alive))["code"]=="D41");
    const std::pair<const char*,const char*> stages[]={
        {"udp_begin","udp_begin"},{"protected_fields.first.route_thunk_pattern","protected_fields.first.route_thunk_pattern"},
        {"final_protected_fields.second.roster_alias_mismatch","final_protected_fields.second.roster_alias_mismatch"},
        {"protected_fields.first.info_count.18446744073709551615","protected_fields.first.info_count"},
        {"protected_fields.second.info[5].pawn","protected_fields.second.info.pawn"},
        {"final_protected_fields.snapshot_mismatch","final_protected_fields.snapshot_mismatch"}};
    for(auto pair:stages){
        assert(SceneStage(pair.first)==pair.second);
        auto raw=state;raw["scene_failure_stage"]=pair.first;raw["sample"]["scene_failure_stage"]=pair.first;
        const auto safe=RuntimeStatus(raw);
        assert(safe["scene_failure_stage"]==pair.second&&safe["sample"]["scene_failure_stage"]==pair.second);
    }
    for(const auto* stage:{"secret","protected_fields.secret","protected_fields.first.info_count.secret",
        "protected_fields.first.info[-1].pawn","protected_fields.first.info[3].pawn.secret",
        "protected_fields.second.info_count.","protected_fields.second.info[3].", "protected_fields.first.route_owner_read.secret"})
        assert(SceneStage(stage).empty());
    assert(SceneStage(std::string(200,'x')).empty());
    auto features=udp_state;
    features["aim"]={{"enabled",true},{"effective",true},{"profile_enabled",true},{"gyro_ready",true},
        {"paused",false},{"triggered",true},{"trigger","fire"},{"part","head"},{"priority","distance"},
        {"weapon_profile","sidearm"},{"target",12345678901234ULL},{"gyro_packets",2},{"gyro_write_failures",1},
        {"max_frame_age_ms",150},{"cover_check",true},{"cover_ready",true},{"smoke_check",true},{"smoke_ready",true},
        {"error","secret"},{"gyro_x",1.5},{"gyro_y",-0.5}};
    features["tracking"]={{"enabled",true},{"supported",true},{"active",true},{"target",23456789012345ULL},
        {"watch_address",34567890123456ULL},{"message","secret"},{"hits",5},{"publish_expired",2},
        {"record_stage","component"},{"last_record_failure","component"},{"record_failure_streak",1},
        {"direction_updates_avoided",12},
        {"runtime_gate","publish-expired"},{"selection_counts",{{"frame-stale",3},{"secret",99}}},
        {"selection",{{"gate","target-filtered"},{"cover_ready",true},{"point_name","left-hand"},
            {"fire_component_ready",true},{"ballistic_direction_ready",false},
            {"eligible_targets",3},{"secret","secret"}}}};
    auto safe_features=RuntimeStatus(features);
    const auto dumped=safe_features.dump();
    assert(dumped.find("secret")==std::string::npos&&dumped.find("12345678901234")==std::string::npos);
    assert(dumped.find("23456789012345")==std::string::npos&&dumped.find("34567890123456")==std::string::npos);
    assert(safe_features["aim"]["has_target"]==true&&safe_features["tracking"]["has_target"]==true);
    assert(safe_features["aim"]["gyro_x"]==1.5&&safe_features["aim"]["gyro_y"]==-0.5);
    assert(safe_features["tracking"]["selection"]["gate"]=="target-filtered");
    assert(safe_features["tracking"]["record_stage"]=="component"&&safe_features["tracking"]["record_failure_streak"]==1);
    assert(safe_features["tracking"]["direction_updates_avoided"]==12);
    assert(safe_features["tracking"]["selection"]["fire_component_ready"]==true&&
        safe_features["tracking"]["selection"]["ballistic_direction_ready"]==false);
    assert(safe_features["tracking"]["selection_counts"].size()==1&&safe_features["tracking"]["publish_expired"]==2);
    const auto aim_code=[&](const Json& s){return AimAssessment(Capture(s,1001,alive))["code"];};
    assert(aim_code(features)=="A50");
    assert(AimAssessment(Capture(features,3501,alive))["code"]=="A00");
    auto missing=features;missing.erase("aim");assert(aim_code(missing)=="A01");
    assert(RuntimeStatus(missing)["aim"].empty());
    const std::tuple<const char*,bool,const char*> reasons[]={
        {"enabled",false,"A10"},{"paused",true,"A11"},{"gyro_ready",false,"A12"},{"profile_enabled",false,"A13"},
        {"effective",false,"A14"},{"triggered",false,"A30"},{"cover_ready",false,"A31"},{"smoke_ready",false,"A32"}};
    for(auto [field,value,code]:reasons){auto changed=features;changed["aim"][field]=value;assert(aim_code(changed)==code);}
    auto changed=features;changed["frame_valid"]=false;assert(aim_code(changed)=="A20");
    changed=features;changed["frame_age_ms"]=151;assert(aim_code(changed)=="A21");
    changed=features;changed["aim"]["target"]=0;assert(aim_code(changed)=="A40");
    for(const Json& bad:{Json(-1),Json(true),Json(1.5),Json("secret"),Json::object()}){
        auto invalid=features;invalid["aim"]["target"]=bad;invalid["tracking"]["target"]=bad;
        invalid["tracking"]["selection_counts"]["frame-stale"]=bad;invalid["aim"]["gyro_packets"]=bad;
        const auto safe=RuntimeStatus(invalid);
        assert(!safe["aim"].contains("has_target")&&!safe["tracking"].contains("has_target"));
        assert(!safe["aim"].contains("gyro_packets")&&!safe["tracking"].contains("selection_counts"));
    }
    changed=features;changed["aim"]["enabled"]=1;changed["aim"]["gyro_y"]=std::numeric_limits<double>::infinity();
    changed["tracking"]["selection"]["gate"]="secret";changed["tracking"]["runtime_gate"]="secret";
    changed["tracking"]["selection"]["point_name"]="secret";
    changed["tracking"]["record_stage"]="secret";changed["tracking"]["last_record_failure"]="secret";
    const auto invalid=RuntimeStatus(changed);assert(!invalid["aim"].contains("enabled")&&!invalid["aim"].contains("gyro_y"));
    assert(invalid.dump().find("secret")==std::string::npos);
    auto drawing=features;drawing["boxes"]=2;drawing["game_pid"]=100;drawing["game_starttime_ticks"]=20;
    auto stopped=drawing;stopped["boxes"]=0;
    const auto a=Capture(drawing,1001,alive),b=Capture(stopped,1001,alive),stale=Capture(stopped,3501,alive);
    assert(Transitions(nullptr,a).empty()&&Transitions(a,a).empty());
    assert(Transitions(a,b)==Json::array({"drawing-output-lost"}));
    assert(Transitions(b,a)==Json::array({"drawing-output-resumed"}));
    assert(Transitions(a,stale)==Json::array({"status-unavailable"}));
    assert(Transitions(stale,a)==Json::array({"status-resumed"}));
    stopped["game_starttime_ticks"]=21;
    assert(Transitions(a,Capture(stopped,1001,alive))==Json::array({"game-identity-changed"}));
    auto new_overlay=a;new_overlay["status"]["overlay_pid"]=43;
    assert(Transitions(a,new_overlay)==Json::array({"overlay-process-changed"}));
    std::puts("runtime_diagnostics_tests: freshness, typed recursive allowlist and malformed input passed");
}
