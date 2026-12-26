#pragma once

#include "docx_text_detail.h"

#include <map>

namespace mt::documents::docx_text_detail {

class HtmlPictures {
public:
    HtmlPictures(Document& document, const ReadOptions& options, std::filesystem::path folder)
        : document_(document), options_(options), folder_(std::move(folder)) {}

    std::optional<std::size_t> add(std::string_view source);

private:
    std::optional<std::size_t> load(std::string_view source, bool data);
    Document& document_;
    const ReadOptions& options_;
    std::filesystem::path folder_;
    std::uint64_t bytes_ = 0;
    std::map<std::string, std::optional<std::size_t>, std::less<>> paths_;
};

std::string detectedPictureType(formats::ByteView bytes);

}
