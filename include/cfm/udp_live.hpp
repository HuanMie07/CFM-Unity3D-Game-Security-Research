#pragma once
#include "cfm/reader.hpp"
#include "cfm/process_identity.hpp"
#include "cfm/udp_coordinates.hpp"
#include <atomic>
#include <memory>
#include <string>

namespace cfm::udp {
// UDP capture and scene sampling run independently.  A short bounded grace
// period prevents one delayed receive/read cycle from turning a valid actor
// set into a one-frame zero-person flash.  The grace is never allowed to
// cross a world/game/session epoch; callers still clear the store on those
// boundaries.
inline constexpr std::uint64_t kLiveCoordinateGraceMs = kMovingVisualGraceMs;
inline constexpr std::uint64_t kCapturePacketMaxAgeMs = 300;
inline constexpr std::uint64_t kSessionTransitionGraceMs = 750;
struct Session {
    std::uint64_t online=0,handler=0,client=0,socket=0,array=0,local_id=0;
    std::uint32_t room=0;std::uint16_t server_port=0;
    Key key{};
    ~Session(){Wipe(key.data(),key.size());}
    bool operator==(const Session&)const;
};
enum class State { Waiting, Ready, ProcessLost, LayoutMismatch, SessionUnavailable,
                   FlowUnavailable, CaptureUnavailable, NoCoordinates };
const char* StateName(State);
enum class SessionStage : std::uint8_t {
    NotChecked, LayoutRead, LayoutMismatch, OnlineType, StaticFields, OnlineInstance,
    Handler, Client, ConnectionRead, Disconnected, ClientRoom, LocalId, Port,
    Socket, Room, RoomMismatch, RunningRead, Stopped, EncryptionRead,
    EncryptionDisabled, KeyArray, KeyLength, KeyRead, EmptyKey, Changed, Ready, Count
};
inline const char* SessionStageName(SessionStage stage){
    static constexpr const char* names[]={"not-checked","layout-read","layout-mismatch","online-type",
        "static-fields","online-instance","handler","client","connection-read","disconnected",
        "client-room","local-id","server-port","socket","room-read","room-mismatch","running-read",
        "socket-stopped","encryption-read","encryption-disabled","key-array","key-length","key-read",
        "key-empty","session-changed","ready"};
    static_assert(sizeof(names)/sizeof(*names)==static_cast<unsigned>(SessionStage::Count));
    const auto i=static_cast<unsigned>(stage);return i<static_cast<unsigned>(SessionStage::Count)?names[i]:"unknown";
}
struct SessionReadStatus { SessionStage stage=SessionStage::NotChecked; unsigned pass=0; };
bool ReadSession(const MemoryRead&,std::uint64_t base,Session&,State&,SessionReadStatus* = nullptr);
struct Statistics {
    State state=State::Waiting;
    std::uint64_t epoch=0,datagrams=0,decoded=0,position_records=0,accepted_records=0;
    std::uint64_t errors=0,stale_packets=0,last_position_ms=0;
    int system_error=0;
    SessionStage session_stage=SessionStage::NotChecked;
    unsigned session_pass=0;
    std::uint64_t session_failures=0;
    // No session material, addresses, payloads or account fields.
};
// All operations except Stats() belong to one sampling thread. No game/input
// writes, packet replay, packet log, tcpdump dependency or installed component.
class CoordinateSource {
public:
    virtual ~CoordinateSource()=default;
    virtual bool Begin(std::uint64_t world,std::uint64_t game)=0;
    virtual std::optional<Sample> Lookup(std::uint32_t id)const=0;
    virtual bool IsRemoved(std::uint32_t)const { return false; }
    // Render compensation is deliberately separate from the reader's target
    // freshness policy.  Implementations that do not support history may
    // keep the default no-op behavior.
    virtual void SetRenderDelayMs(std::uint64_t) {}
    virtual bool End()=0;
    virtual void Reset()=0;
};
class LiveSource final:public CoordinateSource {
public:
    LiveSource(MemoryRead,std::uint64_t base,std::shared_ptr<ProcessIdentityGate>);
    ~LiveSource() override;
    LiveSource(const LiveSource&)=delete;LiveSource& operator=(const LiveSource&)=delete;
    bool Begin(std::uint64_t world,std::uint64_t game) override;
    std::optional<Sample> Lookup(std::uint32_t id)const override;
    bool IsRemoved(std::uint32_t id)const override;
    void SetRenderDelayMs(std::uint64_t delay_ms) override;
    bool End() override;
    void Reset() override;
    Statistics Stats()const;
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
} // namespace cfm::udp
