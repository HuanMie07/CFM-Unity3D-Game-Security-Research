#include "cfm/focus.hpp"
#include <cassert>
#include <fstream>
#include <cstdio>
#include <string>
int main(int argc,char** argv){
    const std::string focus="  mCurrentFocus=Window{842999e u0 com.tencent.tmgp.cf/com.tencent.tmgp.cf.AFMainActivity}\n";
    const std::string ready="      showing=false\n      interactiveState=INTERACTIVE_STATE_AWAKE\n    mAwake=true mScreenOnEarly=true mScreenOnFully=true\n";
    assert(cfm::GameForegroundReport(focus+ready));assert(!cfm::GameForegroundReport(""));
    assert(!cfm::GameForegroundReport(focus));assert(!cfm::GameForegroundReport(ready));
    assert(!cfm::GameForegroundReport(focus+focus+ready));
    assert(!cfm::GameForegroundReport("mCurrentFocus=null\n"+ready));
    assert(!cfm::GameForegroundReport("mCurrentFocus=Window{x com.tencent.tmgp.cf.fake/Activity}\n"+ready));
    assert(!cfm::GameForegroundReport(focus+ready+"showing=true\n"));
    assert(!cfm::GameForegroundReport(focus+ready+"interactiveState=INTERACTIVE_STATE_ASLEEP\n"));
    assert(!cfm::GameForegroundReport(focus+ready+"mAwake=false\n"));
    assert(!cfm::GameForegroundReport(focus+ready+"interactiveState=UNKNOWN\n"));
    assert(cfm::GameForegroundReport(focus+"showing=false  \r\nmAwake=true\r\n"));
    const std::string main="  Display: mDisplayId=0 (organized)\n";
    const std::string virtual_display="  Display: mDisplayId=3\n";
    const std::string top="WINDOW MANAGER MISC STATE\n  mTopFocusedDisplayId=0\n";
    const std::string multi=ready+virtual_display+"mCurrentFocus=null\nmAwake=false\n"+main+focus+top;
    assert(cfm::GameForegroundReport(multi));
    assert(cfm::GameForegroundReport(ready+main+focus+virtual_display+"mCurrentFocus=null\n"+top));
    assert(cfm::GameForegroundReport(ready+virtual_display+"mCurrentFocus=Window{x other.app/Activity}\n"+main+focus+top));
    assert(!cfm::GameForegroundReport(multi+"mTopFocusedDisplayId=3\n"));
    assert(!cfm::GameForegroundReport(ready+main+focus+virtual_display+"mCurrentFocus=null\nmTopFocusedDisplayId=3\n"));
    assert(!cfm::GameForegroundReport(ready+main+"mCurrentFocus=Window{x other.app/Activity}\n"+virtual_display+focus+top));
    assert(!cfm::GameForegroundReport(ready+main+focus+virtual_display+"mCurrentFocus=null\n"));
    assert(!cfm::GameForegroundReport(ready+main+focus+focus+top));
    assert(!cfm::GameForegroundReport(ready+main+focus+"mAwake=false\n"+top));
    assert(!cfm::GameForegroundReport(multi+"showing=true\n"));
    assert(!cfm::GameForegroundReport(ready+main+focus+"mTopFocusedDisplayId=not-a-number\n"));
    assert(!cfm::GameForegroundReport(ready+main+focus+"mTopFocusedDisplayId=7\n"));
    assert(!cfm::GameForegroundReport(ready+"Display: mDisplayId=3x\n"+focus));
    if(argc==2){std::ifstream file(argv[1]);assert(file);std::string report((std::istreambuf_iterator<char>(file)),{});assert(cfm::GameForegroundReport(report));}
    std::puts("focus_tests: all checks passed");
}
