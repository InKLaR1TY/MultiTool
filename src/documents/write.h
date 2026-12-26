#pragma once

#include "document.h"

#include <filesystem>
#include <functional>
#include <stop_token>

namespace mt::documents {

struct PageMarkup {
    std::string html;
    std::vector<Picture> files;
};

PageMarkup styledHtml(const Document& document, bool embedPictures);
std::string semanticHtml(const Document& document, const std::function<std::string(std::size_t)>& pictureAddress);
Result<Picture> browserPicture(const Picture& picture);

}
