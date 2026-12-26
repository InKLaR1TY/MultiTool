#include "odt_rtf_common.h"

#include "formats/encoding.h"

#include <array>
#include <map>

namespace mt::documents {
namespace {

using namespace office_formats;
using formats::Encoding;

constexpr std::string_view readKey = "error.documents.read_rtf";
constexpr std::size_t maxGroups = 2048;

enum class Dest { Text, Skip, Fonts, Colors, Styles, Title, Author, Instruction, ListText, Picture, Bookmark, ListTable, LevelText, Overrides };

struct Para {
    Align align = Align::Start;
    double left = 0, right = 0, first = 0, before = 0, after = 0;
    int line = 0;
    bool multiple = false, keep = false, pageBreak = false, table = false;
    int style = -1, outline = -1, level = 0, list = 0;
    std::optional<std::uint32_t> background;
    std::array<Edge, 4> edges;
    int side = -1;
};

struct State {
    Dest dest = Dest::Text;
    TextStyle style;
    Para para;
    int skip = 1;
    int font = -1;
    std::string link;
    bool hidden = false, upr = false;
    std::size_t flow = 0, field = 0;
};

struct CellDef {
    int right = 0;
    bool merged = false, down = false, downFirst = false;
    std::optional<std::uint32_t> background;
    Align vertical = Align::Start;
};

enum class Target { Body, Header, Footer, FirstHeader, FirstFooter, Note };

struct Flow {
    Target target = Target::Body;
    std::size_t note = 0;
    Block paragraph;
    bool started = false;
    std::optional<Block> table;
    std::vector<Cell> cells;
    Cell cell;
    std::vector<CellDef> defs;
    CellDef def;
    bool header = false;
    double height = 0;
    std::map<int, std::pair<std::size_t, std::size_t>> origins;
    std::string marker;
};

struct Field {
    std::string instruction;
};

struct PictureData {
    std::string type;
    formats::Bytes bytes;
    double goalWidth = 0, goalHeight = 0, scaleX = 100, scaleY = 100;
    int hexHigh = -1;
};

struct ListDef {
    int id = 0;
    std::vector<std::pair<int, int>> levels;
};

std::string language(int code) {
    constexpr std::pair<int, std::string_view> known[]{{1049, "ru-RU"}, {1033, "en-US"}, {2057, "en-GB"}, {1058, "uk-UA"}, {1031, "de-DE"},
        {1036, "fr-FR"}, {1034, "es-ES"}, {3082, "es-ES"}, {1040, "it-IT"}, {1045, "pl-PL"}, {1059, "be-BY"}, {1087, "kk-KZ"}, {1029, "cs-CZ"}};
    for (const auto& [id, name] : known) if (id == code) return std::string(name);
    return {};
}

std::optional<Encoding> codepage(int page) {
    switch (page) {
    case 1251: return Encoding::Windows1251;
    case 1252: return Encoding::Windows1252;
    case 1250: return Encoding::Windows1250;
    case 866: return Encoding::Cp866;
    case 437: return Encoding::Cp437;
    case 20866: return Encoding::Koi8R;
    case 21866: return Encoding::Koi8U;
    case 28595: return Encoding::Iso8859_5;
    default: return {};
    }
}

class RtfReader {
public:
    RtfReader(std::string_view data, const ReadOptions& options) : data_(data), options_(options) {
        document_.text.sizePt = 12;
        flows_.emplace_back();
        states_.emplace_back();
    }

    Document read() {
        if (!data_.starts_with("{\\rtf")) fail(std::string(readKey), "header");
        for (position_ = 0; position_ < data_.size();) {
            if ((position_ & 4095) == 0) stop(options_.stop);
            const char letter = data_[position_];
            if (letter == '{') {
                ++position_;
                limit(states_.size() >= maxGroups);
                states_.push_back(states_.back());
                skipCount_ = 0;
            } else if (letter == '}') {
                ++position_;
                close();
                if (states_.empty()) {
                    states_.emplace_back();
                    break;
                }
            } else if (letter == '\\') {
                ++position_;
                control();
            } else if (letter == '\r' || letter == '\n') {
                ++position_;
            } else {
                ++position_;
                byte(static_cast<unsigned char>(letter));
            }
        }
        while (flows_.size() > 1) endFlow();
        finishFlow(flows_.front());
        for (auto& note : document_.notes) {
            if (note.empty() || note.front().content.empty()) continue;
            auto& text = note.front().content.front().text;
            text.erase(0, std::min(text.size(), text.find_first_not_of(' ')));
        }
        if (defaultFont_ >= 0) {
            if (const auto found = fonts_.find(defaultFont_); found != fonts_.end()) document_.text.font = found->second.name;
        }
        return std::move(document_);
    }

private:
    struct Font {
        std::string name;
        std::optional<Encoding> encoding;
    };

    State& state() { return states_.back(); }
    Flow& flow() { return flows_[state().flow]; }

    std::vector<Block>& target(Flow& own) {
        switch (own.target) {
        case Target::Header: return document_.header;
        case Target::Footer: return document_.footer;
        case Target::FirstHeader: return document_.firstHeader;
        case Target::FirstFooter: return document_.firstFooter;
        case Target::Note: return document_.notes[own.note];
        default: return document_.blocks;
        }
    }

    void close() {
        if (states_.empty()) return;
        const State old = states_.back();
        states_.pop_back();
        skipCount_ = 0;
        if (states_.empty()) return;
        const auto& now = states_.back();
        if (old.dest == Dest::Picture && now.dest != Dest::Picture) endPicture(old);
        if (old.dest == Dest::Bookmark && now.dest != Dest::Bookmark && !bookmark_.empty()) {
            Inline part;
            part.kind = Inline::Kind::Anchor;
            part.text = bookmark_.substr(0, 256);
            flows_[now.flow].paragraph.content.push_back(std::move(part));
            bookmark_.clear();
        }
        if (old.dest == Dest::Fonts && now.dest == Dest::Fonts) endFont();
        if (old.flow != now.flow && old.flow == flows_.size() - 1 && old.flow > 0) endFlow();
        if (old.field != now.field && old.field == fields_.size() && !fields_.empty()) fields_.pop_back();
    }

    void endFont() {
        if (fontNumber_ >= 0 && !fontName_.empty()) {
            while (!fontName_.empty() && (fontName_.back() == ';' || fontName_.back() == ' ')) fontName_.pop_back();
            fonts_[fontNumber_].name = fontName_.substr(0, 128);
        }
        fontName_.clear();
    }

    void control() {
        if (position_ >= data_.size()) return;
        const char first = data_[position_];
        if (!formats::detail::isAlpha(first)) {
            ++position_;
            symbol(first);
            return;
        }
        const auto start = position_;
        while (position_ < data_.size() && formats::detail::isAlpha(data_[position_]) && position_ - start < 32) ++position_;
        const auto word = data_.substr(start, position_ - start);
        std::optional<int> parameter;
        const auto digits = position_;
        if (position_ < data_.size() && data_[position_] == '-') ++position_;
        while (position_ < data_.size() && formats::detail::isDigit(data_[position_]) && position_ - digits < 11) ++position_;
        if (position_ > digits && formats::detail::isDigit(data_[position_ - 1])) {
            long long value = 0;
            if (std::from_chars(data_.data() + digits, data_.data() + position_, value).ec != std::errc{}) value = 0;
            parameter = static_cast<int>(std::clamp<long long>(value, -2000000000, 2000000000));
        } else position_ = digits;
        if (position_ < data_.size() && data_[position_] == ' ') ++position_;
        const bool ignorable = ignorable_;
        ignorable_ = false;
        if (word == "bin") {
            const auto size = static_cast<std::size_t>(std::max(0, parameter.value_or(0)));
            const auto end = std::min(data_.size(), position_ + size);
            if (state().dest == Dest::Picture) {
                limit(picture_.bytes.size() + (end - position_) > options_.maxPictureBytes);
                picture_.bytes.insert(picture_.bytes.end(), data_.begin() + static_cast<std::ptrdiff_t>(position_), data_.begin() + static_cast<std::ptrdiff_t>(end));
            }
            position_ = end;
            return;
        }
        if (skipCount_ > 0 && word != "u") {
            --skipCount_;
            return;
        }
        command(word, parameter, ignorable);
    }

    void symbol(char letter) {
        switch (letter) {
        case '\'': {
            if (position_ + 2 > data_.size()) return;
            unsigned value = 0;
            const auto [end, error] = std::from_chars(data_.data() + position_, data_.data() + position_ + 2, value, 16);
            if (error == std::errc{} && end == data_.data() + position_ + 2) {
                position_ += 2;
                byte(static_cast<unsigned char>(value), true);
            }
            return;
        }
        case '*': ignorable_ = true; return;
        case '~': text("\xc2\xa0"); return;
        case '_': text("\xe2\x80\x91"); return;
        case '-': return;
        case '\\': case '{': case '}': byte(static_cast<unsigned char>(letter)); return;
        case '\r': case '\n': endParagraph(); return;
        case '\t': text("\t"); return;
        default: return;
        }
    }

    Encoding encoding() const {
        const auto& own = states_.back();
        if (const auto font = own.font >= 0 ? own.font : defaultFont_; font >= 0) {
            if (const auto found = fonts_.find(font); found != fonts_.end() && found->second.encoding) return *found->second.encoding;
        }
        return ansi_;
    }

    const std::string& decode(unsigned char value, Encoding page) {
        auto& table = tables_[page];
        if (table.empty()) {
            table.resize(256);
            for (unsigned at = 0; at < 256; ++at) {
                const auto single = static_cast<std::uint8_t>(at);
                const auto decoded = formats::decodeText(formats::ByteView(&single, 1), page);
                table[at] = decoded && decoded->invalidSequences == 0 ? decoded->utf8 : std::string("?");
            }
        }
        return table[value];
    }

    void byte(unsigned char value, bool escaped = false) {
        if (skipCount_ > 0) {
            --skipCount_;
            return;
        }
        auto& own = state();
        if (own.dest == Dest::Picture) {
            if (escaped) return;
            int nibble = -1;
            if (value >= '0' && value <= '9') nibble = value - '0';
            else if (value >= 'a' && value <= 'f') nibble = value - 'a' + 10;
            else if (value >= 'A' && value <= 'F') nibble = value - 'A' + 10;
            if (nibble < 0) return;
            if (picture_.hexHigh < 0) picture_.hexHigh = nibble;
            else {
                limit(picture_.bytes.size() >= options_.maxPictureBytes);
                picture_.bytes.push_back(static_cast<std::uint8_t>(picture_.hexHigh << 4 | nibble));
                picture_.hexHigh = -1;
            }
            return;
        }
        if (value < 0x80) {
            const char letter = static_cast<char>(value);
            text(std::string_view(&letter, 1));
        } else {
            text(decode(value, encoding()));
        }
    }

    void text(std::string_view value) {
        auto& own = state();
        switch (own.dest) {
        case Dest::Text:
            if (own.hidden) return;
            add(value);
            return;
        case Dest::Fonts:
            fontName_ += value;
            if (value == ";") endFont();
            return;
        case Dest::Colors:
            if (value == ";") {
                limit(colors_.size() >= 65536);
                colors_.push_back(colorSet_ ? std::optional<std::uint32_t>(color_) : std::nullopt);
                color_ = 0;
                colorSet_ = false;
            }
            return;
        case Dest::Styles:
            if (value == ";") {
                if (styleNumber_ >= 0) headingOf(styleNumber_, styleName_, styleOutline_);
                styleName_.clear();
                styleNumber_ = 0;
                styleOutline_ = -1;
            } else if (styleName_.size() < 256) styleName_ += value;
            return;
        case Dest::Title: if (document_.title.size() < 4096) document_.title += value; return;
        case Dest::Author: if (document_.author.size() < 4096) document_.author += value; return;
        case Dest::Instruction: if (!fields_.empty() && fields_.back().instruction.size() < 8192) fields_.back().instruction += value; return;
        case Dest::ListText: if (flow().marker.size() < 256) flow().marker += value; return;
        case Dest::Bookmark: if (bookmark_.size() < 256) bookmark_ += value; return;
        case Dest::LevelText: if (levelText_.size() < 256) levelText_ += value; return;
        default: return;
        }
    }

    void headingOf(int number, std::string_view name, int outline) {
        int level = outline >= 0 && outline < 6 ? outline + 1 : 0;
        std::string lower(name);
        for (auto& letter : lower) letter = formats::detail::lower(letter);
        for (const std::string_view prefix : {"heading ", "\xd0\x97\xd0\xb0\xd0\xb3\xd0\xbe\xd0\xbb\xd0\xbe\xd0\xb2\xd0\xbe\xd0\xba "}) {
            if (lower.starts_with(prefix)) {
                const auto parsed = integer(std::string_view(lower).substr(prefix.size()), 0);
                if (parsed >= 1 && parsed <= 6) level = parsed;
            }
        }
        if (level > 0) headings_[number] = level;
    }

    void add(std::string_view value) {
        auto& own = state();
        auto& content = flow().paragraph.content;
        flow().started = true;
        if (!content.empty()) {
            auto& last = content.back();
            if (last.kind == Inline::Kind::Text && last.style == own.style && last.link == own.link) {
                limit(last.text.size() > maxContent);
                last.text += value;
                return;
            }
        }
        limit(++nodes_ > maxNodes);
        Inline part;
        part.text = std::string(value);
        part.style = own.style;
        part.link = own.link;
        content.push_back(std::move(part));
    }

    void mark(Inline::Kind kind, std::string value = {}) {
        if (state().hidden || state().dest != Dest::Text) return;
        limit(++nodes_ > maxNodes);
        Inline part;
        part.kind = kind;
        part.style = state().style;
        part.text = std::move(value);
        flow().paragraph.content.push_back(std::move(part));
        flow().started = true;
    }

    void unicode(int value) {
        if (value < 0) value += 65536;
        skipCount_ = 0;
        if (value >= 0xD800 && value <= 0xDBFF) {
            surrogate_ = static_cast<char32_t>(value);
        } else {
            char32_t code = static_cast<char32_t>(value);
            if (value >= 0xDC00 && value <= 0xDFFF) {
                if (!surrogate_) code = 0xFFFD;
                else code = 0x10000 + ((surrogate_ - 0xD800) << 10) + (code - 0xDC00);
            }
            surrogate_ = 0;
            if (state().dest == Dest::Text || state().dest == Dest::ListText || state().dest == Dest::Title || state().dest == Dest::Author ||
                state().dest == Dest::Bookmark || state().dest == Dest::Instruction || state().dest == Dest::Fonts || state().dest == Dest::LevelText) {
                text(utf8(code));
            }
        }
        skipCount_ = std::clamp(state().skip, 0, 16);
    }

    std::optional<std::uint32_t> colorAt(int index) const {
        if (index <= 0 || static_cast<std::size_t>(index) >= colors_.size()) return {};
        return colors_[static_cast<std::size_t>(index)];
    }

    Block makeBlock(Flow& own, const Para& para) {
        Block block = std::move(own.paragraph);
        own.paragraph = {};
        own.started = false;
        block.align = para.align;
        block.leftPt = para.left;
        block.rightPt = para.right;
        block.firstPt = para.first;
        block.beforePt = std::max(0.0, para.before);
        block.afterPt = std::max(0.0, para.after);
        if (para.line != 0) {
            if (para.multiple && para.line > 0) block.lineFactor = std::clamp(para.line / 240.0, 0.1, 10.0);
            else if (para.line > 0) block.minimumLinePt = para.line / 20.0;
            else block.linePt = -para.line / 20.0;
        }
        block.keepWithNext = para.keep;
        block.pageBreakBefore = para.pageBreak;
        block.background = para.background;
        block.edges = para.edges;
        int heading = para.outline >= 0 && para.outline < 6 ? para.outline + 1 : 0;
        if (const auto found = headings_.find(para.style); found != headings_.end() && heading == 0) heading = found->second;
        if (heading > 0) {
            block.kind = Block::Kind::Heading;
            block.level = heading;
        }
        if (para.list > 0 || !own.marker.empty()) item(block, own, para);
        own.marker.clear();
        while (!block.content.empty() && block.content.front().kind == Inline::Kind::Text && block.content.front().text.empty()) block.content.erase(block.content.begin());
        return block;
    }

    void item(Block& block, Flow& own, const Para& para) {
        auto marker = own.marker;
        while (!marker.empty() && (marker.back() == '\t' || marker.back() == ' ')) marker.pop_back();
        while (!marker.empty() && marker.front() == ' ') marker.erase(marker.begin());
        const auto level = static_cast<std::size_t>(std::clamp(para.level, 0, 9));
        const auto list = para.list > 0 ? para.list : 100000;
        std::optional<bool> ordered;
        int start = 1;
        if (const auto found = overrides_.find(para.list); found != overrides_.end()) {
            for (const auto& definition : lists_) {
                if (definition.id != found->second || level >= definition.levels.size()) continue;
                ordered = definition.levels[level].first != 23 && definition.levels[level].first != 255;
                start = definition.levels[level].second;
            }
        }
        if (!ordered) ordered = std::ranges::any_of(marker, [](char letter) { return formats::detail::isAlnum(letter); });
        auto& numbers = counters_[list];
        int number = numbers[level] ? *numbers[level] + 1 : start;
        if (*ordered) {
            const auto last = marker.find_last_of("0123456789");
            if (last != std::string::npos) {
                auto first = last;
                while (first > 0 && formats::detail::isDigit(marker[first - 1])) --first;
                number = integer(std::string_view(marker).substr(first, last - first + 1), number);
            }
        }
        numbers[level] = number;
        for (auto deeper = level + 1; deeper < numbers.size(); ++deeper) numbers[deeper].reset();
        if (marker.empty()) marker = *ordered ? std::to_string(number) + "." : "\xe2\x80\xa2";
        block.item = ListItem{static_cast<int>(level), *ordered, number, marker, static_cast<std::uint32_t>(list)};
    }

    void endParagraph() {
        if (state().dest != Dest::Text) return;
        auto& own = flow();
        const auto& para = state().para;
        if (para.table) {
            own.cell.blocks.push_back(makeBlock(own, para));
            return;
        }
        closeTable(own);
        target(own).push_back(makeBlock(own, para));
    }

    void endCell() {
        auto& own = flow();
        if (own.started || !own.paragraph.content.empty()) own.cell.blocks.push_back(makeBlock(own, state().para));
        limit(own.cells.size() >= maxColumns);
        own.cells.push_back(std::move(own.cell));
        own.cell = {};
    }

    void endRow() {
        auto& own = flow();
        if (own.started) endCell();
        if (!own.table) {
            own.table = Block{};
            own.table->kind = Block::Kind::Table;
            int left = 0;
            for (const auto& def : own.defs) {
                own.table->columnsPt.push_back(std::clamp((def.right - left) / 20.0, 1.0, 4000.0));
                left = def.right;
            }
        }
        auto& table = *own.table;
        Row row;
        row.header = own.header;
        row.heightPt = std::clamp(std::abs(own.height), 0.0, 4000.0);
        int left = 0;
        bool skipped = false;
        for (std::size_t at = 0; at < own.cells.size(); ++at) {
            const CellDef def = at < own.defs.size() ? own.defs[at] : CellDef{};
            auto& cell = own.cells[at];
            cell.background = def.background;
            cell.vertical = def.vertical;
            const bool joined = def.merged && (skipped || !row.cells.empty());
            if (!def.merged) skipped = false;
            if (joined && skipped) {
            } else if (joined) {
                ++row.cells.back().columns;
                for (auto& block : cell.blocks) {
                    if (!block.content.empty()) row.cells.back().blocks.push_back(std::move(block));
                }
            } else if (def.down) {
                if (const auto found = own.origins.find(left); found != own.origins.end() && found->second.first < table.rows.size() &&
                    found->second.second < table.rows[found->second.first].cells.size()) {
                    ++table.rows[found->second.first].cells[found->second.second].rows;
                    skipped = true;
                } else row.cells.push_back(std::move(cell));
            } else {
                if (def.downFirst) own.origins[left] = {table.rows.size(), row.cells.size()};
                else own.origins.erase(left);
                row.cells.push_back(std::move(cell));
            }
            left = def.right;
        }
        own.cells.clear();
        limit(table.rows.size() >= maxNodes);
        table.rows.push_back(std::move(row));
    }

    void closeTable(Flow& own) {
        if (!own.cells.empty() || !own.cell.blocks.empty()) {
            if (!own.cell.blocks.empty()) {
                own.cells.push_back(std::move(own.cell));
                own.cell = {};
            }
            const auto saved = own.started;
            own.started = false;
            const auto flowIndex = static_cast<std::size_t>(&own - flows_.data());
            const auto current = state().flow;
            state().flow = flowIndex;
            endRow();
            state().flow = current;
            own.started = saved;
        }
        if (own.table) {
            target(own).push_back(std::move(*own.table));
            own.table.reset();
            own.origins.clear();
        }
    }

    void finishFlow(Flow& own) {
        if (own.started || !own.paragraph.content.empty()) {
            const Para para;
            if (own.table && !own.cells.empty()) own.cell.blocks.push_back(makeBlock(own, para));
            else {
                closeTable(own);
                target(own).push_back(makeBlock(own, para));
            }
        }
        closeTable(own);
    }

    void endFlow() {
        finishFlow(flows_.back());
        flows_.pop_back();
    }

    void beginFlow(Target kind) {
        limit(flows_.size() >= maxDepth);
        Flow own;
        own.target = kind;
        if (kind == Target::Note) {
            limit(document_.notes.size() >= maxNodes);
            document_.notes.emplace_back();
            own.note = document_.notes.size() - 1;
            Inline part;
            part.kind = Inline::Kind::Note;
            part.index = own.note;
            part.style = state().style;
            flow().paragraph.content.push_back(std::move(part));
            flow().started = true;
        }
        flows_.push_back(std::move(own));
        auto& now = state();
        now.flow = flows_.size() - 1;
        now.dest = Dest::Text;
        now.para = {};
        now.style = {};
        now.link.clear();
    }

    void beginField() {
        limit(fields_.size() >= maxDepth);
        fields_.emplace_back();
        state().field = fields_.size();
    }

    void fieldResult() {
        auto& own = state();
        own.dest = Dest::Text;
        if (fields_.empty() || own.field != fields_.size()) return;
        std::string_view instruction = fields_.back().instruction;
        while (!instruction.empty() && formats::detail::isSpace(instruction.front())) instruction.remove_prefix(1);
        const auto name = instruction.substr(0, instruction.find_first_of(" \\"));
        std::string upper(name);
        for (auto& letter : upper) if (letter >= 'a' && letter <= 'z') letter = static_cast<char>(letter - 32);
        if (upper == "HYPERLINK") {
            const auto quoted = [&](std::size_t from) -> std::string {
                const auto open = instruction.find('"', from);
                if (open == instruction.npos) return {};
                const auto end = instruction.find('"', open + 1);
                return std::string(instruction.substr(open + 1, end == instruction.npos ? end : end - open - 1));
            };
            std::string address;
            if (const auto local = instruction.find("\\l"); local != instruction.npos) address = "#" + quoted(local);
            else address = quoted(name.size());
            if (safeLink(address)) own.link = address;
            else if (!address.empty()) document_.notice("notice.documents.lost_links");
        } else if (upper == "PAGE") {
            mark(Inline::Kind::PageNumber, "1");
            own.dest = Dest::Skip;
        } else if (upper == "NUMPAGES" || upper == "SECTIONPAGES") {
            mark(Inline::Kind::PageCount, "1");
            own.dest = Dest::Skip;
        }
    }

    void endPicture(const State& old) {
        auto picture = std::move(picture_);
        picture_ = {};
        if (old.dest != Dest::Picture || old.hidden || picture.bytes.empty()) return;
        if (picture.type == "dib") {
            formats::Bytes file{'B', 'M'};
            const auto total = static_cast<std::uint32_t>(picture.bytes.size() + 14);
            formats::detail::append(file, total);
            formats::detail::append(file, std::uint32_t{0});
            std::uint32_t offset = 14;
            if (picture.bytes.size() >= 40) {
                offset += formats::detail::load32(picture.bytes.data());
                const auto bits = formats::detail::load16(picture.bytes.data() + 14);
                const auto used = formats::detail::load32(picture.bytes.data() + 32);
                if (bits <= 8) offset += 4 * (used ? used : (1u << bits));
            }
            formats::detail::append(file, offset);
            file.insert(file.end(), picture.bytes.begin(), picture.bytes.end());
            picture.bytes = std::move(file);
        }
        const auto type = pictureType(picture.bytes);
        if (type.empty()) {
            document_.notice("notice.documents.broken_picture");
            return;
        }
        if (document_.pictures.size() >= maxPictures || pictureBytes_ + picture.bytes.size() > options_.maxPicturesBytes) {
            document_.notice("notice.documents.large_picture");
            return;
        }
        pictureBytes_ += picture.bytes.size();
        const auto index = document_.addPicture({"image" + std::to_string(document_.pictures.size() + 1) + "." + imageExtension(type), type, std::move(picture.bytes)});
        Inline part;
        part.kind = Inline::Kind::Image;
        part.index = index;
        part.link = states_.back().link;
        part.widthPt = std::clamp(picture.goalWidth / 20 * picture.scaleX / 100, 0.0, 4000.0);
        part.heightPt = std::clamp(picture.goalHeight / 20 * picture.scaleY / 100, 0.0, 4000.0);
        flows_[states_.back().flow].paragraph.content.push_back(std::move(part));
        flows_[states_.back().flow].started = true;
    }

    void destination(Dest dest) { state().dest = dest; }

    void command(std::string_view word, std::optional<int> parameter, bool ignorable) {
        auto& own = state();
        const int value = parameter.value_or(1);
        const bool on = value != 0;
        const double twips = parameter.value_or(0) / 20.0;
        if (own.dest == Dest::Skip) {
            if (word == "ud" && own.upr) own.dest = Dest::Text;
            return;
        }
        if (own.dest == Dest::Fonts) {
            if (word == "f") {
                endFont();
                fontNumber_ = value;
            } else if (word == "fcharset") {
                std::optional<Encoding> page;
                if (value == 204) page = Encoding::Windows1251;
                else if (value == 238) page = Encoding::Windows1250;
                else if (value == 255) page = Encoding::Cp437;
                else if (value == 0 || value == 1 || value == 2) page.reset();
                else if (value == 128 || value == 129 || value == 134 || value == 136) document_.notice("notice.documents.lost_encoding");
                fonts_[fontNumber_].encoding = page;
            } else if (word == "cpg") {
                if (const auto page = codepage(value)) fonts_[fontNumber_].encoding = page;
            } else if (ignorable || word == "panose" || word == "falt") destination(Dest::Skip);
            return;
        }
        if (own.dest == Dest::Colors) {
            if (word == "red") color_ = (color_ & 0x00FFFF) | static_cast<std::uint32_t>(std::clamp(value, 0, 255)) << 16;
            else if (word == "green") color_ = (color_ & 0xFF00FF) | static_cast<std::uint32_t>(std::clamp(value, 0, 255)) << 8;
            else if (word == "blue") color_ = (color_ & 0xFFFF00) | static_cast<std::uint32_t>(std::clamp(value, 0, 255));
            else return;
            colorSet_ = true;
            return;
        }
        if (own.dest == Dest::Styles) {
            if (word == "s") styleNumber_ = value;
            else if (word == "cs" || word == "ds" || word == "ts") styleNumber_ = -1;
            else if (word == "outlinelevel") styleOutline_ = value;
            else if (ignorable) destination(Dest::Skip);
            return;
        }
        if (own.dest == Dest::ListTable || own.dest == Dest::Overrides || own.dest == Dest::LevelText) {
            if (word == "list" && own.dest == Dest::ListTable) lists_.emplace_back();
            else if (word == "listlevel" && !lists_.empty()) lists_.back().levels.emplace_back(0, 1);
            else if ((word == "levelnfc" || word == "levelnfcn") && !lists_.empty() && !lists_.back().levels.empty()) lists_.back().levels.back().first = value;
            else if (word == "levelstartat" && !lists_.empty() && !lists_.back().levels.empty()) lists_.back().levels.back().second = std::clamp(value, -999999, 999999);
            else if (word == "listid" && own.dest == Dest::ListTable && !lists_.empty()) lists_.back().id = value;
            else if (word == "listoverride") overrideId_ = 0;
            else if (word == "listid" && own.dest == Dest::Overrides) overrideId_ = value;
            else if (word == "ls" && own.dest == Dest::Overrides) overrides_[value] = overrideId_;
            else if (word == "leveltext") destination(Dest::LevelText);
            else if (word == "u") unicode(value);
            else if (ignorable || word == "levelnumbers" || word == "listname") destination(Dest::Skip);
            return;
        }
        if (own.dest == Dest::Picture) {
            if (word == "pngblip") picture_.type = "png";
            else if (word == "jpegblip") picture_.type = "jpeg";
            else if (word == "emfblip") picture_.type = "emf";
            else if (word == "wmetafile") picture_.type = "wmf";
            else if (word == "dibitmap" || word == "wbitmap") picture_.type = "dib";
            else if (word == "picwgoal") picture_.goalWidth = std::max(0, value);
            else if (word == "pichgoal") picture_.goalHeight = std::max(0, value);
            else if (word == "picscalex") picture_.scaleX = std::clamp(value, 1, 1000);
            else if (word == "picscaley") picture_.scaleY = std::clamp(value, 1, 1000);
            else if (ignorable || word == "blipuid" || word == "picprop") destination(Dest::Skip);
            return;
        }
        if (own.dest == Dest::Instruction || own.dest == Dest::Title || own.dest == Dest::Author || own.dest == Dest::ListText ||
            own.dest == Dest::Bookmark) {
            if (word == "u") unicode(value);
            else if (word == "uc") own.skip = value;
            else if (word == "tab" && own.dest == Dest::ListText) text("\t");
            else if (word == "f") own.font = value;
            else if (ignorable) destination(Dest::Skip);
            else if (word == "fldrslt" && own.dest == Dest::Instruction) fieldResult();
            return;
        }

        if (word == "rtf" || word == "ansi") return;
        if (word == "ansicpg") { if (const auto page = codepage(value)) ansi_ = *page; return; }
        if (word == "deff") { defaultFont_ = value; return; }
        if (word == "deflang" || word == "deflangfe") { if (document_.language.empty()) document_.language = language(value); return; }
        if (word == "fonttbl") return destination(Dest::Fonts);
        if (word == "colortbl") {
            colors_.clear();
            return destination(Dest::Colors);
        }
        if (word == "stylesheet") return destination(Dest::Styles);
        if (word == "info") return;
        if (word == "title") return destination(Dest::Title);
        if (word == "author") return destination(Dest::Author);
        if (word == "listtable") return destination(Dest::ListTable);
        if (word == "listoverridetable") return destination(Dest::Overrides);
        if (word == "listtext" || word == "pntext") {
            flow().marker.clear();
            return destination(Dest::ListText);
        }
        if (word == "pict") {
            picture_ = {};
            if (document_.pictures.size() >= maxPictures) return destination(Dest::Skip);
            return destination(Dest::Picture);
        }
        if (word == "shppict" || word == "shp" || word == "shprslt" || word == "mmathPict") return;
        if (word == "shpinst") document_.notice("notice.documents.lost_shapes");
        if (word == "nonshppict" || word == "shpinst") return destination(Dest::Skip);
        if (word == "deleted") {
            if (value != 0) destination(Dest::Skip);
            return;
        }
        if (word == "mmath" || word == "mmathPr") {
            document_.notice("notice.documents.lost_formulas");
            return destination(Dest::Skip);
        }
        if (word == "field") return beginField();
        if (word == "fldinst") return destination(Dest::Instruction);
        if (word == "fldrslt") return fieldResult();
        if (word == "bkmkstart") {
            bookmark_.clear();
            return destination(Dest::Bookmark);
        }
        if (word == "upr") {
            own.upr = true;
            return destination(Dest::Skip);
        }
        if (word == "footnote") return beginFlow(Target::Note);
        if (word == "header" || word == "headerr") return beginFlow(Target::Header);
        if (word == "footer" || word == "footerr") return beginFlow(Target::Footer);
        if (word == "headerf") return beginFlow(Target::FirstHeader);
        if (word == "footerf") return beginFlow(Target::FirstFooter);
        if (word == "headerl" || word == "footerl") {
            document_.notice("notice.documents.lost_even_pages");
            return destination(Dest::Skip);
        }
        if (word == "annotation" || word == "atnid" || word == "atnauthor") {
            document_.notice("notice.documents.lost_comments");
            return destination(Dest::Skip);
        }
        if (word == "object") document_.notice("notice.documents.embedded_part");
        if (word == "object" || word == "result") return;
        if (word == "objdata" || word == "objclass" || word == "filetbl" || word == "revtbl" || word == "rsidtbl" || word == "generator" ||
            word == "xmlnstbl" || word == "themedata" || word == "colorschememapping" || word == "latentstyles" || word == "datastore" ||
            word == "pn" || word == "pnseclvl" || word == "txe" || word == "private" || word == "xe" || word == "tc" || word == "bkmkend" ||
            word == "ftnsep" || word == "ftnsepc" || word == "aftnsep" || word == "aftnsepc" || word == "operator" || word == "company" ||
            word == "subject" || word == "keywords" || word == "comment" || word == "doccomm" || word == "creatim" || word == "revtim" ||
            word == "printim" || word == "buptim" || word == "userprops" || word == "nesttableprops" || word == "fldtype" || word == "sp" ||
            word == "pgdsctbl" || word == "listpicture" || word == "wgrffmtfilter" || word == "defchp" || word == "defpap") return destination(Dest::Skip);

        auto& style = own.style;
        auto& para = own.para;
        if (word == "plain") {
            style = {};
            own.font = -1;
            own.hidden = false;
        } else if (word == "b") style.bold = on;
        else if (word == "i") style.italic = on;
        else if (word == "strike" || word == "striked") style.strike = on;
        else if (word == "scaps") style.smallCaps = on;
        else if (word == "ul" || word == "uld" || word == "uldb" || word == "ulw" || word == "ulwave" || word == "uldash" || word == "ulth") style.underline = on;
        else if (word == "ulnone") style.underline = false;
        else if (word == "super" || word == "up") style.script = on ? Script::Superscript : Script::None;
        else if (word == "sub" || word == "dn") style.script = on ? Script::Subscript : Script::None;
        else if (word == "nosupersub") style.script = Script::None;
        else if (word == "fs") style.sizePt = std::clamp(value / 2.0, 1.0, 1000.0);
        else if (word == "f") {
            own.font = value;
            const auto found = fonts_.find(value);
            style.font = value == defaultFont_ || found == fonts_.end() ? std::string() : found->second.name;
        } else if (word == "cf") style.color = colorAt(value);
        else if (word == "cb" || word == "highlight" || word == "chcbpat") style.background = colorAt(value);
        else if (word == "v") own.hidden = on;
        else if (word == "uc") own.skip = value;
        else if (word == "u") unicode(value);
        else if (word == "pard") para = {};
        else if (word == "s") para.style = value;
        else if (word == "outlinelevel") para.outline = value;
        else if (word == "ql") para.align = Align::Start;
        else if (word == "qc") para.align = Align::Center;
        else if (word == "qr") para.align = Align::End;
        else if (word == "qj" || word == "qd") para.align = Align::Justify;
        else if (word == "li" || word == "lin") para.left = bounded(twips);
        else if (word == "ri" || word == "rin") para.right = bounded(twips);
        else if (word == "fi") para.first = bounded(twips);
        else if (word == "sb") para.before = bounded(twips);
        else if (word == "sa") para.after = bounded(twips);
        else if (word == "sl") para.line = std::clamp(parameter.value_or(0), -31680, 31680);
        else if (word == "slmult") para.multiple = on;
        else if (word == "keepn") para.keep = true;
        else if (word == "pagebb") para.pageBreak = true;
        else if (word == "intbl") para.table = true;
        else if (word == "itap") {
            para.table = value > 0;
            if (value > 1) document_.notice("notice.documents.lost_nested_tables");
        } else if (word == "ls") para.list = value;
        else if (word == "ilvl") para.level = value;
        else if (word == "cbpat") para.background = colorAt(value);
        else if (word == "brdrt") para.side = 0;
        else if (word == "brdrr") para.side = 1;
        else if (word == "brdrb") para.side = 2;
        else if (word == "brdrl") para.side = 3;
        else if (word == "box") para.side = 4;
        else if (word.starts_with("clbrdr") || word.starts_with("trbrdr")) para.side = -1;
        else if (word == "brdrw" || word == "brdrcf" || word == "brsp" || (word.starts_with("brdr") && word.size() > 4)) border(para, word, value);
        else if (word == "par") endParagraph();
        else if (word == "sect") { if (flow().started) endParagraph(); }
        else if (word == "line") mark(Inline::Kind::LineBreak);
        else if (word == "page") mark(Inline::Kind::PageBreak);
        else if (word == "tab") text("\t");
        else if (word == "emdash") text("\xe2\x80\x94");
        else if (word == "endash") text("\xe2\x80\x93");
        else if (word == "bullet") text("\xe2\x80\xa2");
        else if (word == "lquote") text("\xe2\x80\x98");
        else if (word == "rquote") text("\xe2\x80\x99");
        else if (word == "ldblquote") text("\xe2\x80\x9c");
        else if (word == "rdblquote") text("\xe2\x80\x9d");
        else if (word == "emspace") text("\xe2\x80\x83");
        else if (word == "enspace") text("\xe2\x80\x82");
        else if (word == "qmspace") text("\xe2\x80\x85");
        else if (word == "zwj") text("\xe2\x80\x8d");
        else if (word == "zwnj") text("\xe2\x80\x8c");
        else if (word == "chpgn") mark(Inline::Kind::PageNumber, "1");
        else if (word == "trowd") {
            auto& own2 = flow();
            own2.defs.clear();
            own2.def = {};
            own2.header = false;
            own2.height = 0;
        } else if (word == "cellx") {
            auto& own2 = flow();
            own2.def.right = std::clamp(parameter.value_or(0), -31680, 63360);
            limit(own2.defs.size() >= maxColumns);
            own2.defs.push_back(own2.def);
            own2.def = {};
        } else if (word == "clmrg") flow().def.merged = true;
        else if (word == "clvmgf") flow().def.downFirst = true;
        else if (word == "clvmrg") flow().def.down = true;
        else if (word == "clcbpat") flow().def.background = colorAt(value);
        else if (word == "clvertalc") flow().def.vertical = Align::Center;
        else if (word == "clvertalb") flow().def.vertical = Align::End;
        else if (word == "trhdr") flow().header = true;
        else if (word == "trrh") flow().height = twips;
        else if (word == "cell" || word == "nestcell") endCell();
        else if (word == "row" || word == "nestrow") endRow();
        else if (word == "paperw" || word == "pgwsxn") document_.page.widthPt = std::clamp(twips, 36.0, 20000.0);
        else if (word == "paperh" || word == "pghsxn") document_.page.heightPt = std::clamp(twips, 36.0, 20000.0);
        else if (word == "margl" || word == "marglsxn") document_.page.leftPt = std::clamp(twips, 0.0, 5000.0);
        else if (word == "margr" || word == "margrsxn") document_.page.rightPt = std::clamp(twips, 0.0, 5000.0);
        else if (word == "margt" || word == "margtsxn") document_.page.topPt = std::clamp(twips, 0.0, 5000.0);
        else if (word == "margb" || word == "margbsxn") document_.page.bottomPt = std::clamp(twips, 0.0, 5000.0);
        else if (word == "headery") document_.page.headerPt = std::clamp(twips, 0.0, 5000.0);
        else if (word == "footery") document_.page.footerPt = std::clamp(twips, 0.0, 5000.0);
        else if (word == "titlepg") document_.page.ownFirst = true;
        else if (word == "pgnstarts") pageStart_ = std::clamp(value, 0, 999999);
        else if (word == "pgnrestart") document_.page.firstNumber = pageStart_;
        else if (word == "chftn") return;
        else if (ignorable) destination(Dest::Skip);
        if (word == "pgnstarts" && document_.page.firstNumber) document_.page.firstNumber = pageStart_;
    }

    void border(Para& para, std::string_view word, int value) {
        if (para.side < 0) return;
        const auto apply = [&](Edge& edge) {
            if (word == "brdrw") edge.widthPt = std::clamp(value / 20.0, 0.0, 12.0);
            else if (word == "brdrcf") edge.color = colorAt(value).value_or(0);
            else if (word == "brsp") edge.spacePt = std::clamp(value / 20.0, 0.0, 31.0);
            else if (word == "brdrnone" || word == "brdrnil") edge.widthPt = 0;
            else if (edge.widthPt <= 0) edge.widthPt = 0.5;
        };
        if (para.side == 4) for (auto& edge : para.edges) apply(edge);
        else apply(para.edges[static_cast<std::size_t>(para.side)]);
    }

    std::string_view data_;
    const ReadOptions& options_;
    Document document_;
    std::vector<State> states_;
    std::vector<Flow> flows_;
    std::vector<Field> fields_;
    std::map<int, Font> fonts_;
    std::vector<std::optional<std::uint32_t>> colors_;
    std::map<int, int> headings_, overrides_;
    std::vector<ListDef> lists_;
    std::map<int, std::array<std::optional<int>, 10>> counters_;
    std::map<Encoding, std::vector<std::string>> tables_;
    PictureData picture_;
    std::string fontName_, styleName_, bookmark_, levelText_;
    std::size_t position_ = 0, nodes_ = 0;
    std::uint64_t pictureBytes_ = 0;
    Encoding ansi_ = Encoding::Windows1252;
    std::uint32_t color_ = 0;
    char32_t surrogate_ = 0;
    int fontNumber_ = -1, defaultFont_ = -1, styleNumber_ = -1, styleOutline_ = -1, overrideId_ = 0, skipCount_ = 0, pageStart_ = 1;
    bool colorSet_ = false, ignorable_ = false;
};

}

Result<Document> readRtf(const std::filesystem::path& input, const ReadOptions& options) {
    try {
        stop(options.stop);
        const auto bytes = take(formats::readFileBytes(input, maxContent), readKey);
        return RtfReader(formats::asText(bytes), options).read();
    } catch (Failure& failure) {
        return std::move(failure.error);
    } catch (const std::bad_alloc&) {
        return Error{"error.documents.odt_rtf_limit", {}};
    }
}

}
