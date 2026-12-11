#include "../src/diagnostic_metadata.hpp"
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
using namespace cfm::diagnostics;
int main(){
    const auto parse=[](std::initializer_list<const char*> args,CollectorOptions& options){
        std::vector<const char*> argv(args);return ParseCollectorOptions(static_cast<int>(argv.size()),argv.data(),options);
    };
    CollectorOptions options;assert(parse({"diagnostics"},options)&&options.seconds==20&&!options.help);
    assert(parse({"diagnostics","--help"},options)&&options.help);
    for(const auto* value:{"1","20","180","300"}){
        assert(parse({"diagnostics","--seconds",value},options)&&options.seconds==std::stoul(value)&&!options.help);
    }
    for(const auto* value:{"0","301","-1","+1","1.5",""," 1","1 ","999999999999999999999999","secret"})
        assert(!parse({"diagnostics","--seconds",value},options));
    assert(!parse({"diagnostics","--seconds"},options));
    assert(!parse({"diagnostics","--seconds","20","secret"},options));
    assert(!parse({"diagnostics","secret"},options));
    assert(!parse({"diagnostics","--output","/tmp/report"},options));
    const std::string good="Activity Resolver Table:\n  versionName=not-exported\nPackages:\n"
        "  Package [com.tencent.tmgp.cf] (fixture):\n"
        "    codePath=/secret/path\n    versionCode=580880 minSdk=23 targetSdk=35\n    versionName=1.0.580.880\n"
        "    User 0: installed=true\nHidden system packages:\n"
        "  Package [com.tencent.tmgp.cf] (old):\n    versionName=old\n    versionCode=1\n";
    const auto version=PackageVersion(good);
    assert(version["available"]==true&&version["version_name"]=="1.0.580.880"&&version["version_code"]==580880);
    assert(version.size()==3&&version.dump().find("secret")==std::string::npos);
    for(const auto& value:std::vector<std::string>{"", "versionCode=1\nversionName=1.0\n",std::string(256*1024+1,'x'),
        "Packages:\n  Package [com.tencent.tmgp.cf.other] (x):\n    versionCode=1\n    versionName=1.0\n",
        "Packages:\n  Package [com.tencent.tmgp.cf] (x):\n    versionCode=1\n",
        "Packages:\n  Package [com.tencent.tmgp.cf] (x):\n    versionName=1.0\n",
        "Packages:\n  Package [com.tencent.tmgp.cf] (x):\n    versionCode=1\n    versionCode=2\n    versionName=1.0\n",
        "Packages:\n  Package [com.tencent.tmgp.cf] (x):\n    versionCode=1\n    versionName=1.0\n    versionName=2.0\n"})
        assert(PackageVersion(value)==nlohmann::json({{"available",false}}));
    for(const auto* code:{"0","-1","1x","18446744073709551616"}){
        const auto value="Packages:\n  Package [com.tencent.tmgp.cf] (x):\n    versionCode="+std::string(code)+"\n    versionName=1.0\n";
        assert(PackageVersion(value)["available"]==false);
    }
    for(const auto* name:{"", "name with spaces", "1.0;secret", "1.0\x1b", "../../secret"}){
        const auto value="Packages:\n  Package [com.tencent.tmgp.cf] (x):\n    versionCode=1\n    versionName="+std::string(name)+"\n";
        assert(PackageVersion(value)["available"]==false);
    }
    std::puts("diagnostic_metadata_tests: bounded options and allowlisted target package version passed");
}
