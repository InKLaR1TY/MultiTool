#include "detail.h"

#include <cmath>

namespace mt::data {
namespace {

using namespace detail;

constexpr auto subtitleSyntax = "error.data.subtitle_syntax"sv;
constexpr auto timingError = "error.data.subtitle_time"sv;
constexpr auto styleLoss = "notice.data.subtitle_style"sv;

void checkFormat(SubtitleFormat format) {
    if (format != SubtitleFormat::Srt && format != SubtitleFormat::Vtt &&
        format != SubtitleFormat::Ass && format != SubtitleFormat::Sbv) fail("error.data.format");
}

bool lineBreak(std::string_view text) { return text.find_first_of("\r\n\0"sv) != text.npos; }

int timeNumber(std::string_view text, std::size_t min, std::size_t max) {
    if (text.size() < min || text.size() > max) fail(timingError);
    int result = 0;
    for (const auto c : text) {
        if (!digit(c)) fail(timingError);
        result = result * 10 + c - '0';
    }
    return result;
}

std::int64_t timestamp(std::string_view text, SubtitleFormat format) {
    const auto first = text.find(':');
    if (first == text.npos) fail(timingError);
    const auto second = text.find(':', first + 1);
    const bool hours = second != text.npos;
    if (!hours && format != SubtitleFormat::Vtt) fail(timingError);
    const auto left = hours ? second : first;
    const auto fraction = text.find(format == SubtitleFormat::Srt ? ',' : '.', left + 1);
    if (fraction == text.npos) fail(timingError);
    const auto minHours = format == SubtitleFormat::Ass || format == SubtitleFormat::Sbv ? 1u : 2u;
    const auto hour = hours ? timeNumber(text.substr(0, first), minHours, 2) : 0;
    const auto minutes = hours ? text.substr(first + 1, second - first - 1) : text.substr(0, first);
    const auto minute = timeNumber(minutes, 2, 2);
    const auto secs = timeNumber(text.substr(left + 1, fraction - left - 1), 2, 2);
    if (minute >= 60 || secs >= 60) fail(timingError);
    const auto digits = format == SubtitleFormat::Ass ? 2u : 3u;
    const auto part = timeNumber(text.substr(fraction + 1), digits, digits);
    return 3600000LL * hour + 60000LL * minute + 1000LL * secs +
           (format == SubtitleFormat::Ass ? 10LL : 1LL) * part;
}

void interval(const Cue& cue) {
    if (cue.startMs < 0 || cue.startMs > cue.endMs || cue.endMs > maxSubtitleTime) fail(timingError);
}

void blockTiming(Cue& cue, std::string_view line, SubtitleFormat format) {
    const auto separator = format == SubtitleFormat::Sbv ? ","sv : "-->"sv;
    const auto split = line.find(separator);
    if (split == line.npos) fail(subtitleSyntax);
    if (format != SubtitleFormat::Sbv && (split == 0 || split + 3 == line.size() ||
        !horizontal(line[split - 1]) || !horizontal(line[split + 3]))) fail(subtitleSyntax);
    cue.startMs = timestamp(trim(line.substr(0, split)), format);
    const auto rest = trim(line.substr(split + separator.size()));
    const auto end = rest.find_first_of(" \t");
    if (end != rest.npos) {
        if (format == SubtitleFormat::Sbv) fail(subtitleSyntax);
        cue.settings = trim(rest.substr(end));
    }
    cue.endMs = timestamp(rest.substr(0, end), format);
    interval(cue);
}

bool vttBlock(std::string_view line, std::string_view prefix) {
    return line.starts_with(prefix) && (line.size() == prefix.size() || horizontal(line[prefix.size()]));
}

void addLine(Sink& text, std::string_view line) {
    text.add(line);
    text.put('\n');
}

Subtitles readBlocks(SubtitleFormat format, std::string_view input, Work& work) {
    Subtitles result{format, {}, {}};
    Lines lines{input};
    std::string_view line;
    Sink preamble;
    if (format == SubtitleFormat::Vtt) {
        if (!lines.next(line) || !vttBlock(line, "WEBVTT") || line.find("-->") != line.npos) fail(subtitleSyntax);
        addLine(preamble, line);
        while (lines.next(line) && !trim(line).empty()) {
            if (line.find("-->") != line.npos) fail(subtitleSyntax);
            addLine(preamble, line);
        }
        addLine(preamble, {});
    }
    while (lines.next(line)) {
        work.check();
        if (trim(line).empty()) continue;
        if (format == SubtitleFormat::Vtt && (vttBlock(line, "NOTE") || line == "STYLE" || line == "REGION")) {
            const bool keep = result.cues.empty();
            if (keep) addLine(preamble, line);
            else work.notice(styleLoss);
            while (lines.next(line) && !trim(line).empty()) {
                work.check();
                if (keep) addLine(preamble, line);
            }
            if (keep) addLine(preamble, {});
            continue;
        }
        work.count();
        Cue cue;
        if (format != SubtitleFormat::Sbv && line.find("-->") == line.npos) {
            cue.id = line;
            if (format == SubtitleFormat::Srt && !std::ranges::all_of(trim(line), digit)) fail(subtitleSyntax);
            if (!lines.next(line)) fail(subtitleSyntax);
        }
        blockTiming(cue, line, format);
        Sink body;
        while (lines.next(line) && !trim(line).empty()) {
            work.check();
            if (format == SubtitleFormat::Vtt && line.find("-->") != line.npos) fail(subtitleSyntax);
            addLine(body, line);
        }
        if (!body.text.empty()) body.text.pop_back();
        cue.text = std::move(body.text);
        result.cues.push_back(std::move(cue));
    }
    result.preamble = std::move(preamble.text);
    return result;
}

bool equalAscii(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 'a' - 'A') : c; };
    return std::equal(left.begin(), left.end(), right.begin(), [lower](char a, char b) {
        return lower(a) == lower(b);
    });
}

constexpr std::string_view assFields[] = {
    "Layer", "Start", "End", "Style", "Name", "MarginL", "MarginR", "MarginV", "Effect", "Text"
};

constexpr auto assFormatLine = "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"sv;

std::vector<std::string_view> commaFields(std::string_view text, std::size_t limit) {
    std::vector<std::string_view> fields;
    while (fields.size() + 1 < limit) {
        const auto end = text.find(',');
        if (end == text.npos) break;
        fields.push_back(text.substr(0, end));
        text.remove_prefix(end + 1);
    }
    fields.push_back(text);
    return fields;
}

std::vector<std::size_t> assOrder(std::string_view line) {
    const auto fields = commaFields(line, 11);
    if (fields.size() != 10) fail(subtitleSyntax);
    std::vector<std::size_t> order;
    std::set<std::size_t> seen;
    for (const auto field : fields) {
        const auto it = std::find_if(std::begin(assFields), std::end(assFields), [field](auto name) {
            return equalAscii(trim(field), name);
        });
        if (it == std::end(assFields)) fail(subtitleSyntax);
        const auto index = static_cast<std::size_t>(it - std::begin(assFields));
        if (!seen.insert(index).second) fail(subtitleSyntax);
        order.push_back(index);
    }
    if (order.back() != 9) fail(subtitleSyntax);
    return order;
}

void assOverride(std::string_view commands, bool& drawing, Work& work) {
    Cursor cursor{commands, work};
    int nested = 0;
    while (!cursor.rest.empty()) {
        const auto c = cursor.take();
        if (c == '(') ++nested;
        else if (c == ')' && nested > 0) --nested;
        else if (nested == 0 && c == '\\' && cursor.eat("p") && digit(cursor.peek())) {
            drawing = false;
            while (digit(cursor.peek())) if (cursor.take() != '0') drawing = true;
        }
    }
}

std::string assPlain(std::string_view text, Work& work) {
    Sink out;
    Cursor cursor{text, work};
    bool drawing = false;
    while (!cursor.rest.empty()) {
        if (cursor.eat("{")) {
            const auto close = cursor.rest.find('}');
            if (close == cursor.rest.npos) {
                if (!drawing) out.add("{");
                if (!drawing) out.add(cursor.rest);
                break;
            }
            assOverride(cursor.rest.substr(0, close), drawing, work);
            cursor.rest.remove_prefix(close + 1);
        } else if (cursor.eat("\\N") || cursor.eat("\\n")) {
            if (!drawing) out.put('\n');
        } else if (cursor.eat("\\h")) {
            if (!drawing) out.add("\xc2\xa0");
        } else {
            const auto c = cursor.take();
            if (!drawing) out.put(c);
        }
    }
    return std::move(out.text);
}

Cue assCue(std::string_view dialogue, const std::vector<std::size_t>& order, Work& work) {
    const auto fields = commaFields(dialogue, order.size());
    if (fields.size() != order.size()) fail(subtitleSyntax);
    std::string_view values[10];
    for (std::size_t i = 0; i < order.size(); ++i) values[order[i]] = fields[i];
    Cue cue;
    cue.startMs = timestamp(trim(values[1]), SubtitleFormat::Ass);
    cue.endMs = timestamp(trim(values[2]), SubtitleFormat::Ass);
    cue.sourceAssText = values[9];
    cue.text = assPlain(values[9], work);
    Sink settings;
    settings.add(trim(values[0]));
    for (std::size_t i = 3; i < 9; ++i) {
        settings.put(',');
        settings.add(trim(values[i]));
    }
    cue.settings = std::move(settings.text);
    interval(cue);
    return cue;
}

Subtitles readAss(std::string_view input, Work& work) {
    Subtitles result{SubtitleFormat::Ass, {}, {}};
    Lines lines{input};
    std::string_view line;
    Sink preamble;
    std::vector<std::size_t> order{0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    bool events = false;
    bool seenEvents = false;
    while (lines.next(line)) {
        work.check();
        const auto trimmed = trim(line);
        if (trimmed.starts_with('[') && trimmed.ends_with(']')) {
            events = equalAscii(trimmed, "[Events]");
            if (events) {
                if (seenEvents) fail(subtitleSyntax);
                seenEvents = true;
                continue;
            }
            if (seenEvents) {
                work.notice(styleLoss);
                continue;
            }
        }
        if (!seenEvents) {
            addLine(preamble, line);
            continue;
        }
        if (!events) continue;
        const auto colon = trimmed.find(':');
        if (colon != trimmed.npos && equalAscii(trim(trimmed.substr(0, colon)), "Format")) {
            order = assOrder(trimmed.substr(colon + 1));
        } else if (colon != trimmed.npos && equalAscii(trim(trimmed.substr(0, colon)), "Dialogue")) {
            work.count();
            const auto content = line.substr(static_cast<std::size_t>(trimmed.data() - line.data()) + colon + 1);
            result.cues.push_back(assCue(content, order, work));
        } else if (!trimmed.empty()) {
            work.notice(styleLoss);
        }
    }
    if (!seenEvents) fail(subtitleSyntax);
    result.preamble = std::move(preamble.text);
    return result;
}

void validateSubtitles(const Subtitles& subtitles, Work& work) {
    checkFormat(subtitles.source);
    work.charge(subtitles.preamble.size());
    validateText(subtitles.preamble, work);
    if (subtitles.preamble.find('\0') != subtitles.preamble.npos) fail(subtitleSyntax);
    work.count(subtitles.cues.size());
    for (const auto& cue : subtitles.cues) {
        work.check();
        interval(cue);
        for (const auto field : {&cue.text, &cue.id, &cue.settings, &cue.sourceAssText}) {
            work.charge(field->size());
            validateText(*field, work);
            if (field->find('\0') != field->npos) fail(subtitleSyntax);
        }
        if (lineBreak(cue.id) || lineBreak(cue.settings) || lineBreak(cue.sourceAssText)) fail(subtitleSyntax);
    }
}

void padded(Sink& out, std::int64_t number, std::size_t width) {
    const auto text = std::to_string(number);
    for (auto size = text.size(); size < width; ++size) out.put('0');
    out.add(text);
}

void printTime(Sink& out, const std::int64_t time, SubtitleFormat format) {
    const auto hours = time / 3600000;
    padded(out, hours, format == SubtitleFormat::Sbv || format == SubtitleFormat::Ass ? 1u : 2u);
    out.put(':');
    padded(out, time / 60000 % 60, 2);
    out.put(':');
    padded(out, time / 1000 % 60, 2);
    out.put(format == SubtitleFormat::Srt ? ',' : '.');
    if (format == SubtitleFormat::Ass) padded(out, time / 10 % 100, 2);
    else padded(out, time % 1000, 3);
}

bool markupTag(std::string_view tag) {
    if (tag.starts_with('/')) tag.remove_prefix(1);
    const auto stop = tag.find_first_of(" .\t");
    const auto name = tag.substr(0, stop);
    return name == "b" || name == "i" || name == "u" || name == "s" || name == "font" ||
           name == "c" || name == "v" || name == "lang" || name == "ruby" || name == "rt" ||
           (name.size() >= 9 && digit(name.front()) && name.find(':') != name.npos);
}

std::string stripMarkup(std::string_view input, Work& work) {
    Sink out;
    Cursor cursor{input, work};
    while (!cursor.rest.empty()) {
        if (cursor.peek() == '<') {
            const auto end = cursor.rest.find_first_of("<>\r\n", 1);
            if (end != cursor.rest.npos && cursor.rest[end] == '>' && markupTag(cursor.rest.substr(1, end - 1))) {
                cursor.rest.remove_prefix(end + 1);
                work.notice(styleLoss);
                continue;
            }
        }
        if (cursor.eat("&amp;")) out.put('&');
        else if (cursor.eat("&lt;")) out.put('<');
        else if (cursor.eat("&gt;")) out.put('>');
        else if (cursor.eat("&quot;")) out.put('"');
        else if (cursor.eat("&apos;")) out.put('\'');
        else if (cursor.eat("&nbsp;")) out.add("\xc2\xa0");
        else if (cursor.eat("&lrm;")) out.add("\xe2\x80\x8e");
        else if (cursor.eat("&rlm;")) out.add("\xe2\x80\x8f");
        else out.put(cursor.take());
    }
    return std::move(out.text);
}

std::string cuePlain(const Subtitles& subtitles, const Cue& cue, Work& work) {
    if (subtitles.source == SubtitleFormat::Srt || subtitles.source == SubtitleFormat::Vtt) return stripMarkup(cue.text, work);
    return cue.text;
}

void blockText(Sink& out, std::string_view text, SubtitleFormat format, bool plain, Work& work) {
    Lines lines{text};
    while (!lines.rest.empty()) {
        std::string_view line;
        lines.next(line);
        if (trim(line).empty()) continue;
        if (plain && format == SubtitleFormat::Vtt) {
            Cursor cursor{line, work};
            while (!cursor.rest.empty()) {
                const auto c = cursor.take();
                if (c == '<') out.add("&lt;");
                else if (c == '&') out.add("&amp;");
                else if (c == '>') out.add("&gt;");
                else out.put(c);
            }
        } else {
            if (format == SubtitleFormat::Vtt && line.find("-->") != line.npos) fail("error.data.representation");
            out.add(line);
        }
        out.put('\n');
    }
}

constexpr auto defaultAss = R"([Script Info]
ScriptType: v4.00+

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,24,&H00FFFFFF,&H000000FF,&H00000000,&H64000000,0,0,0,0,100,100,0,0,1,2,1,2,10,10,10,1

)"sv;

void assBody(Sink& out, std::string_view text, Work& work) {
    Cursor cursor{text, work};
    while (!cursor.rest.empty()) {
        if (const auto end = cursor.rest.find('}'); cursor.rest.starts_with("{\\") && end != text.npos) {
            for (auto left = end + 1; left > 0; --left) cursor.take();
            continue;
        }
        if (cursor.peek() == '{') out.put('\\');
        else if (cursor.eat("\r\n") || cursor.eat("\r") || cursor.eat("\n")) out.add("\\N");
        else if (cursor.eat("\xc2\xa0")) out.add("\\h");
        else {
            if (cursor.rest.starts_with("\\n") ||
                cursor.rest.starts_with("\\N") || cursor.rest.starts_with("\\h")) fail("error.data.representation");
            out.put(cursor.take());
        }
    }
}

void writeAss(Sink& out, const Subtitles& subtitles, Work& work) {
    const bool same = subtitles.source == SubtitleFormat::Ass;
    if (!same || subtitles.preamble.empty()) out.add(defaultAss);
    else {
        Lines lines{subtitles.preamble};
        std::string_view line;
        while (lines.next(line)) {
            work.check();
            if (equalAscii(trim(line), "[Events]")) fail("error.data.representation");
            addLine(out, line);
        }
    }
    out.add("[Events]\n");
    out.add(assFormatLine);
    for (const auto& cue : subtitles.cues) {
        work.check();
        const auto fields = commaFields(same && !cue.settings.empty() ? std::string_view(cue.settings) :
                                         "0,Default,,0,0,0,", 8);
        if (fields.size() != 7) fail("error.data.representation");
        const auto start = cue.startMs / 10 * 10;
        const auto end = (cue.endMs + 9) / 10 * 10;
        if (end > maxSubtitleTime) fail(timingError);
        if (start != cue.startMs || end != cue.endMs) work.notice("notice.data.subtitle_precision");
        out.add("Dialogue: ");
        out.add(fields[0]);
        out.put(',');
        printTime(out, start, SubtitleFormat::Ass);
        out.put(',');
        printTime(out, end, SubtitleFormat::Ass);
        out.put(',');
        for (std::size_t i = 1; i < fields.size(); ++i) {
            out.add(fields[i]);
            out.put(',');
        }
        if (same && assPlain(cue.sourceAssText, work) == cue.text) out.add(cue.sourceAssText);
        else {
            if (same && !cue.sourceAssText.empty()) work.notice(styleLoss);
            assBody(out, cuePlain(subtitles, cue, work), work);
        }
        out.put('\n');
    }
}

void writeBlocks(Sink& out, SubtitleFormat format, const Subtitles& subtitles, Work& work) {
    const bool same = format == subtitles.source;
    if (format == SubtitleFormat::Vtt) {
        if (same && !subtitles.preamble.empty()) {
            const auto parsed = readBlocks(SubtitleFormat::Vtt, subtitles.preamble, work);
            if (!parsed.cues.empty()) fail("error.data.representation");
            out.add(parsed.preamble);
        } else out.add("WEBVTT\n\n");
    }
    std::size_t index = 0;
    for (const auto& cue : subtitles.cues) {
        work.check();
        ++index;
        if (format == SubtitleFormat::Srt) {
            if (same && !cue.id.empty()) {
                if (!std::ranges::all_of(trim(cue.id), digit)) fail("error.data.representation");
                addLine(out, cue.id);
            } else addLine(out, std::to_string(index));
        } else if (format == SubtitleFormat::Vtt && same && !cue.id.empty()) {
            if (cue.id.find("-->") != cue.id.npos || trim(cue.id).empty() ||
                vttBlock(cue.id, "NOTE") || cue.id == "STYLE" || cue.id == "REGION") fail("error.data.representation");
            addLine(out, cue.id);
        }
        printTime(out, cue.startMs, format);
        out.add(format == SubtitleFormat::Sbv ? "," : " --> ");
        printTime(out, cue.endMs, format);
        if (same && !cue.settings.empty()) {
            if (format == SubtitleFormat::Sbv) fail("error.data.representation");
            out.put(' ');
            out.add(cue.settings);
        }
        out.put('\n');
        if (same) blockText(out, cue.text, format, false, work);
        else blockText(out, cuePlain(subtitles, cue, work), format, true, work);
        out.put('\n');
    }
}

template<class Transform>
Subtitles retime(const Subtitles& subtitles, Work& work, Transform apply) {
    validateSubtitles(subtitles, work);
    Subtitles result{subtitles.source, {}, subtitles.preamble};
    result.cues.reserve(subtitles.cues.size());
    for (const auto& cue : subtitles.cues) {
        work.check();
        const auto start = apply(cue.startMs);
        const auto end = apply(cue.endMs);
        if (end <= 0) {
            work.notice("notice.data.subtitle_dropped");
            continue;
        }
        if (!std::isfinite(end) || end > static_cast<double>(maxSubtitleTime)) fail(timingError);
        const auto boundedStart = std::max(start, 0.0);
        auto changed = cue;
        changed.startMs = static_cast<std::int64_t>(boundedStart);
        changed.endMs = static_cast<std::int64_t>(end);
        if (start < 0) work.notice("notice.data.subtitle_clipped");
        if (changed.startMs == changed.endMs) {
            work.notice("notice.data.subtitle_dropped");
            continue;
        }
        interval(changed);
        result.cues.push_back(std::move(changed));
    }
    return result;
}

}

Result<Subtitles> readSubtitles(SubtitleFormat format, std::string_view input, std::stop_token stop) noexcept {
    return guard<Subtitles>(stop, [&](Work& work) {
        checkFormat(format);
        input = inputText(input, work);
        if (input.find('\0') != input.npos) fail(subtitleSyntax);
        auto parsed = format == SubtitleFormat::Ass ? readAss(input, work) : readBlocks(format, input, work);
        for (const auto& cue : parsed.cues) {
            work.check();
            work.charge(cue.text.size() + cue.id.size() + cue.settings.size() + cue.sourceAssText.size());
        }
        work.charge(parsed.preamble.size());
        return parsed;
    });
}

Result<std::string> writeSubtitles(SubtitleFormat format, const Subtitles& subtitles, std::stop_token stop) noexcept {
    return guard<std::string>(stop, [&](Work& work) {
        checkFormat(format);
        validateSubtitles(subtitles, work);
        if (format != subtitles.source) {
            if (subtitles.source == SubtitleFormat::Ass ||
                (subtitles.source == SubtitleFormat::Vtt && subtitles.preamble != "WEBVTT\n\n" &&
                 !subtitles.preamble.empty())) work.notice(styleLoss);
            for (const auto& cue : subtitles.cues) {
                work.check();
                if (!cue.settings.empty()) work.notice(styleLoss);
                if (!cue.id.empty() && subtitles.source == SubtitleFormat::Vtt) work.notice("notice.data.metadata_loss");
            }
        }
        Sink out;
        if (format == SubtitleFormat::Ass) writeAss(out, subtitles, work);
        else writeBlocks(out, format, subtitles, work);
        return std::move(out.text);
    });
}

Result<Subtitles> shiftSubtitles(const Subtitles& subtitles, std::int64_t offsetMs, std::stop_token stop) noexcept {
    return guard<Subtitles>(stop, [&](Work& work) {
        return retime(subtitles, work, [offsetMs](std::int64_t time) {
            return static_cast<double>(time) + static_cast<double>(offsetMs);
        });
    });
}

Result<Subtitles> stretchSubtitles(const Subtitles& subtitles, double factor, std::int64_t anchorMs,
                                 std::stop_token stop) noexcept {
    return guard<Subtitles>(stop, [&](Work& work) {
        if (!std::isfinite(factor) || factor <= 0 || anchorMs < 0 || anchorMs > maxSubtitleTime) fail(timingError);
        return retime(subtitles, work, [factor, anchorMs](std::int64_t time) {
            return std::round(static_cast<double>(anchorMs) + static_cast<double>(time - anchorMs) * factor);
        });
    });
}

}
