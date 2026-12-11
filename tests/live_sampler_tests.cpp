#include "../src/live_sampler.hpp"
#include "cfm/ballistic.hpp"
#include "cfm/smoke.hpp"
#include <cassert>

namespace {
using U=std::uint64_t;
struct Snapshot {
    cfm::Frame frame;
    cfm::LiveSampler::Stats stats;
    std::string error;
    bool ready=false;
};
Snapshot Sample(cfm::LiveSampler& sampler,U at_least){
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    do{
        Snapshot s;s.ready=sampler.snapshot(s.frame,s.error,s.stats);
        if(s.stats.attempts>=at_least)return s;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }while(std::chrono::steady_clock::now()<deadline);
    assert(false&&"sampler did not publish within three seconds");return {};
}
void HasAuxiliary(const Snapshot& s,bool smoke,bool ballistic){
    assert(s.ready&&s.frame.valid&&s.error.empty());
    assert(s.frame.smoke.has_value()==smoke);
    assert(s.frame.ballistic.has_value()==ballistic);
    if(smoke)assert(cfm::SmokeReady(s.frame,s.frame.timestamp_ms,150));
    if(ballistic)assert(cfm::FireComponentReady(s.frame,s.frame.timestamp_ms));
}
}

int main(){
    std::atomic<bool> fail_smoke{false},fail_ballistic{false};
    cfm::SceneProvider provider;
    provider.scene=[](cfm::Frame& f){
        f={};f.world_id=1;f.game_id=2;f.local_pawn_id=0x600000;f.local_weapon_id=0x700000;
        f.weapon_type=cfm::WeaponType::Main;return true;
    };
    provider.position=[](U,cfm::Vec3&){return false;};
    provider.smoke=[&](const cfm::Frame& f,cfm::SmokeSnapshot& out){
        out={f.world_id,f.game_id,f.timestamp_ms,{}};return !fail_smoke.load();
    };
    provider.ballistic=[&](const cfm::Frame& f,cfm::BallisticSnapshot& out){
        out={f.world_id,f.game_id,f.timestamp_ms,f.local_pawn_id,f.local_weapon_id,0x800000,{0,0,-1},{}};
        return !fail_ballistic.load();
    };
    provider.ballistic_stage=[&]{return fail_ballistic.load()?"component-owner":"ready";};
    cfm::GameReader reader({},provider);
    cfm::LiveSampler sampler;
    const auto start=[&]{sampler.start(reader,1000,1000,165,false,cfm::FactionSelection::Defender,{});};
    start();auto s=Sample(sampler,2);HasAuxiliary(s,false,false);
    assert(s.stats.ballistic_requested_samples==0&&s.stats.smoke_requested_samples==0);
    sampler.auxiliary(true,true);s=Sample(sampler,s.stats.attempts+2);HasAuxiliary(s,true,true);
    const auto before=s.stats;
    for(int i=0;i<20;++i){
        // The worker is deliberately allowed to complete before the final
        // UI request is republished. These earlier UI updates must not clear it.
        sampler.draw_all_actors(false);sampler.draw_faction(cfm::FactionSelection::Defender);
        sampler.resize(1000,1000);sampler.set_frame_rate(i%2?165:240);
        s=Sample(sampler,s.stats.attempts+2);HasAuxiliary(s,true,true);
        sampler.auxiliary(true,true);
    }
    const auto count=s.stats.attempts-before.attempts;
    assert(s.stats.ballistic_stages.back()-before.ballistic_stages.back()==count);
    assert(s.stats.ballistic_requested_samples-before.ballistic_requested_samples==count);
    assert(s.stats.ballistic_collected_samples-before.ballistic_collected_samples==count);
    assert(s.stats.smoke_requested_samples-before.smoke_requested_samples==count);
    assert(s.stats.smoke_collected_samples-before.smoke_collected_samples==count);

    // Tracking still requests its component with smoke disabled. Smoke-only
    // consumers and closing the menu/feature must likewise receive exact flags.
    for(const auto& flags:{std::pair<bool,bool>{false,true},{true,false},{false,false},{true,true}}){
        sampler.auxiliary(flags.first,flags.second);
        s=Sample(sampler,s.stats.attempts+2);HasAuxiliary(s,flags.first,flags.second);
        const auto baseline=s.stats;
        s=Sample(sampler,s.stats.attempts+3);HasAuxiliary(s,flags.first,flags.second);
        const auto reads=s.stats.attempts-baseline.attempts;
        assert(s.stats.smoke_requested_samples-baseline.smoke_requested_samples==(flags.first?reads:0));
        assert(s.stats.ballistic_requested_samples-baseline.ballistic_requested_samples==(flags.second?reads:0));
    }

    // A real failed provider must stay absent, rather than borrowing the last
    // successful smoke/weapon snapshot. Requests and successful reads differ.
    fail_smoke=true;fail_ballistic=true;
    s=Sample(sampler,s.stats.attempts+2);HasAuxiliary(s,false,false);
    const auto failed=s.stats;
    s=Sample(sampler,s.stats.attempts+3);HasAuxiliary(s,false,false);
    assert(s.stats.ballistic_requested_samples>failed.ballistic_requested_samples);
    assert(s.stats.smoke_requested_samples>failed.smoke_requested_samples);
    assert(s.stats.ballistic_collected_samples==failed.ballistic_collected_samples);
    assert(s.stats.smoke_collected_samples==failed.smoke_collected_samples);
    const auto owner_stage=std::find_if(cfm::kBallisticReadStages.begin(),cfm::kBallisticReadStages.end(),
        [](const char* stage){return !std::strcmp(stage,"component-owner");})-cfm::kBallisticReadStages.begin();
    assert(s.stats.ballistic_stages[owner_stage]>failed.ballistic_stages[owner_stage]);
    fail_smoke=false;fail_ballistic=false;
    s=Sample(sampler,s.stats.attempts+2);HasAuxiliary(s,true,true);

    // Deterministic reproduction of the old reset-then-enable interleaving:
    // sampling in the gap really does publish a frame with no auxiliaries.
    sampler.auxiliary(false,false);
    s=Sample(sampler,s.stats.attempts+2);HasAuxiliary(s,false,false);
    sampler.auxiliary(true,true);
    s=Sample(sampler,s.stats.attempts+2);HasAuxiliary(s,true,true);

    // A concurrent mode switch is one publication. The worker must observe
    // one complete request, not the two booleans from different UI states.
    sampler.auxiliary(true,false);s=Sample(sampler,s.stats.attempts+2);
    std::atomic<bool> done{false};
    std::thread switches([&]{
        bool smoke=false;
        while(!done.load()){
            sampler.auxiliary(smoke,!smoke);smoke=!smoke;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });
    for(int i=0;i<20;++i){
        s=Sample(sampler,s.stats.attempts+1);
        assert(s.ready&&s.frame.smoke.has_value()!=s.frame.ballistic.has_value());
    }
    done=true;switches.join();
    sampler.stop();Snapshot stopped;stopped.ready=sampler.snapshot(stopped.frame,stopped.error,stopped.stats);
    assert(!stopped.ready&&stopped.stats.attempts==0);
    start();s=Sample(sampler,2);HasAuxiliary(s,false,false);
    assert(s.stats.ballistic_requested_samples==0&&s.stats.smoke_requested_samples==0);
    sampler.stop();
}
