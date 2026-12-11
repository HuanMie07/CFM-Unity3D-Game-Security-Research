#pragma once
#include "json.hpp"
#include <charconv>
#include <cstdint>
#include <string_view>

namespace cfm::diagnostics {
struct CollectorOptions { unsigned seconds=20;bool help=false; };
inline bool Decimal(std::string_view text,std::uint64_t& value){
    value=0;
    if(text.empty()||text.size()>20||text.find_first_not_of("0123456789")!=std::string_view::npos)return false;
    const auto parsed=std::from_chars(text.data(),text.data()+text.size(),value);
    return parsed.ec==std::errc{}&&parsed.ptr==text.data()+text.size();
}
inline bool ParseCollectorOptions(int argc,const char* const* argv,CollectorOptions& out){
    out={};
    if(argc==1)return true;
    if(argc==2&&std::string_view(argv[1])=="--help"){out.help=true;return true;}
    std::uint64_t seconds=0;
    if(argc!=3||std::string_view(argv[1])!="--seconds"||!Decimal(argv[2],seconds)||seconds<1||seconds>300)return false;
    out.seconds=static_cast<unsigned>(seconds);return true;
}
inline std::string_view Trim(std::string_view text){
    const auto first=text.find_first_not_of(" \t\r");if(first==text.npos)return {};
    text.remove_prefix(first);text.remove_suffix(text.size()-text.find_last_not_of(" \t\r")-1);return text;
}
// Only the installed target package's version fields leave this parser.
// No general package listing, paths, account identifiers or dumpsys text.
inline nlohmann::json PackageVersion(std::string_view text){
    using Json=nlohmann::json;
    const Json unavailable={{"available",false}};
    if(text.size()>256*1024)return unavailable;
    bool packages=false,in_package=false,found=false;
    Json result=unavailable;
    while(!text.empty()){
        const auto end=text.find('\n');auto line=Trim(text.substr(0,end));
        if(end==text.npos)text={};else text.remove_prefix(end+1);
        if(line=="Packages:"){packages=true;in_package=false;continue;}
        if(!packages)continue;
        if(line.substr(0,9)=="Package ["){
            constexpr std::string_view marker="Package [com.tencent.tmgp.cf]";
            const auto tail=line.size()>marker.size()?line[marker.size()]:'\0';
            in_package=line.substr(0,marker.size())==marker&&(tail==' '||tail=='('||tail==':');
            if(in_package){if(found)return unavailable;found=true;}
            continue;
        }
        if(!in_package)continue;
        // Stop at another top-level section, including hidden/old versions.
        if(!line.empty()&&line.back()==':'&&line.find('=')==line.npos){in_package=false;packages=false;continue;}
        if(line.substr(0,12)=="versionName="){
            const auto name=line.substr(12);
            if(name.empty()||name.size()>128||name.find_first_not_of(
                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._+-")!=name.npos)return unavailable;
            if(result.contains("version_name"))return unavailable;
            result["version_name"]=std::string(name);
        }else if(line.substr(0,12)=="versionCode="){
            auto code=line.substr(12);code=code.substr(0,code.find_first_of(" \t"));std::uint64_t number=0;
            if(!Decimal(code,number)||!number||result.contains("version_code"))return unavailable;
            result["version_code"]=number;
        }
    }
    if(!result.contains("version_name")||!result.contains("version_code"))return unavailable;
    result["available"]=true;return result;
}
} // namespace cfm::diagnostics
