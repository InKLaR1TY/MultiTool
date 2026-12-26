#pragma once

#include "formats/xml.h"

#include <string>

namespace mt::documents {

struct Formula {
    std::string mathml;
    std::string text;
};

Formula readOfficeMath(const formats::XmlNode& node, bool display);

}
