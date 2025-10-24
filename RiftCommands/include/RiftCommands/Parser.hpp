#pragma once
#include "Protocol.hpp"
#include <string>
namespace riftcmd {
    bool parseTextLine(const std::string& line, Command& out); // tolerant --posx/--posy/--posz etc.
}
