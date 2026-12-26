#include "compound.h"
#include "legacy_binary.h"
#include "legacy_read.h"

#include <algorithm>
#include <map>
#include <windows.h>

namespace mt::documents {
namespace {

using namespace legacy;

constexpr std::string_view invalid = "error.documents.doc_invalid";
constexpr std::string_view limit = "error.documents.legacy_limit";

struct Fib {
    ByteView pairs;
    std::size_t mainCount, noteCount;
    bool otherStories, pictures;
    UINT codePage;

    ByteView range(ByteView table, std::size_t index) const {
        const auto pair = slice(pairs, index * 8, 8, invalid);
        const auto length = u32(pair, 4);
        return length ? slice(table, u32(pair, 0), length, invalid) : ByteView{};
    }
};

bool cyrillic(std::uint16_t language) {
    switch (language & 0x3FF) {
    case 0x02: case 0x19: case 0x22: case 0x23: case 0x28: case 0x2F: case 0x3F: case 0x40: case 0x44: case 0x6D:
        return true;
    default:
        return language == 0x0C1A || language == 0x1C1A || language == 0x201A || language == 0x082C || language == 0x0843;
    }
}

Fib readFib(ByteView word) {
    const auto base = slice(word, 0, 34, invalid);
    if (u16(base, 0) != 0xA5EC || u16(base, 2) < 0x00C1) fail(invalid);
    const auto lwAt = 34u + 2u * u16(base, 32);
    const auto lw = slice(word, lwAt, 2, invalid);
    const auto words = slice(word, lwAt + 2, 4u * u16(lw, 0), invalid);
    if (words.size() < 44) fail(invalid);
    const auto pairsAt = lwAt + 2 + words.size();
    const auto count = u16(slice(word, pairsAt, 2, invalid), 0);
    const auto pairs = slice(word, pairsAt + 2, count * 8u, invalid);
    const auto main = u32(words, 12);
    const auto notes = u32(words, 16);
    if (std::uint64_t{main} + notes > textLimit) fail(limit);
    return {pairs, main, notes, u32(words, 20) || u32(words, 28) || u32(words, 32) || u32(words, 36) || u32(words, 40),
        (u16(base, 10) & 8) != 0, cyrillic(u16(base, 6)) ? 1251u : 1252u};
}

struct Piece {
    std::size_t cp, end, offset;
    bool compressed;
};

std::vector<Piece> pieces(ByteView clx, ByteView word, std::size_t required, std::stop_token stop) {
    for (std::size_t pass = 0; !clx.empty() && clx[0] == 1; ++pass) {
        checkStop(stop);
        if (pass >= countLimit) fail(limit);
        const auto length = u16(slice(clx, 1, 2, invalid), 0);
        clx = clx.subspan(slice(clx, 0, 3u + length, invalid).size());
    }
    if (clx.empty() && !required) return {};
    if (clx.size() < 5 || clx[0] != 2 || u32(clx, 1) != clx.size() - 5) fail(invalid);
    const auto plc = clx.subspan(5);
    if (plc.size() < 4 || (plc.size() - 4) % 12 || u32(plc, 0)) fail(invalid);
    const auto count = (plc.size() - 4) / 12;
    if (count > countLimit) fail(limit);
    if (u32(plc, count * 4) < required) fail(invalid);
    std::vector<Piece> result;
    result.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        checkStop(stop);
        const auto cp = u32(plc, index * 4);
        const auto next = u32(plc, (index + 1) * 4);
        const auto fc = u32(plc, (count + 1) * 4 + index * 8 + 2);
        const bool compressed = (fc & 0x40000000) != 0;
        const auto offset = fc & 0x3FFFFFFF;
        const auto width = compressed ? 1u : 2u;
        if (cp >= next || next - cp > word.size() / width || (fc & 0x80000000) || (compressed && offset % 2) ||
            !fits(word, compressed ? offset / 2 : offset, std::size_t{next - cp} * width)) fail(invalid);
        result.push_back({cp, next, compressed ? offset / 2 : offset, compressed});
    }
    return result;
}

struct Paragraph {
    Align align = Align::Start;
    int outline = -1;
    std::uint16_t style = 0;
    bool table = false, rowEnd = false, nested = false;
    bool keepNext = false, pageBreak = false;
};

struct Character {
    TextStyle text;
    std::optional<std::uint32_t> picture;
    bool data = false;
};

class Properties {
public:
    Properties(ByteView word, ByteView index, bool paragraph, std::stop_token stop)
        : word_(word), index_(index), paragraph_(paragraph) {
        if (index.empty()) return;
        if (index.size() < 4 || (index.size() - 4) % 8) fail(invalid);
        count_ = (index.size() - 4) / 8;
        if (count_ > countLimit) fail(limit);
        for (std::size_t i = 0; i < count_; ++i) {
            checkStop(stop);
            if (u32(index_, i * 4) >= u32(index_, (i + 1) * 4)) fail(invalid);
            const auto page = pageAt(i);
            const std::size_t runs = page.back();
            if (!runs || (runs + 1) * 4 + runs * stride() > page.size() - 1) fail(invalid);
            for (std::size_t j = 0; j < runs; ++j) {
                if (u32(page, j * 4) >= u32(page, (j + 1) * 4)) fail(invalid);
            }
        }
    }

    ByteView at(std::size_t fc) {
        if (fc >= first_ && fc < last_) return cached_;
        first_ = last_ = 0;
        if (!count_ || fc < u32(index_, 0) || fc >= u32(index_, count_ * 4)) return {};
        const auto page = pageAt(find(index_, count_, fc));
        const std::size_t runs = page.back();
        if (fc < u32(page, 0) || fc >= u32(page, runs * 4)) return {};
        const auto run = find(page, runs, fc);
        const auto start = (runs + 1) * 4;
        const auto offset = static_cast<std::size_t>(page[start + run * stride()]) * 2;
        cached_ = offset ? value(page.first(511), offset, start + runs * stride()) : ByteView{};
        first_ = u32(page, run * 4);
        last_ = u32(page, (run + 1) * 4);
        return cached_;
    }

private:
    ByteView word_, index_, cached_;
    bool paragraph_;
    std::size_t count_ = 0, first_ = 0, last_ = 0;

    std::size_t stride() const { return paragraph_ ? 13 : 1; }

    ByteView pageAt(std::size_t index) const {
        const auto number = u32(index_, (count_ + 1 + index) * 4) & 0x003FFFFF;
        return slice(word_, std::size_t{number} * 512, 512, invalid);
    }

    static std::size_t find(ByteView bytes, std::size_t high, std::size_t fc) {
        std::size_t low = 0;
        while (high - low > 1) {
            const auto mid = low + (high - low) / 2;
            if (u32(bytes, mid * 4) <= fc) low = mid;
            else high = mid;
        }
        return low;
    }

    ByteView value(ByteView page, std::size_t offset, std::size_t minimum) const {
        if (offset < minimum || offset >= page.size()) fail(invalid);
        const auto length = page[offset++];
        if (!paragraph_) return slice(page, offset, length, invalid);
        if (length) return slice(page, offset, 2u * length - 1, invalid);
        const auto extended = slice(page, offset, 1, invalid)[0];
        if (!extended) fail(invalid);
        return slice(page, offset + 1, 2u * extended, invalid);
    }
};

template<class Visit>
bool modifiers(ByteView bytes, Visit visit) {
    constexpr std::array<std::size_t, 8> lengths{1, 1, 2, 4, 2, 2, 0, 3};
    while (!bytes.empty()) {
        if (bytes.size() < 2) return false;
        const auto id = u16(bytes, 0);
        bytes = bytes.subspan(2);
        auto length = lengths[id >> 13];
        if (!length) {
            if (bytes.empty()) return false;
            if (id == 0xD608 || id == 0xD606) {
                if (bytes.size() < 2 || !u16(bytes, 0)) return false;
                length = u16(bytes, 0) - 1u;
                bytes = bytes.subspan(2);
            } else {
                length = bytes.front();
                bytes = bytes.subspan(1);
                if (id == 0xC615 && length == 255) return false;
            }
        }
        if (length > bytes.size()) return false;
        visit(id, bytes.first(length));
        bytes = bytes.subspan(length);
    }
    return true;
}

std::vector<int> headings(ByteView styles, std::stop_token stop) {
    if (styles.size() < 6) return {};
    const auto infoSize = u16(styles, 0);
    if (infoSize < 4 || !fits(styles, 2, infoSize)) fail(invalid);
    const auto count = u16(styles, 2);
    if (count > 4095) fail(limit);
    auto rest = styles.subspan(2u + infoSize);
    std::vector<int> levels;
    levels.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        checkStop(stop);
        const auto size = u16(slice(rest, 0, 2, invalid), 0);
        const auto style = slice(rest, 2, size, invalid);
        const auto id = style.size() >= 2 ? u16(style, 0) & 0x0FFF : 0;
        levels.push_back(id >= 1 && id <= 9 ? id : 0);
        rest = rest.subspan(2u + size);
    }
    return levels;
}

struct Ref {
    std::size_t cp, start, end;
    bool automatic;
};

std::vector<Ref> footnotes(const Fib& fib, ByteView table, std::stop_token stop) {
    if (!fib.noteCount) return {};
    const auto refs = fib.range(table, 2);
    const auto texts = fib.range(table, 3);
    if (refs.size() < 4 || (refs.size() - 4) % 6) fail(invalid);
    const auto count = (refs.size() - 4) / 6;
    if (count > countLimit) fail(limit);
    if (texts.size() != (count + 2) * 4 || u32(texts, count * 4) != fib.noteCount - 1) fail(invalid);
    std::vector<Ref> result;
    result.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        checkStop(stop);
        const auto cp = u32(refs, i * 4);
        const auto start = u32(texts, i * 4);
        const auto end = u32(texts, (i + 1) * 4);
        if (cp >= fib.mainCount || (i && cp <= result.back().cp) || start >= end) fail(invalid);
        result.push_back({cp, fib.mainCount + start, fib.mainCount + end, u16(refs, (count + 1) * 4 + i * 2) != 0});
    }
    return result;
}

std::array<wchar_t, 256> codePage(UINT page) {
    std::array<char, 256> bytes{};
    for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<char>(i);
    std::array<wchar_t, bytes.size()> result{};
    if (!MultiByteToWideChar(page, 0, bytes.data(), static_cast<int>(bytes.size()), result.data(), static_cast<int>(result.size()))) fail(invalid);
    return result;
}

std::string_view nextWord(std::string_view& field) {
    const auto first = field.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        field = {};
        return {};
    }
    field.remove_prefix(first);
    const bool quoted = field.front() == '"';
    if (quoted) field.remove_prefix(1);
    const auto end = field.find_first_of(quoted ? "\"" : " \t\r\n");
    const auto word = field.substr(0, end);
    field.remove_prefix(end == std::string_view::npos ? field.size() : end + (quoted ? 1 : 0));
    return word;
}

std::string upperAscii(std::string_view value) {
    std::string result(value);
    for (auto& letter : result) if (letter >= 'a' && letter <= 'z') letter = static_cast<char>(letter - 'a' + 'A');
    return result;
}

std::string hyperlink(std::string_view field) {
    if (upperAscii(nextWord(field)) != "HYPERLINK") return {};
    auto target = nextWord(field);
    std::string_view anchor;
    for (auto argument = target; !argument.empty(); argument = nextWord(field)) {
        const auto flag = upperAscii(argument);
        if (flag == "\\L") anchor = nextWord(field);
        else if (flag == "\\O" || flag == "\\T") nextWord(field);
    }
    if (!target.empty() && target.front() == '\\') target = {};
    const auto scheme = upperAscii(target.substr(0, 8));
    if (!target.empty() && !scheme.starts_with("HTTP://") && !scheme.starts_with("HTTPS://") &&
        !scheme.starts_with("MAILTO:") && !target.starts_with('#')) return {};
    const auto unsafe = [](unsigned char c) { return c <= 32 || c == 127 || c == '\\'; };
    if (std::ranges::any_of(target, unsafe) || std::ranges::any_of(anchor, unsafe)) return {};
    std::string result(target);
    if (!anchor.empty()) {
        result.push_back('#');
        result += anchor;
    }
    return result;
}

ByteView inlineBlip(ByteView bytes, std::stop_token stop, std::size_t& records, unsigned depth = 0) {
    if (depth > 1) return {};
    for (std::size_t n = 0; bytes.size() >= 8 && n < 256; ++n) {
        checkStop(stop);
        if (++records > countLimit) fail(limit);
        const auto length = u32(bytes, 4);
        if (!fits(bytes, 8, length)) return {};
        const auto body = bytes.subspan(8, length);
        const auto type = u16(bytes, 2);
        const auto instance = u16(bytes, 0) >> 4;
        if (type == 0xF01E && (instance == 0x6E0 || instance == 0x6E1)) {
            const auto header = instance == 0x6E0 ? 17u : 33u;
            if (body.size() >= header + 8 && formats::asText(body.subspan(header)).starts_with("\x89PNG\r\n\x1A\n")) return body.subspan(header);
        } else if (type == 0xF01D || type == 0xF02A) {
            if (instance == 0x46A || instance == 0x46B || instance == 0x6E2 || instance == 0x6E3) {
                const auto header = (instance & 1) ? 33u : 17u;
                if (body.size() >= header + 3 && formats::asText(body.subspan(header)).starts_with("\xFF\xD8\xFF")) return body.subspan(header);
            }
        } else if (type == 0xF007 && body.size() >= 36 && fits(body, 36, body[33])) {
            const auto embedded = inlineBlip(body.subspan(36u + body[33]), stop, records, depth + 1);
            if (!embedded.empty()) return embedded;
        }
        bytes = bytes.subspan(8u + length);
    }
    return {};
}

class WordReader {
public:
    WordReader(const CompoundFile& file, ByteView word, ByteView table, const Fib& fib, const ReadOptions& options)
        : file_(file), word_(word), options_(options), pieces_(pieces(fib.range(table, 33), word, fib.mainCount + fib.noteCount, options.stop)),
          paragraphs_(word, fib.range(table, 13), true, options.stop), characters_(word, fib.range(table, 12), false, options.stop),
          levels_(headings(fib.range(table, 1), options.stop)), refs_(footnotes(fib, table, options.stop)), alphabet_(codePage(1252)) {}

    Document read(const Fib& fib) {
        document_.notice("notice.documents.doc_layout");
        if (fib.otherStories) document_.notice("notice.documents.doc_stories");
        document_.blocks = story(0, fib.mainCount);
        for (const auto& ref : refs_) document_.notes.push_back(story(ref.start, ref.end, ref.automatic));
        if (fib.pictures && document_.pictures.empty()) document_.notice("notice.documents.doc_drawings");
        return std::move(document_);
    }

private:
    struct Field {
        bool result = false, truncated = false;
        std::size_t previousLink = 0, id = 0;
        std::string code, link;
    };
    struct Story {
        std::vector<Block> blocks;
        Block paragraph, table;
        Row row;
        Cell cell;
        std::vector<Field> fields;
        std::size_t hidden = 0, activeLink = 0, lastLinkId = 0, linkSequence = 0;
    };

    const CompoundFile& file_;
    ByteView word_;
    const ReadOptions& options_;
    std::vector<Piece> pieces_;
    Properties paragraphs_, characters_;
    std::vector<int> levels_;
    std::vector<Ref> refs_;
    std::array<wchar_t, 256> alphabet_;
    std::size_t piece_ = 0, note_ = 0, nodes_ = 0, pictureBytes_ = 0, pictureRecords_ = 0, linkBytes_ = 0;
    Document document_;
    ByteView lastCharacter_;
    Character character_;
    std::optional<Bytes> data_;
    std::map<std::uint32_t, std::optional<std::size_t>> pictures_;

    void node() {
        if (++nodes_ > countLimit) fail(limit);
    }

    std::size_t offset(std::size_t cp) {
        while (cp >= pieces_[piece_].end) ++piece_;
        const auto& part = pieces_[piece_];
        return part.offset + (cp - part.cp) * (part.compressed ? 1u : 2u);
    }

    char32_t unit(std::size_t fc) const {
        return pieces_[piece_].compressed ? static_cast<char32_t>(alphabet_[word_[fc]]) : u16(word_, fc);
    }

    void character(std::size_t fc) {
        const auto bytes = characters_.at(fc);
        if (bytes.data() == lastCharacter_.data() && bytes.size() == lastCharacter_.size()) return;
        lastCharacter_ = bytes;
        character_ = {};
        if (!modifiers(bytes, [&](std::uint16_t id, ByteView operand) {
            const auto on = !operand.empty() && (operand[0] == 1 || operand[0] == 0x81);
            switch (id) {
            case 0x0835: character_.text.bold = on; break;
            case 0x0836: character_.text.italic = on; break;
            case 0x0837: character_.text.strike = on; break;
            case 0x2A3E: character_.text.underline = operand[0] != 0; break;
            case 0x4A43: character_.text.sizePt = u16(operand, 0) / 2.0; break;
            case 0x6A03: character_.picture = u32(operand, 0); break;
            case 0x0806: character_.data = on; break;
            default: break;
            }
        })) document_.notice("notice.documents.doc_properties");
    }

    Paragraph paragraph(std::size_t fc) {
        Paragraph props;
        const auto bytes = paragraphs_.at(fc);
        if (bytes.empty()) return props;
        if (bytes.size() < 2) fail(invalid);
        props.style = u16(bytes, 0);
        if (!modifiers(bytes.subspan(2), [&](std::uint16_t id, ByteView operand) {
            switch (id) {
            case 0x2403: case 0x2461:
                if (operand[0] <= 4) props.align = std::array{Align::Start, Align::Center, Align::End, Align::Justify, Align::Justify}[operand[0]];
                break;
            case 0x4600: props.style = u16(operand, 0); break;
            case 0x2640: props.outline = operand[0]; break;
            case 0x2416: props.table = operand[0] != 0; break;
            case 0x2417: props.rowEnd = operand[0] != 0; break;
            case 0x244B: case 0x244C: props.nested = props.nested || operand[0] != 0; break;
            case 0x6649: props.nested = props.nested || u32(operand, 0) > 1; break;
            case 0x2406: props.keepNext = operand[0] != 0; break;
            case 0x2407: props.pageBreak = operand[0] != 0; break;
            default: break;
            }
        })) document_.notice("notice.documents.doc_properties");
        if (props.nested) document_.notice("notice.documents.doc_nested_tables");
        return props;
    }

    void finishCell(Story& story) {
        node();
        story.row.cells.push_back(std::move(story.cell));
        story.cell = {};
    }

    void finishRow(Story& story) {
        if (!story.cell.blocks.empty()) finishCell(story);
        if (story.row.cells.empty()) return;
        node();
        story.table.rows.push_back(std::move(story.row));
        story.row = {};
    }

    void finishTable(Story& story) {
        finishRow(story);
        if (story.table.rows.empty()) return;
        node();
        story.table.kind = Block::Kind::Table;
        story.blocks.push_back(std::move(story.table));
        story.table = {};
    }

    void finishParagraph(Story& story, const Paragraph& props, bool cellMark) {
        if (cellMark && props.rowEnd && story.paragraph.content.empty()) {
            finishRow(story);
            return;
        }
        auto& block = story.paragraph;
        block.align = props.align;
        block.keepWithNext = props.keepNext;
        block.pageBreakBefore = props.pageBreak;
        const auto level = props.style < levels_.size() ? levels_[props.style] : 0;
        if (level || (props.outline >= 0 && props.outline <= 8)) {
            block.kind = Block::Kind::Heading;
            block.level = std::min(6, level ? level : props.outline + 1);
        }
        node();
        if (cellMark || props.table) {
            story.cell.blocks.push_back(std::move(block));
            if (cellMark) finishCell(story);
            if (props.rowEnd) finishRow(story);
        } else {
            finishTable(story);
            story.blocks.push_back(std::move(block));
        }
        block = {};
    }

    void addInline(Story& story, Inline value) {
        node();
        if (linkBytes_ + value.link.size() > textLimit) fail(limit);
        linkBytes_ += value.link.size();
        story.paragraph.content.push_back(std::move(value));
    }

    void text(Story& story, char32_t value) {
        auto& content = story.paragraph.content;
        const auto* field = story.activeLink ? &story.fields[story.activeLink - 1] : nullptr;
        const auto id = field ? field->id : 0;
        if (content.empty() || content.back().kind != Inline::Kind::Text || content.back().style != character_.text ||
            story.lastLinkId != id) {
            Inline run;
            run.style = character_.text;
            if (field) run.link = field->link;
            addInline(story, std::move(run));
            story.lastLinkId = id;
        }
        appendUtf8(content.back().text, value);
    }

    void setData() {
        if (data_) return;
        data_.emplace();
        if (!file_.hasStream(u"Data")) return;
        auto data = file_.read(u"Data", streamLimit, options_.stop);
        if (data) *data_ = *std::move(data);
        else if (data.cancelled()) throw Failure{data.error()};
        else document_.notice("notice.documents.doc_drawings");
    }

    std::optional<std::size_t> loadPicture(std::uint32_t at) {
        setData();
        const ByteView data(*data_);
        if (!fits(data, at, 68)) return {};
        const auto length = u32(data, at);
        if (length < 68 || !fits(data, at, length)) return {};
        const auto picture = data.subspan(at, length);
        if (u16(picture, 4) != 68 || u16(picture, 6) == 0x0066) return {};
        const auto image = inlineBlip(picture.subspan(68), options_.stop, pictureRecords_);
        if (image.empty()) return {};
        const auto remaining = options_.maxPicturesBytes - std::min<std::uint64_t>(pictureBytes_, options_.maxPicturesBytes);
        const auto memory = streamLimit - pictureBytes_;
        if (image.size() > std::min({options_.maxPictureBytes, remaining, static_cast<std::uint64_t>(memory)}) ||
            document_.pictures.size() >= 4096) {
            document_.notice("notice.documents.large_picture");
            return {};
        }
        pictureBytes_ += image.size();
        document_.pictures.push_back({"picture-" + std::to_string(document_.pictures.size() + 1),
            image.front() == 0x89 ? "image/png" : "image/jpeg", Bytes(image.begin(), image.end())});
        return document_.pictures.size() - 1;
    }

    void picture(Story& story) {
        if (character_.picture && !character_.data) {
            const auto [item, inserted] = pictures_.try_emplace(*character_.picture);
            if (inserted) item->second = loadPicture(item->first);
            if (item->second) {
                Inline image;
                image.kind = Inline::Kind::Image;
                image.index = *item->second;
                addInline(story, std::move(image));
                return;
            }
        }
        document_.notice("notice.documents.doc_drawings");
    }

    bool fieldControl(Story& story, char32_t value) {
        auto& fields = story.fields;
        if (value == 0x13) {
            if (fields.size() >= depthLimit) fail(limit);
            fields.emplace_back();
            fields.back().previousLink = story.activeLink;
            ++story.hidden;
        } else if (value == 0x14) {
            if (!fields.empty() && !fields.back().result) {
                auto& field = fields.back();
                if (!field.truncated) field.link = hyperlink(field.code);
                field.result = true;
                --story.hidden;
                if (!field.link.empty()) {
                    field.id = ++story.linkSequence;
                    story.activeLink = fields.size();
                }
            }
        } else if (value == 0x15) {
            if (!fields.empty()) {
                if (!fields.back().result) --story.hidden;
                story.activeLink = fields.back().previousLink;
                fields.pop_back();
            }
        } else return false;
        return true;
    }

    void fieldCode(Story& story, char32_t value) {
        auto& field = story.fields.back();
        if (!field.result && (value >= 32 || value == 9 || value == 13)) {
            if (field.code.size() < 4096) appendUtf8(field.code, value);
            else field.truncated = true;
        }
    }

    void emit(Story& story, char32_t value, bool reference) {
        if (fieldControl(story, value)) return;
        if (story.hidden) {
            fieldCode(story, value);
            return;
        }
        if (reference) {
            Inline note;
            note.kind = Inline::Kind::Note;
            note.index = note_;
            addInline(story, std::move(note));
        } else if (value == 1 || value == 8) {
            if (value == 1) picture(story);
            else document_.notice("notice.documents.doc_drawings");
        } else if (value == 11 || value == 12) {
            Inline item;
            item.kind = value == 11 ? Inline::Kind::LineBreak : Inline::Kind::PageBreak;
            addInline(story, std::move(item));
        } else if (value == 9 || value >= 32) {
            text(story, value);
        } else if (value == 0x1E || value == 0x1F) {
            text(story, value == 0x1E ? U'\u2011' : U'\u00AD');
        } else {
            document_.notice("notice.documents.doc_characters");
        }
    }

    std::vector<Block> story(std::size_t start, std::size_t end, bool skipNoteMark = false) {
        Story story;
        std::size_t finalOffset = 0;
        for (auto cp = start; cp < end; ++cp) {
            checkStop(options_.stop);
            const auto fc = offset(cp);
            finalOffset = fc;
            auto value = unit(fc);
            if (skipNoteMark && cp == start && value == 2) continue;
            if (!story.hidden && (value == 13 || value == 7)) {
                finishParagraph(story, paragraph(fc), value == 7);
                continue;
            }
            if (value >= 0xD800 && value <= 0xDFFF) {
                if (value <= 0xDBFF && cp + 1 < end) {
                    const auto next = unit(offset(cp + 1));
                    if (next >= 0xDC00 && next <= 0xDFFF) {
                        value = 0x10000 + ((value - 0xD800) << 10) + (next - 0xDC00);
                        ++cp;
                    } else value = 0xFFFD;
                } else value = 0xFFFD;
            }
            if (value == 0xFFFD) document_.notice("notice.documents.doc_characters");
            character(fc);
            const bool reference = note_ < refs_.size() && refs_[note_].cp == cp;
            emit(story, value, reference);
            if (reference) ++note_;
        }
        if (!story.paragraph.content.empty()) finishParagraph(story, paragraph(finalOffset), false);
        finishTable(story);
        if (!story.fields.empty()) document_.notice("notice.documents.doc_fields");
        return std::move(story.blocks);
    }
};

}

Result<Document> readDoc(const std::filesystem::path& path, const ReadOptions& options) {
    try {
        const auto file = take(CompoundFile::open(path, options.stop));
        const auto kind = take(file.kind(options.stop));
        if (kind == CompoundKind::EncryptedPackage) fail("error.documents.legacy_password");
        if (kind != CompoundKind::OldWord) fail(invalid);
        const auto word = take(file.read(u"WordDocument", options.maxXmlBytes, options.stop));
        const auto fib = readFib(word);
        const auto tableName = u16(word, 10) & 0x0200 ? u"1Table" : u"0Table";
        const auto table = take(file.read(tableName, options.maxXmlBytes, options.stop));
        return WordReader(file, word, table, fib, options).read(fib);
    } catch (const Failure& failure) {
        return failure.error;
    } catch (const std::bad_alloc&) {
        return Error{std::string(limit), {}};
    }
}

}
