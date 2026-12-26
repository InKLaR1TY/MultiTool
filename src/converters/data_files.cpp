#include "parts.h"

#include "data/data.h"
#include "formats/encoding.h"

#include <array>
#include <optional>
#include <utility>

namespace mt::converters {
namespace {

template<class Kind, std::size_t size>
std::optional<Kind> kindOf(const std::array<std::pair<std::string_view, Kind>, size>& kinds, std::string_view id) {
    for (const auto& [name, kind] : kinds) if (name == id) return kind;
    return std::nullopt;
}

constexpr std::array<std::pair<std::string_view, data::Format>, 5> valueKinds{{{"json", data::Format::Json}, {"yaml", data::Format::Yaml},
    {"toml", data::Format::Toml}, {"ini", data::Format::Ini}, {"xml", data::Format::Xml}}};
constexpr std::array<std::pair<std::string_view, data::SubtitleFormat>, 4> subtitleKinds{{{"srt", data::SubtitleFormat::Srt}, {"vtt", data::SubtitleFormat::Vtt},
    {"ass", data::SubtitleFormat::Ass}, {"sbv", data::SubtitleFormat::Sbv}}};

class Work {
public:
    template<class T>
    bool keep(const data::Result<T>& result) {
        if (!result.errorKey.empty()) {
            error_ = result.errorKey;
            return false;
        }
        for (const auto& notice : result.notices) if (notice_.key.empty()) notice_ = notice;
        return true;
    }

    ConvertResult save(const FileJob& job, const data::Result<std::string>& text) {
        if (!keep(text)) return failed(error_);
        auto result = saveBytes(job.output, text.value);
        if (result.errorKey.empty()) {
            result.warningKey = notice_.key;
            result.warningDetail = notice_.detail;
        }
        return result;
    }

    ConvertResult fail() const { return failed(error_); }

private:
    std::string error_;
    data::Notice notice_;
};

}

ConvertResult convertData(const FileJob& job) {
    const auto bytes = formats::readFileBytes(job.input, data::maxBytes);
    if (!bytes) return failed(bytes.error().key, bytes.error().detail);
    const auto decoded = formats::decodeText(*bytes);
    if (!decoded) return failed(decoded.error().key, decoded.error().detail);
    const auto& text = decoded->utf8;
    Work work;
    if (const auto from = kindOf(valueKinds, job.from), to = kindOf(valueKinds, job.to); from && to)
        return work.save(job, data::convertValue(*from, *to, text, job.stop));
    const auto from = kindOf(subtitleKinds, job.from), to = kindOf(subtitleKinds, job.to);
    if (!from || !to) return failed("error.convert.route");
    const auto subtitles = data::readSubtitles(*from, text, job.stop);
    if (!work.keep(subtitles)) return work.fail();
    return work.save(job, data::writeSubtitles(*to, subtitles.value, job.stop));
}

}
