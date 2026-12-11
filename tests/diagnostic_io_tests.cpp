#include "../src/diagnostic_io.hpp"
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
using namespace cfm::diagnostics;
int main(){
    char pattern[]="/tmp/cfm-diagnostic-io-XXXXXX";
    const char* directory=::mkdtemp(pattern);assert(directory);
    const std::string root=directory,file=root+"/status.json";
    auto put=[&](const std::string& text){std::ofstream out(file);out<<text;};
    auto result=ReadStatusFile(file);assert(result.value.is_null()&&result.system_error==ENOENT);
    put("{\"schema\":1}");result=ReadStatusFile(file);
    assert(result.value["schema"]==1&&std::string(result.result)=="ok");
    assert(::symlink(file.c_str(),(root+"/link").c_str())==0);
    result=ReadStatusFile(root+"/link");assert(result.value.is_null()&&result.system_error!=0);
    assert(::mkfifo((root+"/fifo").c_str(),0600)==0);
    assert(std::string(ReadStatusFile(root+"/fifo").result)=="invalid_file");
    assert(std::string(ReadStatusFile(root).result)=="invalid_file");
    put(std::string(256*1024+1,' '));assert(std::string(ReadStatusFile(file).result)=="invalid_file");
    for(const auto& text:{std::string("[]"),std::string("{broken"),std::string("null"),
        std::string(33,'[')+std::string(33,']')}){
        put(text);assert(std::string(ReadStatusFile(file).result)=="invalid_json");
    }
    // Delimiters and escaped quotes inside text do not count as JSON nesting.
    const nlohmann::json tricky={{"text","[[[ \\\" ]]]"}};
    put(tricky.dump());assert(ReadStatusFile(file).value==tricky);
    int error=-1;assert(WriteDiagnosticFile(file,tricky,error)&&!error);
    assert(ReadStatusFile(file).value==tricky);
    // A destination symlink is replaced, never followed to its target.
    assert(WriteDiagnosticFile(root+"/link",nlohmann::json{{"new",2}},error));
    assert(ReadStatusFile(file).value==tricky);
    assert(ReadStatusFile(root+"/link").value["new"]==2);
    assert(!WriteDiagnosticFile(root+"/missing/path",tricky,error)&&error!=0);
    std::filesystem::remove_all(root);
    std::puts("diagnostic_io_tests: bounded JSON, nofollow, FIFO, atomic output and errors passed");
}
