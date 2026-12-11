#include "cfm/ui.hpp"
#include "fonts/zh_Font.h"

namespace cfm {
ImFont* InstallUiFonts(){
    auto& io=ImGui::GetIO();
    ImFontConfig config;
    config.FontDataOwnedByAtlas=false;config.SizePixels=48;config.OversampleH=1;
    ImFont* font=io.Fonts->AddFontFromMemoryTTF(
        (void*)OPPOSans_H,OPPOSans_H_size,0,&config,io.Fonts->GetGlyphRangesChineseFull());
    ImFont* fallback=io.Fonts->AddFontDefault();
    io.FontDefault=font?font:fallback;return io.FontDefault;
}
} // namespace cfm
