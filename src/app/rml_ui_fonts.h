#pragma once
#include <RmlUi/Core/Core.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <set>

namespace locus::app {
// One manifest-driven fallback chain for all native RmlUi text, including
// metadata, library search and account UI. No language-specific input logic.
inline bool LoadUiFallbackFonts(const std::filesystem::path& directory) {
    std::ifstream manifest(directory/"fallbacks.txt");
    std::set<std::string> loaded;
    std::string name;
    while(std::getline(manifest,name)){
        if(!name.empty()&&name.back()=='\r')name.pop_back();
        const auto file=std::filesystem::u8path(name);
        if(name.empty()||name.size()>128||file.filename()!=file||
            (file.extension()!=".ttf"&&file.extension()!=".otf")||
            loaded.size()>=128||!loaded.insert(name).second||
            !Rml::LoadFontFace((directory/file).u8string(),true))return false;
    }
    return manifest.eof()&&!loaded.empty();
}
}
