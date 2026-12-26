#pragma once

#include "slides.h"

#include "formats/xml.h"
#include "formats/zip.h"

#include <functional>
#include <map>

namespace mt::documents::slides {

using formats::XmlNode;

struct Failure { Error error; };

std::string_view attribute(const XmlNode* node, std::string_view name);
const XmlNode* sub(const XmlNode* node, std::string_view name);
bool element(const XmlNode& node, std::string_view name);
std::optional<double> number(std::string_view text);
std::optional<double> lengthPt(std::string_view text);
std::optional<std::uint32_t> hexColor(std::string_view text);
std::uint32_t luminance(std::uint32_t color, double mod, double off);
std::uint32_t mix(std::uint32_t color, std::uint32_t target, double amount);
std::string resolvePath(std::string_view folder, std::string_view target);
std::string folderOf(std::string_view path);
bool safeLink(std::string_view address);
std::string toLower(std::string_view text);
std::string utf8(char32_t code);
std::string numberText(int value, std::string_view scheme);
bool hasText(const std::vector<SlideParagraph>& paragraphs);
std::string plain(const std::vector<SlideParagraph>& paragraphs);

class Package {
public:
    Package(formats::ZipReader archive, const SlideOptions& options, Presentation& presentation)
        : archive_(std::move(archive)), options_(options), presentation_(presentation) {}

    void checkStop() const;
    bool has(std::string_view path) const { return archive_.find(path) != nullptr; }
    XmlNode xml(std::string_view path);
    std::optional<std::size_t> picture(const std::string& path);
    bool countShape();
    bool countRun();
    void checkDepth(std::size_t depth) const;
    const SlideOptions& options() const { return options_; }
    Presentation& presentation() { return presentation_; }

private:
    formats::ZipReader archive_;
    const SlideOptions& options_;
    Presentation& presentation_;
    std::map<std::string, std::size_t, std::less<>> pictures_;
    std::uint64_t pictureBytes_ = 0;
    std::size_t shapes_ = 0, runs_ = 0;
};

Result<Presentation> openAndRead(const std::filesystem::path& path, const SlideOptions& options,
    const std::function<void(Package&)>& work);
void pptxPresentation(Package& package);
void odpPresentation(Package& package);

}
