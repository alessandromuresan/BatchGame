// Reading the tuning data from disk. Apart from data.cpp, which also runs where there is no
// file system.
#include <fstream>
#include <iterator>

#include "andesite/data.hpp"

namespace andesite {

bg::Error GameData::load(const std::string& directory, GameData* result) {
    std::array<std::string, FileNames.size()> contents;
    Texts texts;
    for (size_t i = 0; i < FileNames.size(); i++) {
        const std::string path = directory + "/" + FileNames[i];
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            bg::logError("data", (path + ": " + bg::errorText(bg::Error::NotFound)).c_str());
            return bg::Error::NotFound;
        }
        contents[i].assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        texts[i] = contents[i];
    }
    return parse(texts, result);
}

} // namespace andesite
