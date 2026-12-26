#include "encoding.h"

#include "codepages.h"
#include "detail.h"
#include "shared/strings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace mt::formats {

namespace {

#include "codepages.inc"

constexpr std::size_t modelSize = 33;
constexpr std::array<std::int8_t, modelSize * modelSize> russianModel{
#include "russian_model.inc"
};

constexpr std::size_t maxReported = 256;
constexpr std::size_t detectionLimit = 1u << 18;

struct Letter {
    enum class Kind { Boundary, Ascii, Russian, OtherCyrillic, Accented, Punctuation, Box, Strange };
    Kind kind = Kind::Boundary;
    int index = 0;
    bool upper = false;
    bool common = false;
};

Letter classify(char32_t code) {
    using Kind = Letter::Kind;
    if (code < 0x80) {
        if (detail::isAlpha(static_cast<char>(code))) return {Kind::Ascii, 0, code < 'a'};
        return {code < 0x20 && code != '\t' && code != '\n' && code != '\r' && code != '\f' && code != 0x1A
            ? Kind::Strange : Kind::Boundary};
    }
    if (code == 0x401 || code == 0x451) return {Kind::Russian, 6, code == 0x401, true};
    if (code >= 0x410 && code <= 0x42F) return {Kind::Russian, static_cast<int>(code - 0x40F), true};
    if (code >= 0x430 && code <= 0x44F) return {Kind::Russian, static_cast<int>(code - 0x42F), false};
    if (code >= 0x400 && code <= 0x491) {
        constexpr std::u32string_view used = U"\u0404\u0406\u0407\u040E\u0454\u0456\u0457\u045E\u0490\u0491";
        return {(used.find(code) != used.npos) ? Kind::OtherCyrillic : Kind::Strange, 0, code < 0x430};
    }
    if ((code >= 0xC0 && code <= 0xFF && code != 0xD7 && code != 0xF7) || code == 0x152 || code == 0x153 || code == 0x160
        || code == 0x161 || code == 0x178 || code == 0x17D || code == 0x17E) {
        constexpr std::u32string_view common = U"\u00E0\u00E1\u00E2\u00E3\u00E4\u00E5\u00E6\u00E7\u00E8\u00E9\u00EA\u00EB\u00ED\u00EE"
            U"\u00EF\u00F1\u00F3\u00F4\u00F5\u00F6\u00F8\u00FA\u00FB\u00FC\u00DF\u00C4\u00D6\u00DC\u00C9";
        return {Kind::Accented, 0, code < 0xDF || code == 0x152 || code == 0x160 || code == 0x178 || code == 0x17D,
            (common.find(code) != common.npos)};
    }
    if (code >= 0x2500 && code <= 0x25A0) return {Kind::Box};
    constexpr std::u32string_view punctuation = U"\u00A0\u00A7\u00A9\u00AB\u00AE\u00B0\u00B1\u00B7\u00BB\u2013\u2014\u2018\u2019"
        U"\u201A\u201C\u201D\u201E\u2022\u2026\u20AC\u2116\u2122\u00D7\u00A3\u00B2\u00B3\u00BD";
    return {(punctuation.find(code) != punctuation.npos) ? Kind::Punctuation : Kind::Strange, 0, false, code == 0x2116 || code == 0xB0};
}

struct Utf8Check {
    std::size_t valid = 0;
    std::size_t invalid = 0;
};

Utf8Check checkUtf8(ByteView bytes) {
    Utf8Check check;
    const std::string_view text = asText(bytes);
    for (std::size_t position = 0; position < text.size();) {
        if (bytes[position] < 0x80) {
            ++position;
            continue;
        }
        const auto letter = detail::readUtf8(text, position);
        if (letter.valid) ++check.valid;
        else if (position + letter.length < text.size() || bytes[position] < 0xC2 || bytes[position] > 0xF4) ++check.invalid;
        position += letter.length;
    }
    return check;
}

std::optional<DetectedEncoding> detectUtf16(ByteView sample) {
    const std::size_t units = sample.size() / 2;
    if (!units || (sample.size() < 64 && sample.size() % 2)) return std::nullopt;
    std::array<std::size_t, 2> text{};
    std::array<std::size_t, 2> wrong{};
    for (std::size_t unit = 0; unit < units; ++unit) {
        const unsigned first = sample[unit * 2];
        const unsigned second = sample[unit * 2 + 1];
        for (std::size_t order = 0; order < 2; ++order) {
            const unsigned high = order ? first : second;
            const unsigned low = order ? second : first;
            const bool latin = high == 0 && (low >= 0x20 || low == '\t' || low == '\n' || low == '\r');
            const bool cyrillic = high == 4 && low <= 0x91;
            if (latin || cyrillic) ++text[order];
            else if (high != 0x20 && high != 0x21 && high != 0x25) ++wrong[order];
        }
    }
    const std::size_t order = text[1] > text[0] ? 1 : 0;
    if (text[order] * 10 < units * 7 || wrong[order] * 20 > units || text[order] == text[1 - order]) return std::nullopt;
    const double confidence = std::min(0.97, 0.7 + 0.05 * static_cast<double>(units));
    return DetectedEncoding{order ? Encoding::Utf16Be : Encoding::Utf16Le, false, false, confidence};
}

std::string_view similarText(char32_t code) {
    switch (code) {
    case 0xA0: case 0x2002: case 0x2003: case 0x2009: case 0x202F: return " ";
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015: case 0x2212: return "-";
    case 0x2018: case 0x2019: case 0x201A: case 0x2032: case 0x02BC: return "'";
    case 0x201C: case 0x201D: case 0x201E: case 0xAB: case 0xBB: case 0x2033: return "\"";
    case 0x2026: return "...";
    case 0x2022: case 0xB7: case 0x25CF: return "*";
    case 0x2116: return "No";
    case 0xA9: return "(c)";
    case 0xAE: return "(R)";
    case 0x2122: return "(TM)";
    case 0x20AC: return "EUR";
    case 0xD7: return "x";
    case 0x2192: return "->";
    case 0x2190: return "<-";
    case 0x2264: return "<=";
    case 0x2265: return ">=";
    default: return {};
    }
}

struct ReverseTable {
    std::vector<std::pair<char16_t, std::uint8_t>> pairs;

    explicit ReverseTable(const std::array<char16_t, 128>& table) {
        for (std::size_t index = 0; index < table.size(); ++index) {
            pairs.emplace_back(table[index], static_cast<std::uint8_t>(index + 0x80));
        }
        std::sort(pairs.begin(), pairs.end());
    }

    std::optional<std::uint8_t> find(char32_t code) const {
        const auto place = std::lower_bound(pairs.begin(), pairs.end(), code,
            [](const auto& pair, char32_t value) { return pair.first < value; });
        if (place == pairs.end() || place->first != code) return std::nullopt;
        return place->second;
    }
};

const ReverseTable& reverseOf(Encoding encoding) {
    static const ReverseTable windows1251(windows1251Table);
    static const ReverseTable cp866(cp866Table);
    static const ReverseTable koi8r(koi8rTable);
    static const ReverseTable windows1252(windows1252Table);
    static const ReverseTable cp437(cp437Table);
    switch (encoding) {
    case Encoding::Windows1251: return windows1251;
    case Encoding::Cp866: return cp866;
    case Encoding::Koi8R: return koi8r;
    case Encoding::Cp437: return cp437;
    default: return windows1252;
    }
}

constexpr std::array<std::string_view, 11> names{"utf-8", "utf-16le", "utf-16be", "windows-1251", "cp866", "koi8-r",
    "windows-1252", "cp437", "iso-8859-5", "windows-1250", "koi8-u"};

}

namespace detail {

const std::array<char16_t, 128>* codepageOf(Encoding encoding) {
    switch (encoding) {
    case Encoding::Windows1251: return &windows1251Table;
    case Encoding::Cp866: return &cp866Table;
    case Encoding::Koi8R: return &koi8rTable;
    case Encoding::Windows1252: return &windows1252Table;
    case Encoding::Cp437: return &cp437Table;
    case Encoding::Iso8859_5: return &iso8859_5Table;
    case Encoding::Windows1250: return &windows1250Table;
    case Encoding::Koi8U: return &koi8uTable;
    default: return nullptr;
    }
}

double scoreEncoding(ByteView sample, Encoding encoding) {
    using Kind = Letter::Kind;
    const auto& table = *codepageOf(encoding);
    std::array<Letter, 256> letters;
    for (std::size_t byte = 0; byte < 256; ++byte) {
        letters[byte] = classify(byte < 0x80 ? static_cast<char32_t>(byte) : table[byte - 0x80]);
    }
    const auto model = [](int from, int to) {
        return russianModel[static_cast<std::size_t>(from) * modelSize + static_cast<std::size_t>(to)] / 8.0;
    };
    double score = 0;
    Letter previous;
    for (std::size_t position = 0; position < sample.size(); ++position) {
        const Letter current = letters[sample[position]];
        const Letter next = position + 1 < sample.size() ? letters[sample[position + 1]] : Letter{};
        const bool wordBefore = previous.kind == Kind::Russian || previous.kind == Kind::OtherCyrillic;
        switch (current.kind) {
        case Kind::Russian:
            score += previous.kind == Kind::OtherCyrillic
                ? std::min(model(0, current.index), 0.0)
                : model(previous.kind == Kind::Russian ? previous.index : 0, current.index);
            if (current.common) score -= 2;
            if (!wordBefore && current.index >= 27 && current.index <= 29) score -= 3;
            if (next.kind != Kind::Russian) score += model(current.index, 0);
            if (wordBefore && !previous.upper && current.upper) score -= 4;
            if (previous.kind == Kind::Ascii || next.kind == Kind::Ascii) score -= 5;
            break;
        case Kind::OtherCyrillic:
            score += wordBefore || next.kind == Kind::Russian ? -1.5 : -2.5;
            break;
        case Kind::Accented: {
            const bool joined = previous.kind == Kind::Ascii || next.kind == Kind::Ascii;
            const bool accentedNear = previous.kind == Kind::Accented || next.kind == Kind::Accented;
            score += joined ? 1.5 : -1;
            if (accentedNear) score -= 2.5;
            if (current.common) score += 0.7;
            if (current.upper && (previous.kind == Kind::Ascii || previous.kind == Kind::Accented) && !previous.upper) score -= 3;
            break;
        }
        case Kind::Punctuation:
            score += current.common && (wordBefore || previous.kind == Kind::Ascii) ? -2 : 0.5;
            break;
        case Kind::Box:
            score += previous.kind == Kind::Box || next.kind == Kind::Box ? 0.4 : -2;
            break;
        case Kind::Strange:
            score -= 4;
            break;
        case Kind::Boundary:
        case Kind::Ascii:
            break;
        }
        previous = current;
    }
    return score;
}

}

std::string_view encodingName(Encoding encoding) {
    return names[static_cast<std::size_t>(encoding)];
}

std::optional<Encoding> encodingFromName(std::string_view name) {
    const std::string lower = asciiLower(name);
    for (std::size_t index = 0; index < names.size(); ++index) {
        if (names[index] == lower) return static_cast<Encoding>(index);
    }
    constexpr std::array<std::pair<std::string_view, Encoding>, 18> aliases{{
        {"utf8", Encoding::Utf8}, {"us-ascii", Encoding::Utf8}, {"ascii", Encoding::Utf8}, {"utf-16", Encoding::Utf16Le},
        {"utf16", Encoding::Utf16Le}, {"unicode", Encoding::Utf16Le}, {"cp1251", Encoding::Windows1251},
        {"win-1251", Encoding::Windows1251}, {"1251", Encoding::Windows1251}, {"x-cp1251", Encoding::Windows1251},
        {"ibm866", Encoding::Cp866}, {"866", Encoding::Cp866}, {"koi8r", Encoding::Koi8R}, {"koi8", Encoding::Koi8R},
        {"cp1252", Encoding::Windows1252}, {"iso-8859-1", Encoding::Windows1252}, {"latin1", Encoding::Windows1252},
        {"ibm437", Encoding::Cp437},
    }};
    for (const auto& [alias, encoding] : aliases) {
        if (alias == lower) return encoding;
    }
    return std::nullopt;
}

DetectedEncoding detectEncoding(ByteView sample) {
    if (sample.size() >= 3 && sample[0] == 0xEF && sample[1] == 0xBB && sample[2] == 0xBF) return {Encoding::Utf8, true, false, 1};
    if (sample.size() >= 2 && sample[0] == 0xFF && sample[1] == 0xFE) return {Encoding::Utf16Le, true, false, 1};
    if (sample.size() >= 2 && sample[0] == 0xFE && sample[1] == 0xFF) return {Encoding::Utf16Be, true, false, 1};
    const ByteView head = sample.first(std::min(sample.size(), detectionLimit));
    const bool zeros = std::find(head.begin(), head.end(), std::uint8_t{0}) != head.end();
    const bool lowControls = std::any_of(head.begin(), head.end(), [](std::uint8_t byte) { return byte == 4; });
    if (zeros || lowControls) {
        if (const auto wide = detectUtf16(head)) return *wide;
    }
    const auto high = std::find_if(sample.begin(), sample.end(), [](std::uint8_t byte) { return byte >= 0x80; });
    if (high == sample.end()) return {Encoding::Utf8, false, true, zeros ? 0.2 : 1};
    const std::size_t first = static_cast<std::size_t>(high - sample.begin());
    const std::size_t start = first > 64 ? first - 64 : 0;
    sample = sample.subspan(start, std::min(sample.size() - start, detectionLimit));
    const Utf8Check utf8 = checkUtf8(sample);
    if (utf8.valid && !utf8.invalid) return {Encoding::Utf8, false, false, zeros ? 0.3 : utf8.valid == 1 ? 0.9 : 0.99};
    if (utf8.valid > 20 * utf8.invalid) return {Encoding::Utf8, false, false, 0.7};

    constexpr std::array<Encoding, 4> candidates{Encoding::Windows1251, Encoding::Cp866, Encoding::Koi8R, Encoding::Windows1252};
    std::array<double, candidates.size()> scores{};
    for (std::size_t index = 0; index < candidates.size(); ++index) scores[index] = detail::scoreEncoding(sample, candidates[index]);
    scores[0] += 0.5;
    const std::size_t best = static_cast<std::size_t>(std::max_element(scores.begin(), scores.end()) - scores.begin());
    double second = -1e300;
    for (std::size_t index = 0; index < scores.size(); ++index) {
        if (index != best) second = std::max(second, scores[index]);
    }
    double confidence = 1 / (1 + std::exp(-std::min(scores[best] - second, 40.0) / 3));
    if (scores[best] < 0) confidence *= 0.6;
    if (zeros) confidence *= 0.3;
    return {candidates[best], false, false, std::min(confidence, 0.99)};
}

void TextDecoder::put(char32_t code, bool valid, std::string& utf8) {
    if (!started_) {
        started_ = true;
        if (code == 0xFEFF && valid) return;
    }
    if (!valid) ++invalid_;
    detail::appendUtf8(utf8, code);
}

void TextDecoder::appendUtf16(std::uint8_t byte, std::string& utf8) {
    pending_ += static_cast<char>(byte);
    if (pending_.size() < 2) return;
    const auto first = static_cast<unsigned char>(pending_[0]);
    const auto second = static_cast<unsigned char>(pending_[1]);
    pending_.clear();
    const char32_t unit = encoding_ == Encoding::Utf16Le ? first | second << 8 : first << 8 | second;
    if (surrogate_) {
        const char32_t high = surrogate_;
        surrogate_ = 0;
        if (unit >= 0xDC00 && unit <= 0xDFFF) {
            put(0x10000 + ((high - 0xD800) << 10) + (unit - 0xDC00), true, utf8);
            return;
        }
        put(0xFFFD, false, utf8);
    }
    if (unit >= 0xD800 && unit <= 0xDBFF) surrogate_ = unit;
    else if (unit >= 0xDC00 && unit <= 0xDFFF) put(0xFFFD, false, utf8);
    else put(unit, true, utf8);
}

void TextDecoder::append(ByteView bytes, std::string& utf8) {
    if (encoding_ == Encoding::Utf16Le || encoding_ == Encoding::Utf16Be) {
        for (const std::uint8_t byte : bytes) appendUtf16(byte, utf8);
        return;
    }
    if (encoding_ != Encoding::Utf8) {
        const auto& table = *detail::codepageOf(encoding_);
        for (const std::uint8_t byte : bytes) {
            if (byte < 0x80) utf8 += static_cast<char>(byte);
            else detail::appendUtf8(utf8, table[byte - 0x80]);
        }
        return;
    }
    std::string joined;
    std::string_view text = asText(bytes);
    if (!pending_.empty()) {
        joined = std::move(pending_);
        pending_.clear();
        joined += text;
        text = joined;
    }
    for (std::size_t position = 0; position < text.size();) {
        std::size_t run = position;
        while (run < text.size() && static_cast<unsigned char>(text[run]) < 0x80) ++run;
        if (run > position) {
            started_ = true;
            utf8.append(text, position, run - position);
            position = run;
            continue;
        }
        const auto letter = detail::readUtf8(text, position);
        if (!letter.valid && position + letter.length == text.size() && static_cast<unsigned char>(text[position]) >= 0xC2
            && static_cast<unsigned char>(text[position]) <= 0xF4) {
            pending_ = text.substr(position);
            return;
        }
        put(letter.code, letter.valid, utf8);
        position += letter.length;
    }
}

void TextDecoder::finish(std::string& utf8) {
    if (!pending_.empty() || surrogate_) put(0xFFFD, false, utf8);
    pending_.clear();
    surrogate_ = 0;
}

void TextEncoder::lose(char32_t code, Bytes& output) {
    std::string_view replacement{&options_.replacement, 1};
    if (options_.similarCharacters && !similarText(code).empty()) replacement = similarText(code);
    ++lostCount_;
    const auto known = std::find_if(lost_.begin(), lost_.end(), [code](const auto& entry) { return entry.character == code; });
    if (known != lost_.end()) ++known->count;
    else if (lost_.size() < maxReported) lost_.push_back({code, 1, line_, column_, std::string(replacement)});
    output.insert(output.end(), replacement.begin(), replacement.end());
}

void TextEncoder::put(char32_t code, Bytes& output) {
    if (encoding_ == Encoding::Utf8) {
        std::string text;
        detail::appendUtf8(text, code);
        output.insert(output.end(), text.begin(), text.end());
    } else if (encoding_ == Encoding::Utf16Le || encoding_ == Encoding::Utf16Be) {
        const auto unit = [&](char32_t value) {
            const auto high = static_cast<std::uint8_t>(value >> 8);
            const auto low = static_cast<std::uint8_t>(value);
            output.push_back(encoding_ == Encoding::Utf16Le ? low : high);
            output.push_back(encoding_ == Encoding::Utf16Le ? high : low);
        };
        if (code >= 0x10000) {
            unit(0xD800 + ((code - 0x10000) >> 10));
            unit(0xDC00 + ((code - 0x10000) & 0x3FF));
        } else {
            unit(code);
        }
    } else if (code < 0x80) {
        output.push_back(static_cast<std::uint8_t>(code));
    } else if (const auto byte = reverseOf(encoding_).find(code)) {
        output.push_back(*byte);
    } else {
        lose(code, output);
    }
}

void TextEncoder::append(std::string_view utf8, Bytes& output) {
    if (!started_) {
        started_ = true;
        const bool unicode = encoding_ == Encoding::Utf8 || encoding_ == Encoding::Utf16Le || encoding_ == Encoding::Utf16Be;
        if (options_.bom && unicode) put(0xFEFF, output);
    }
    std::string joined;
    if (!pending_.empty()) {
        joined = std::move(pending_);
        pending_.clear();
        joined += utf8;
        utf8 = joined;
    }
    for (std::size_t position = 0; position < utf8.size();) {
        const auto letter = detail::readUtf8(utf8, position);
        if (!letter.valid && position + letter.length == utf8.size() && static_cast<unsigned char>(utf8[position]) >= 0xC2
            && static_cast<unsigned char>(utf8[position]) <= 0xF4) {
            pending_ = utf8.substr(position);
            return;
        }
        put(letter.code, output);
        position += letter.length;
        if (letter.code == '\n') {
            ++line_;
            column_ = 1;
        } else {
            ++column_;
        }
    }
}

void TextEncoder::finish(Bytes& output) {
    append({}, output);
    if (!pending_.empty()) put(0xFFFD, output);
    pending_.clear();
}

Result<DecodedText> decodeText(ByteView bytes, Encoding encoding) {
    return detail::guarded([&] {
        DecodedText result;
        result.utf8.reserve(bytes.size());
        TextDecoder decoder(encoding);
        decoder.append(bytes, result.utf8);
        decoder.finish(result.utf8);
        result.invalidSequences = decoder.invalidSequences();
        return result;
    });
}

Result<DecodedText> decodeText(ByteView bytes) {
    return decodeText(bytes, detectEncoding(bytes).encoding);
}

Result<EncodedText> encodeText(std::string_view utf8, Encoding encoding, const EncodeOptions& options) {
    return detail::guarded([&] {
        EncodedText result;
        result.bytes.reserve(utf8.size());
        TextEncoder encoder(encoding, options);
        encoder.append(utf8, result.bytes);
        encoder.finish(result.bytes);
        result.unrepresentable = encoder.unrepresentable();
        result.unrepresentableCount = encoder.unrepresentableCount();
        return result;
    });
}

Result<std::size_t> DecodingSource::read(std::span<std::uint8_t> buffer) {
    return detail::guarded([&]() -> std::size_t {
        if (buffer.empty()) return 0;
        while (position_ == ready_.size()) {
            if (ended_) return 0;
            ready_.clear();
            position_ = 0;
            std::array<std::uint8_t, 16384> chunk;
            const std::size_t count = detail::need(input_.read(chunk));
            if (count) {
                decoder_.append(ByteView(chunk).first(count), ready_);
            } else {
                ended_ = true;
                decoder_.finish(ready_);
            }
        }
        const std::size_t count = std::min(buffer.size(), ready_.size() - position_);
        std::memcpy(buffer.data(), ready_.data() + position_, count);
        position_ += count;
        return count;
    });
}

LineEnding LineEndings::dominant() const {
    if (!lf && !crlf && !cr) return LineEnding::None;
    if (crlf >= lf && crlf >= cr) return LineEnding::CrLf;
    return lf >= cr ? LineEnding::Lf : LineEnding::Cr;
}

LineEndings countLineEndings(std::string_view text) {
    LineEndings result;
    for (std::size_t position = 0; position < text.size(); ++position) {
        if (text[position] == '\n') {
            ++result.lf;
        } else if (text[position] == '\r') {
            const bool pair = position + 1 < text.size() && text[position + 1] == '\n';
            ++(pair ? result.crlf : result.cr);
            position += pair;
        }
    }
    return result;
}

std::string withLineEndings(std::string_view text, LineEnding ending) {
    if (ending == LineEnding::None) return std::string(text);
    const std::string_view line = ending == LineEnding::Lf ? "\n" : ending == LineEnding::Cr ? "\r" : "\r\n";
    std::string result;
    result.reserve(text.size() + text.size() / 16);
    for (std::size_t position = 0; position < text.size(); ++position) {
        if (text[position] == '\r') {
            position += position + 1 < text.size() && text[position + 1] == '\n';
            result += line;
        } else if (text[position] == '\n') {
            result += line;
        } else {
            result += text[position];
        }
    }
    return result;
}

}
