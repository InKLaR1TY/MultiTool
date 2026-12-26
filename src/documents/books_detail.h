#pragma once

#include "books.h"

#include "formats/zip.h"
#include "formats/xml.h"

#include <exception>
#include <map>

namespace mt::documents::books {

inline constexpr std::size_t maxDepth = 64;
inline constexpr std::size_t maxNodes = 250000;
inline constexpr std::size_t maxEntries = 8192;
inline constexpr std::size_t maxChapters = 2048;
inline constexpr std::size_t maxPictures = 2048;
inline constexpr std::size_t maxAddress = 4096;
inline constexpr std::uint64_t maxMarkup = std::uint64_t{128} << 20;
inline constexpr std::uint64_t maxChapter = std::uint64_t{16} << 20;
inline constexpr std::uint64_t maxArchive = std::uint64_t{2} << 30;
inline constexpr std::uint64_t maxPicture = std::uint64_t{128} << 20;
inline constexpr std::uint64_t maxPictureTotal = std::uint64_t{512} << 20;
inline constexpr std::string_view coverMarker = "mt-book-cover";
inline constexpr std::string_view xlink = "http://www.w3.org/1999/xlink";

struct Failure { Error error; };

[[noreturn]] void fail(std::string_view key, std::string_view detail = {});
void checkStop(std::stop_token stop);

template<class T>
T need(Result<T> result, std::string_view key = "error.documents.book_io") {
    if (!result) {
        if (result.cancelled()) throw Failure{result.error()};
        if (result.error().key == "error.formats.too_large" || result.error().key == "error.formats.xml.depth"
            || result.error().key == "error.documents.too_large") fail("error.documents.book_limit", result.error().key);
        fail(key, result.error().key);
    }
    if constexpr (!std::is_void_v<T>) return std::move(*result);
}

template<class F>
auto guarded(F work) -> Result<decltype(work())> {
    try {
        return work();
    } catch (Failure& failure) {
        return std::move(failure.error);
    } catch (const std::bad_alloc&) {
        return Error{"error.documents.book_limit", {}};
    } catch (const std::exception&) {
        return Error{"error.documents.book_io", {}};
    }
}

using formats::XmlNode;
using formats::XmlWriter;

struct Address {
    std::string part;
    std::string id;
    auto operator<=>(const Address&) const = default;
};

bool blank(std::string_view text);
bool word(std::string_view words, std::string_view value);
std::string trim(std::string_view text);
std::string compact(std::string_view text);
int span(std::string_view text);
std::string_view href(const XmlNode& node);
std::string_view attr(const XmlNode& node, std::string_view name);
std::string_view pictureExtension(std::string_view type);
std::string rasterType(formats::ByteView bytes);
std::optional<Address> resolve(std::string_view part, std::string_view address);
bool webLink(std::string_view link);
formats::ZipReader archive(const std::filesystem::path& path, std::string_view invalid, std::stop_token stop);
XmlNode xml(formats::ByteView bytes, std::uint64_t limit, std::stop_token stop, std::string_view invalid);
void addCover(Document& document, std::size_t picture, std::string_view alt = {});
std::optional<std::size_t> cover(const Document& document);
Inline makeInline(Inline::Kind kind, std::string_view text = {});
void addBreak(std::vector<Inline>& content);

class Targets {
public:
    void anchor(std::vector<Inline>& content, const Address& address);
    std::string link(const Address& address);
    void note(const Address& address, std::size_t index);
    void finish(Document& document, std::stop_token stop) const;

private:
    struct Target { std::string id; bool defined = false; bool linked = false; };
    Target& get(const Address& address);
    std::map<Address, Target> targets_;
    std::map<std::string, std::size_t, std::less<>> notes_;
};

class Pictures {
public:
    Pictures(Document& document, const ReadOptions& options) : document_(document), options_(options) {}
    bool permits(std::uint64_t size);
    std::optional<std::size_t> add(std::string name, formats::Bytes bytes);

private:
    Document& document_;
    const ReadOptions& options_;
    std::uint64_t size_ = 0;
};

}
