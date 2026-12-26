#pragma once

#include "sheets.h"
#include "formats/xml.h"
#include "formats/zip.h"

#include <algorithm>
#include <charconv>
#include <map>
#include <set>

namespace mt::sheets::detail {

using namespace std::string_view_literals;
using namespace formats;

inline constexpr std::uint64_t maxFile = std::uint64_t{1} << 30;
inline constexpr std::uint64_t maxPart = std::uint64_t{768} << 20;
inline constexpr std::uint64_t maxPackage = std::uint64_t{2} << 30;
inline constexpr std::size_t maxCellBytes = std::size_t{16} << 20;
inline constexpr std::size_t maxDepth = 128;
inline constexpr std::uint64_t maxZipEntries = 50000;
inline constexpr auto syntax = "error.sheets.syntax"sv;
inline constexpr auto limit = "error.sheets.limit"sv;
inline constexpr auto invalid = "error.sheets.invalid"sv;
inline constexpr auto io = "error.sheets.io"sv;

struct Failure { std::string_view key; };

[[noreturn]] inline void fail(std::string_view key = syntax) { throw Failure{key}; }

struct Work {
    const Options& options;
    std::vector<data::Notice> notices;
    std::size_t cells = 0;
    std::size_t rows = 0;
    std::size_t bytes = 0;
    std::uint64_t package = 0;

    void check() const {
        if (options.stop.stop_requested()) fail("error.sheets.cancelled");
    }

    void tick(std::string_view stage, std::uint64_t done, std::optional<std::uint64_t> total = {}) const {
        check();
        if (options.progress) options.progress({stage, done, total});
        check();
    }

    void notice(std::string_view key) {
        if (std::none_of(notices.begin(), notices.end(), [key](const auto& n) { return n.key == key; })) {
            notices.push_back({key, {}});
        }
    }

    void charge(std::size_t& used, std::size_t count, std::size_t maximum) {
        check();
        if (count > maximum - used) fail(limit);
        used += count;
    }

    void text(std::size_t size) {
        if (size > maxCellBytes) fail(limit);
        charge(bytes, size, maxTextBytes);
    }
};

template<class T, class F>
sheets::Result<T> guard(const Options& options, F&& run) noexcept {
    try {
        Work work{options, {}};
        work.check();
        T value = run(work);
        return {std::move(value), {}, std::move(work.notices)};
    } catch (const Failure& error) {
        return {{}, error.key, {}};
    } catch (...) {
        return {{}, "error.sheets.resource", {}};
    }
}

inline void require(const Status& status, std::string_view key = syntax) {
    if (status) return;
    if (status.cancelled()) fail("error.sheets.cancelled");
    if (status.error().key.find("limit") != std::string::npos) fail(limit);
    fail(key);
}

template<class T>
T take(formats::Result<T> result, std::string_view key = syntax) {
    if (result) return std::move(*result);
    require(Status(result.error()), key);
    fail(key);
}

inline std::string_view attr(const XmlReader& xml, std::string_view name, std::string_view ns = {}) {
    return xml.attribute(name, ns).value_or(""sv);
}

inline XmlEvent next(XmlReader& xml) { return take(xml.next()); }

inline void root(XmlReader& xml, std::string_view name, std::string_view ns) {
    for (;;) {
        const auto event = next(xml);
        if (event == XmlEvent::EndDocument) fail();
        if (event != XmlEvent::StartElement) continue;
        if (xml.localName() != name || xml.namespaceUri() != ns) fail();
        return;
    }
}

template<class F>
void children(XmlReader& xml, F&& visit) {
    for (;;) {
        const auto event = next(xml);
        if (event == XmlEvent::EndElement) return;
        if (event == XmlEvent::EndDocument) fail();
        if (event == XmlEvent::StartElement && !visit(xml.localName(), xml.namespaceUri())) require(xml.skipElement());
    }
}

inline XmlOptions xmlOptions(Work& work) {
    return {.encoding = {}, .maxDepth = maxDepth, .maxTokenBytes = maxCellBytes * 8,
            .textChunkBytes = 65536, .stop = work.options.stop};
}

inline std::size_t ordinal(std::string_view text, std::size_t fallback, std::size_t ceiling) {
    if (text.empty()) return fallback;
    std::size_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error == std::errc::result_out_of_range || value > ceiling) fail(limit);
    if (error != std::errc{} || end != text.data() + text.size() || value == 0) fail();
    return value;
}

inline void append(std::string& target, std::string_view text) {
    if (text.size() > maxCellBytes - target.size()) fail(limit);
    target.append(text);
}

void grow(Sheet& sheet, std::size_t rows, Work& work);
void setCell(Sheet& sheet, Address address, std::string value, Work& work, bool numeric = false);
void nameSheet(Workbook& book, Sheet sheet, Work& work);
std::size_t width(const Sheet& sheet);
void validate(const Workbook& book, Work& work);
void validateSheet(const Sheet& sheet, Work& work);
void validateMerges(const Sheet& sheet, Work& work);
bool safeNumber(std::string_view text);
bool isNumber(const Sheet& sheet, Address address, std::string_view text);
std::optional<double> number(std::string_view text);
std::string displayNumber(std::string_view text, std::string_view format, bool date1904, Work& work);
std::string_view standardFormat(unsigned id);
std::string ooxmlText(std::string_view text);
std::string decodeOoxml(std::string_view text);
std::string readText(XmlReader& xml);
std::string readRichText(XmlReader& xml, std::string_view ns);
void addPart(ZipWriter& archive, std::string_view name, std::string_view bytes, Work& work,
             ZipMethod method = ZipMethod::Deflate);

template<class F>
void xmlPart(ZipWriter& archive, std::string_view name, Work& work, F&& write) {
    MemorySink sink(maxPart);
    XmlWriter xml(sink);
    write(xml);
    require(xml.finish(), io);
    if (xml.replacedCharacters()) fail("error.sheets.encoding");
    addPart(archive, name, asText(sink.bytes()), work);
}

class Package {
public:
    Package(const std::filesystem::path& source, Work& work);
    bool has(std::string_view part) const { return zip_.find(part) != nullptr; }

    template<class F>
    void xml(std::string_view name, F&& read) {
        auto stream = open(name);
        XmlReader reader(*stream, xmlOptions(work_));
        read(reader);
        while (next(reader) != XmlEvent::EndDocument) {}
    }

private:
    static ZipReader openZip(const std::filesystem::path& source);
    std::unique_ptr<ByteSource> open(std::string_view name);

    Work& work_;
    ZipReader zip_;
};

class Spans {
public:
    explicit Spans(const std::vector<Merge>& merges);
    void row(std::size_t index);
    const std::map<std::size_t, const Merge*>& active() const { return active_; }

private:
    std::vector<const Merge*> pending_;
    std::multimap<std::size_t, std::size_t> ends_;
    std::map<std::size_t, const Merge*> active_;
    std::size_t next_ = 0;
};

class PrintedSheet {
public:
    PrintedSheet(const Sheet& sheet, Work& work) : sheet_(sheet), work_(work) {}
    documents::Document document();

private:
    void measure();
    void fit(documents::Page& page);
    void fill(documents::Block& table);
    std::string_view text(std::size_t row, std::size_t column) const;
    std::size_t overflow(std::size_t row, std::size_t column, const std::vector<bool>& taken) const;

    const Sheet& sheet_;
    Work& work_;
    std::size_t rows_ = 0, columns_ = 0;
    std::vector<double> widths_;
    double sizePt_ = 9;
};

Workbook readXlsx(Package& package, Work& work);
Workbook readOds(Package& package, Work& work);
Workbook readHtml(const std::filesystem::path& path, Work& work);
void writeXlsx(ZipWriter& archive, const Workbook& book, Work& work);
void writeOds(ZipWriter& archive, const Workbook& book, Work& work);
void writeHtml(OutputFile& file, const Workbook& book, Work& work);

}

