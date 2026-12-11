#include "cfm/focus.hpp"
#include <charconv>
#include <map>
#include <sstream>
namespace cfm {
bool GameForegroundReport(const std::string& report){
    struct Display {int focuses=0;bool game=false,awake=false,asleep=false;};
    std::map<int,Display> displays;
    bool awake=false,unlocked=false,have_top=false;
    int current=-1,top=-1;
    const auto display_id=[](const std::string& line,std::size_t offset,int& id){
        const auto* begin=line.data()+offset;const auto* end=line.data()+line.size();
        const auto result=std::from_chars(begin,end,id);
        return result.ec==std::errc{}&&id>=0&&
            (result.ptr==end||*result.ptr==' '||*result.ptr=='\t');
    };
    std::istringstream input(report);std::string line;
    while(std::getline(input,line)){
        const auto first=line.find_first_not_of(" \t\r");if(first==std::string::npos)continue;line.erase(0,first);
        line.erase(line.find_last_not_of(" \t\r")+1);
        if(line.rfind("WINDOW MANAGER ",0)==0)current=-1;
        if(line.rfind("Display: mDisplayId=",0)==0){
            if(!display_id(line,sizeof("Display: mDisplayId=")-1,current))return false;
        }
        if(line.rfind("mTopFocusedDisplayId=",0)==0){
            int id=-1;if(!display_id(line,sizeof("mTopFocusedDisplayId=")-1,id)||(have_top&&id!=top))return false;
            top=id;have_top=true;
        }
        if(line.rfind("mCurrentFocus=",0)==0){
            auto& display=displays[current];++display.focuses;
            display.game=line.rfind("mCurrentFocus=Window{",0)==0&&
                line.find(" com.tencent.tmgp.cf/")!=std::string::npos;
        }
        if(line=="showing=true"||
           (line.find("interactiveState=")!=std::string::npos&&line.find("interactiveState=INTERACTIVE_STATE_AWAKE")==std::string::npos))return false;
        if(line=="showing=false")unlocked=true;
        if(line.find("interactiveState=INTERACTIVE_STATE_AWAKE")!=std::string::npos)awake=true;
        if(line.find("mAwake=false")!=std::string::npos){
            if(current<0)return false;displays[current].asleep=true;
        }
        if(line.find("mAwake=true")!=std::string::npos){
            if(current<0)awake=true;else displays[current].awake=true;
        }
    }
    // WindowManager reports one focus per display, including inactive virtual
    // displays with null focus. Only the explicitly focused display controls
    // input; never accept a game merely present on a background display.
    auto selected=displays.end();
    if(have_top)selected=displays.find(top);
    if(selected==displays.end()&&displays.size()==1&&(!have_top||displays.begin()->first==-1))
        selected=displays.begin();
    if(selected==displays.end())return false;
    const auto& display=selected->second;
    return display.focuses==1&&display.game&&!display.asleep&&
        (awake||display.awake)&&unlocked;
}
}
