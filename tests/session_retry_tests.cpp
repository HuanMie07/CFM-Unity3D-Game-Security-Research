#include "cfm/session_retry.hpp"
#include <cassert>
#include <cstdio>

namespace {
void ExitThenLoadingThenSuccess() {
    cfm::SessionRetryPolicy policy;
    policy.Succeeded();
    policy.Lost(10000);
    assert(!policy.Poll(10000));
    assert(!policy.Poll(10999));
    assert(policy.Poll(11000));
    assert(!policy.ShouldBind(0,11000)); // The game has not restarted yet.
    assert(!policy.Poll(11000));
    assert(!policy.Poll(11999));
    assert(policy.Poll(12000));
    assert(policy.ShouldBind(27,12000)); // Process exists, module still loading.
    policy.Failed(27,12000);
    assert(!policy.Poll(12999));
    assert(policy.Poll(13000));
    assert(policy.ShouldBind(27,13000));
    policy.Succeeded();
    // A later loss starts a fresh session, including when Linux reuses a PID.
    policy.Lost(20000);
    assert(!policy.Poll(20999));
    assert(policy.Poll(21000));
    assert(policy.ShouldBind(27,21000));
}

void SamePidBackoff() {
    cfm::SessionRetryPolicy policy;
    assert(policy.Poll(0));
    assert(policy.ShouldBind(40,0));
    policy.Failed(40,0);
    assert(!policy.ShouldBind(40,999));
    assert(policy.Poll(1000)&&policy.ShouldBind(40,1000));
    policy.Failed(40,1000);
    assert(policy.Poll(2000)&&!policy.ShouldBind(40,2000));
    assert(!policy.ShouldBind(40,2999));
    assert(policy.Poll(3000)&&policy.ShouldBind(40,3000));
    policy.Failed(40,3000);
    for(std::uint64_t now=4000;now<8000;now+=1000)
        assert(policy.Poll(now)&&!policy.ShouldBind(40,now));
    assert(!policy.ShouldBind(40,7999));
    assert(policy.Poll(8000)&&policy.ShouldBind(40,8000));
    policy.Failed(40,8000);
    assert(!policy.ShouldBind(40,12999));
    assert(policy.Poll(13000)&&policy.ShouldBind(40,13000));
    policy.Succeeded();
    // Success clears the accumulated delay for the next actual failure.
    policy.Failed(40,13000);
    assert(!policy.ShouldBind(40,13999));
    assert(policy.ShouldBind(40,14000));
}

void NewPidBypassesOldFailure() {
    cfm::SessionRetryPolicy policy;
    policy.Failed(50,1000);
    policy.Failed(50,2000);
    policy.Failed(50,4000);
    assert(!policy.ShouldBind(50,4500));
    assert(policy.ShouldBind(51,4500));
    policy.Failed(51,4500);
    assert(!policy.ShouldBind(51,5499));
    assert(policy.ShouldBind(51,5500)); // New PID starts at the first delay.
    assert(policy.ShouldBind(52,4500));
    assert(!policy.ShouldBind(0,100000));
    assert(!policy.ShouldBind(-1,100000));
    policy.Failed(0,5000); // A missing PID must not erase a real bind failure.
    assert(!policy.ShouldBind(51,5499));
}
} // namespace

int main() {
    ExitThenLoadingThenSuccess();
    SamePidBackoff();
    NewPidBypassesOldFailure();
    std::puts("session_retry_tests: process loss, loading, throttling, capped backoff and new PID passed");
}
