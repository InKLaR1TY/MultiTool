#pragma once

#include "docx_text_detail.h"
#include "formats/xml.h"

namespace mt::documents::docx_text_detail {

struct WordPicture {
    std::optional<Picture> converted;
    std::string extension;
    double widthPt = 0, heightPt = 0;
};

WordPicture wordPicture(const Picture& source, std::stop_token stop);
bool writeMath(formats::XmlWriter& xml, const Inline& formula, std::stop_token stop);

}
