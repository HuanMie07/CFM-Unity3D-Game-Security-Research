#pragma once
#include <cstdint>
#include <memory>
#include <string>
namespace cfm {
bool GameForegroundReport(const std::string&);
// Android implementation: bounded, read-only WindowManager polling, opt-in.
class GameForegroundMonitor {
public:
    GameForegroundMonitor();~GameForegroundMonitor();
    void enable(bool);bool allowed(std::uint64_t now_ms)const;
private:struct State;std::unique_ptr<State> state_;
};
}
