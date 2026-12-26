#include "markdown_detail.h"

#include "detail.h"
#include "entities.h"
#include "html_detail.h"
#include "shared/strings.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <optional>

namespace mt::formats::detail {

bool isAsciiPunctuation(char letter) {
    return (letter >= '!' && letter <= '/') || (letter >= ':' && letter <= '@') || (letter >= '[' && letter <= '`')
        || (letter >= '{' && letter <= '~');
}

void Inline::append(Inline* child) {
    child->unlink();
    child->parent = this;
    child->previous = last;
    (last ? last->next : first) = child;
    last = child;
}

void Inline::insertAfter(Inline* sibling) {
    sibling->unlink();
    sibling->parent = parent;
    sibling->previous = this;
    sibling->next = next;
    if (next) next->previous = sibling;
    else if (parent) parent->last = sibling;
    next = sibling;
}

void Inline::unlink() {
    if (previous) previous->next = next;
    else if (parent) parent->first = next;
    if (next) next->previous = previous;
    else if (parent) parent->last = previous;
    parent = previous = next = nullptr;
}

std::string normalizeLabel(std::string_view label) {
    const std::string collapsed = collapseSpaces(label);
    const auto wide = utf8ToWide(collapsed);
    if (!wide || wide->empty()) return collapsed;
    std::wstring folded(wide->size(), L'\0');
    const int size = static_cast<int>(wide->size());
    LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, wide->data(), size, folded.data(), size, nullptr, nullptr, 0);
    LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, folded.data(), size, folded.data(), size, nullptr, nullptr, 0);
    return wideToUtf8(folded).value_or(collapsed);
}

std::size_t decodeStrictEntity(std::string_view text, std::size_t position, std::string& output) {
    const std::string_view rest = text.substr(position, 40);
    const std::size_t end = rest.find(';');
    if (end == rest.npos || end < 2) return 0;
    if (rest[1] == '#' && end > 9) return 0;
    std::string decoded;
    if (decodeEntityAt(rest.substr(0, end + 1), 0, false, decoded) != end + 1) return 0;
    output += decoded;
    return end + 1;
}

std::string unescapeMarkdown(std::string_view text) {
    std::string result;
    for (std::size_t position = 0; position < text.size();) {
        if (text[position] == '\\' && position + 1 < text.size() && isAsciiPunctuation(text[position + 1])) {
            result += text[position + 1];
            position += 2;
            continue;
        }
        const std::size_t used = text[position] == '&' ? decodeStrictEntity(text, position, result) : 0;
        if (!used) result += text[position];
        position += std::max<std::size_t>(used, 1);
    }
    return result;
}

std::size_t matchCloseTag(std::string_view text, std::size_t position) {
    std::size_t end = position + 2;
    if (text.substr(position, 2) != "</" || end >= text.size() || !isAlpha(text[end])) return 0;
    while (end < text.size() && (isAlnum(text[end]) || text[end] == '-')) ++end;
    while (end < text.size() && isSpace(text[end])) ++end;
    return end < text.size() && text[end] == '>' ? end + 1 - position : 0;
}

std::size_t matchOpenTag(std::string_view text, std::size_t position) {
    std::size_t end = position + 1;
    if (end >= text.size() || !isAlpha(text[end])) return 0;
    while (end < text.size() && (isAlnum(text[end]) || text[end] == '-')) ++end;
    while (true) {
        const std::size_t before = end;
        while (end < text.size() && isSpace(text[end])) ++end;
        if (end >= text.size()) return 0;
        if (text[end] == '>') return end + 1 - position;
        if (text[end] == '/') return end + 1 < text.size() && text[end + 1] == '>' ? end + 2 - position : 0;
        if (before == end || (!isAlpha(text[end]) && text[end] != '_' && text[end] != ':')) return 0;
        while (end < text.size() && (isAlnum(text[end]) || std::string_view("_.:-").find(text[end]) != std::string_view::npos)) ++end;
        std::size_t value = end;
        while (value < text.size() && isSpace(text[value])) ++value;
        if (value >= text.size() || text[value] != '=') continue;
        ++value;
        while (value < text.size() && isSpace(text[value])) ++value;
        if (value >= text.size()) return 0;
        if (text[value] == '"' || text[value] == '\'') {
            const std::size_t close = text.find(text[value], value + 1);
            if (close == text.npos) return 0;
            end = close + 1;
        } else {
            end = value;
            while (end < text.size() && !isSpace(text[end]) && std::string_view("\"'=<>`").find(text[end]) == std::string_view::npos) ++end;
            if (end == value) return 0;
        }
    }
}

namespace {

constexpr std::size_t maxLabel = 999;

struct CharacterClass {
    bool space = false;
    bool punctuation = false;
};

CharacterClass classify(char32_t code) {
    if (code < 0x80) {
        const char letter = static_cast<char>(code);
        return {isSpace(letter), isAsciiPunctuation(letter)};
    }
    if (code == 0xA0 || code == 0x1680 || (code >= 0x2000 && code <= 0x200A) || code == 0x202F || code == 0x205F || code == 0x3000) return {true, false};
    if (code >= 0x10000) return {false, code >= 0x1F000 && code <= 0x1FAFF};
    const auto unit = static_cast<wchar_t>(code);
    WORD type = 0;
    GetStringTypeW(CT_CTYPE1, &unit, 1, &type);
    const bool symbol = (code >= 0xA1 && code <= 0xBF && code != 0xAA && code != 0xB5 && code != 0xBA) || code == 0xD7 || code == 0xF7
        || (code >= 0x2010 && code <= 0x2BFF);
    return {false, symbol || (type & C1_PUNCT) != 0};
}

char32_t characterBefore(std::string_view text, std::size_t position) {
    if (!position) return U'\n';
    std::size_t start = position - 1;
    while (start && position - start < 4 && (text[start] & 0xC0) == 0x80) --start;
    return readUtf8(text, start).code;
}

std::optional<std::string> parseDestination(std::string_view text, std::size_t& position) {
    std::size_t end = position;
    if (end < text.size() && text[end] == '<') {
        for (++end; end < text.size(); ++end) {
            if (text[end] == '\n' || text[end] == '<') return std::nullopt;
            if (text[end] == '>') {
                const std::string result = unescapeMarkdown(text.substr(position + 1, end - position - 1));
                position = end + 1;
                return result;
            }
            if (text[end] == '\\') ++end;
        }
        return std::nullopt;
    }
    int depth = 0;
    for (; end < text.size(); ++end) {
        const char letter = text[end];
        if (letter == '\\' && end + 1 < text.size() && isAsciiPunctuation(text[end + 1])) {
            ++end;
        } else if (letter == '(') {
            if (++depth > 32) return std::nullopt;
        } else if (letter == ')') {
            if (--depth < 0) break;
        } else if (static_cast<unsigned char>(letter) <= 0x20) {
            break;
        }
    }
    if (depth > 0) return std::nullopt;
    const std::string result = unescapeMarkdown(text.substr(position, end - position));
    position = end;
    return result;
}

std::optional<std::string> parseTitle(std::string_view text, std::size_t& position) {
    if (position >= text.size()) return std::nullopt;
    const char open = text[position];
    if (open != '"' && open != '\'' && open != '(') return std::nullopt;
    const char close = open == '(' ? ')' : open;
    for (std::size_t end = position + 1; end < text.size(); ++end) {
        if (text[end] == '\\') {
            ++end;
        } else if (text[end] == close) {
            const std::string result = unescapeMarkdown(text.substr(position + 1, end - position - 1));
            position = end + 1;
            return result;
        } else if (text[end] == '(' && open == '(') {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::size_t labelLength(std::string_view text, std::size_t position) {
    if (position >= text.size() || text[position] != '[') return 0;
    for (std::size_t end = position + 1; end < text.size() && end - position <= maxLabel + 1; ++end) {
        if (text[end] == '\\') ++end;
        else if (text[end] == '[') return 0;
        else if (text[end] == ']') return end + 1 - position;
    }
    return 0;
}

void skipSpacesAndLine(std::string_view text, std::size_t& position) {
    bool line = false;
    while (position < text.size() && (text[position] == ' ' || text[position] == '\t' || (text[position] == '\n' && !line))) {
        line = line || text[position] == '\n';
        ++position;
    }
}

class InlineParser {
public:
    InlineParser(std::string_view text, const MarkdownReferences& references, const MarkdownOptions& options)
        : text_(text), references_(references), options_(options) {
        tree_.root = make(Inline::Kind::Root);
    }

    InlineTree parse() {
        while (position_ < text_.size()) step();
        processDelimiters(nullptr);
        mergeText();
        if (options_.autolinks) linkAddresses();
        return std::move(tree_);
    }

private:
    struct Delimiter {
        char letter;
        std::size_t count;
        std::size_t original;
        Inline* node;
        bool canOpen;
        bool canClose;
        Delimiter* previous;
        Delimiter* next;
    };

    struct Bracket {
        Inline* node;
        Delimiter* delimiter;
        std::size_t index;
        bool image;
        bool bracketAfter;
    };

    Inline* make(Inline::Kind kind, std::string text = {}) {
        tree_.nodes.push_back({kind, std::move(text)});
        return &tree_.nodes.back();
    }

    Inline* addText(std::string_view text) {
        Inline* node = make(Inline::Kind::Text, std::string(text));
        tree_.root->append(node);
        return node;
    }

    void step() {
        const char letter = text_[position_];
        switch (letter) {
        case '\n': readLineBreak(); return;
        case '\\': readBackslash(); return;
        case '`': readCode(); return;
        case '*':
        case '_': readDelimiter(); return;
        case '~':
            if (options_.strikethrough) {
                readDelimiter();
                return;
            }
            break;
        case '[': openBracket(false); return;
        case '!':
            if (position_ + 1 < text_.size() && text_[position_ + 1] == '[') {
                openBracket(true);
                return;
            }
            break;
        case ']': closeBracket(); return;
        case '<': readAngle(); return;
        case '&': readEntity(); return;
        default: break;
        }
        std::size_t end = text_.find_first_of("\n\\`*_~[]!<&", position_ + 1);
        if (end == text_.npos) end = text_.size();
        addText(text_.substr(position_, end - position_));
        position_ = end;
    }

    void readLineBreak() {
        ++position_;
        Inline* const last = tree_.root->last;
        bool hard = false;
        if (last && last->kind == Inline::Kind::Text && last->text.ends_with(' ')) {
            hard = last->text.ends_with("  ");
            last->text.erase(last->text.find_last_not_of(' ') + 1);
        }
        tree_.root->append(make(hard ? Inline::Kind::HardBreak : Inline::Kind::SoftBreak));
        while (position_ < text_.size() && text_[position_] == ' ') ++position_;
    }

    void readBackslash() {
        ++position_;
        if (position_ < text_.size() && text_[position_] == '\n') {
            tree_.root->append(make(Inline::Kind::HardBreak));
            ++position_;
            while (position_ < text_.size() && text_[position_] == ' ') ++position_;
        } else if (position_ < text_.size() && isAsciiPunctuation(text_[position_])) {
            addText(text_.substr(position_++, 1));
        } else {
            addText("\\");
        }
    }

    void readCode() {
        std::size_t end = position_;
        while (end < text_.size() && text_[end] == '`') ++end;
        const std::size_t length = end - position_;
        if (!ticksScanned_) {
            for (std::size_t scan = end; scan < text_.size();) {
                if (text_[scan] != '`') {
                    ++scan;
                    continue;
                }
                const std::size_t start = scan;
                while (scan < text_.size() && text_[scan] == '`') ++scan;
                lastTicks_[scan - start] = start;
            }
            ticksScanned_ = true;
        }
        const auto last = lastTicks_.find(length);
        if (last == lastTicks_.end() || last->second < end) {
            addText(text_.substr(position_, length));
            position_ = end;
            return;
        }
        std::size_t close = end;
        while (true) {
            close = text_.find('`', close);
            const std::size_t start = close;
            while (close < text_.size() && text_[close] == '`') ++close;
            if (close - start != length) continue;
            std::string code(text_.substr(end, start - end));
            std::replace(code.begin(), code.end(), '\n', ' ');
            if (code.size() > 2 && code.front() == ' ' && code.back() == ' ' && code.find_first_not_of(' ') != code.npos) {
                code = code.substr(1, code.size() - 2);
            }
            tree_.root->append(make(Inline::Kind::Code, std::move(code)));
            position_ = close;
            return;
        }
    }

    void readDelimiter() {
        const char letter = text_[position_];
        const CharacterClass before = classify(characterBefore(text_, position_));
        std::size_t end = position_;
        while (end < text_.size() && text_[end] == letter) ++end;
        const std::size_t count = end - position_;
        const CharacterClass after = classify(end < text_.size() ? readUtf8(text_, end).code : U'\n');
        const bool left = !after.space && (!after.punctuation || before.space || before.punctuation);
        const bool right = !before.space && (!before.punctuation || after.space || after.punctuation);
        bool canOpen = left;
        bool canClose = right;
        if (letter == '_') {
            canOpen = left && (!right || before.punctuation);
            canClose = right && (!left || after.punctuation);
        }
        Inline* const node = addText(text_.substr(position_, count));
        position_ = end;
        if ((!canOpen && !canClose) || (letter == '~' && count > 2)) return;
        delimiters_.push_back({letter, count, count, node, canOpen, canClose, lastDelimiter_, nullptr});
        if (lastDelimiter_) lastDelimiter_->next = &delimiters_.back();
        lastDelimiter_ = &delimiters_.back();
    }

    void remove(Delimiter* delimiter) {
        if (delimiter->previous) delimiter->previous->next = delimiter->next;
        if (delimiter->next) delimiter->next->previous = delimiter->previous;
        else lastDelimiter_ = delimiter->previous;
    }

    void processDelimiters(Delimiter* bottom) {
        std::array<Delimiter*, 18> openersBottom;
        openersBottom.fill(bottom);
        Delimiter* closer = lastDelimiter_;
        while (closer && closer->previous != bottom) closer = closer->previous;
        while (closer) {
            if (!closer->canClose) {
                closer = closer->next;
                continue;
            }
            const std::size_t group = closer->letter == '*' ? 0 : closer->letter == '_' ? 6 : 12;
            const std::size_t slot = group + (closer->letter == '~' ? closer->original : (closer->canOpen ? 3 : 0) + closer->original % 3);
            Delimiter* opener = closer->previous;
            bool found = false;
            while (opener && opener != bottom && opener != openersBottom[slot]) {
                if (opener->letter == closer->letter && opener->canOpen) {
                    const bool odd = closer->letter == '~' ? opener->original != closer->original
                        : (closer->canOpen || opener->canClose) && closer->original % 3 && (opener->original + closer->original) % 3 == 0;
                    if (!odd) {
                        found = true;
                        break;
                    }
                }
                opener = opener->previous;
            }
            Delimiter* const old = closer;
            if (found) {
                const std::size_t used = closer->letter == '~' ? closer->count : closer->count >= 2 && opener->count >= 2 ? 2 : 1;
                Inline* const openNode = opener->node;
                Inline* const closeNode = closer->node;
                opener->count -= used;
                closer->count -= used;
                openNode->text.resize(openNode->text.size() - used);
                closeNode->text.resize(closeNode->text.size() - used);
                Inline* const wrapper = make(closer->letter == '~' ? Inline::Kind::Strike : used == 1 ? Inline::Kind::Emphasis : Inline::Kind::Strong);
                for (Inline* node = openNode->next; node && node != closeNode;) {
                    Inline* const next = node->next;
                    wrapper->append(node);
                    node = next;
                }
                openNode->insertAfter(wrapper);
                if (opener->next != closer) {
                    opener->next = closer;
                    closer->previous = opener;
                }
                if (!opener->count) {
                    openNode->unlink();
                    remove(opener);
                }
                if (!closer->count) {
                    closeNode->unlink();
                    Delimiter* const next = closer->next;
                    remove(closer);
                    closer = next;
                }
            } else {
                closer = closer->next;
                openersBottom[slot] = old->previous;
                if (!old->canOpen) remove(old);
            }
        }
        while (lastDelimiter_ && lastDelimiter_ != bottom) remove(lastDelimiter_);
    }

    void openBracket(bool image) {
        const std::size_t start = position_;
        position_ += image ? 2 : 1;
        Inline* const node = addText(text_.substr(start, position_ - start));
        if (!brackets_.empty()) brackets_.back().bracketAfter = true;
        brackets_.push_back({node, lastDelimiter_, position_, image, false});
    }

    void popBracket() {
        brackets_.pop_back();
        inactiveBelow_ = std::min(inactiveBelow_, brackets_.size());
    }

    std::optional<LinkTarget> readTarget(const Bracket& opener) {
        if (position_ < text_.size() && text_[position_] == '(') {
            std::size_t position = position_ + 1;
            skipSpacesAndLine(text_, position);
            if (auto url = parseDestination(text_, position)) {
                const std::size_t before = position;
                skipSpacesAndLine(text_, position);
                std::string title;
                if (position > before) {
                    if (auto found = parseTitle(text_, position)) title = std::move(*found);
                }
                skipSpacesAndLine(text_, position);
                if (position < text_.size() && text_[position] == ')') {
                    position_ = position + 1;
                    return LinkTarget{std::move(*url), std::move(title)};
                }
            }
        }
        const std::size_t length = labelLength(text_, position_);
        std::string_view label;
        if (length > 2) label = text_.substr(position_ + 1, length - 2);
        else if (!opener.bracketAfter) label = text_.substr(opener.index, position_ - 1 - opener.index);
        if (label.empty() || label.size() > maxLabel) return std::nullopt;
        const auto found = references_.links.find(normalizeLabel(label));
        if (found == references_.links.end()) return std::nullopt;
        const std::size_t cost = found->second.url.size() + found->second.title.size();
        if (cost > references_.expansionLeft) return std::nullopt;
        references_.expansionLeft -= cost;
        position_ += length;
        return found->second;
    }

    void closeBracket() {
        ++position_;
        if (brackets_.empty()) {
            addText("]");
            return;
        }
        const Bracket opener = brackets_.back();
        if (options_.footnotes && !opener.image && !opener.bracketAfter && opener.index < text_.size() && text_[opener.index] == '^') {
            const std::string label = normalizeLabel(text_.substr(opener.index + 1, position_ - opener.index - 2));
            if (references_.footnotes.contains(label)) {
                while (opener.node->next) opener.node->next->unlink();
                while (lastDelimiter_ && lastDelimiter_ != opener.delimiter) remove(lastDelimiter_);
                opener.node->unlink();
                tree_.root->append(make(Inline::Kind::Footnote, label));
                popBracket();
                return;
            }
        }
        if (!opener.image && brackets_.size() <= inactiveBelow_) {
            popBracket();
            addText("]");
            return;
        }
        auto target = readTarget(opener);
        if (!target) {
            popBracket();
            addText("]");
            return;
        }
        Inline* const node = make(opener.image ? Inline::Kind::Image : Inline::Kind::Link);
        node->url = std::move(target->url);
        node->title = std::move(target->title);
        processDelimiters(opener.delimiter);
        while (Inline* const child = opener.node->next) node->append(child);
        tree_.root->append(node);
        opener.node->unlink();
        popBracket();
        if (!opener.image) inactiveBelow_ = brackets_.size();
    }

    bool readAutolink() {
        const std::size_t end = text_.find_first_of(" \n\t<>", position_ + 1);
        if (end == text_.npos || text_[end] != '>') return false;
        const std::string_view address = text_.substr(position_ + 1, end - position_ - 1);
        const std::size_t colon = address.find(':');
        bool link = colon != address.npos && colon >= 2 && colon <= 32 && isAlpha(address[0]);
        for (std::size_t index = 0; link && index < colon; ++index) {
            link = isAlnum(address[index]) || address[index] == '+' || address[index] == '.' || address[index] == '-';
        }
        const bool email = !link && isEmail(address);
        if (!link && !email) return false;
        addLink(std::string(address), (email ? "mailto:" : "") + std::string(address));
        position_ = end + 1;
        return true;
    }

    static bool isEmail(std::string_view text) {
        const std::size_t at = text.find('@');
        if (at == text.npos || !at || at + 1 >= text.size()) return false;
        const auto localLetter = [](char letter) { return isAlnum(letter) || std::string_view(".!#$%&'*+/=?^_`{|}~-").find(letter) != std::string_view::npos; };
        if (!std::all_of(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), localLetter)) return false;
        std::size_t length = 0;
        for (std::size_t index = at + 1; index < text.size(); ++index) {
            if (text[index] == '.') {
                if (!length || text[index - 1] == '-') return false;
                length = 0;
            } else {
                if (!isAlnum(text[index]) && (text[index] != '-' || !length)) return false;
                if (++length > 63) return false;
            }
        }
        return length && text.back() != '-';
    }

    void addLink(std::string text, std::string url) {
        Inline* const node = make(Inline::Kind::Link);
        node->url = std::move(url);
        node->append(make(Inline::Kind::Text, std::move(text)));
        tree_.root->append(node);
    }

    std::size_t matchMarkup() {
        const std::string_view rest = text_.substr(position_);
        const auto until = [&](std::string_view mark, std::size_t from, std::size_t slot) -> std::size_t {
            if (missingMarks_[slot]) return 0;
            const std::size_t end = text_.find(mark, position_ + from);
            if (end == text_.npos) {
                missingMarks_[slot] = true;
                return 0;
            }
            return end + mark.size() - position_;
        };
        if (rest.starts_with("<!--")) {
            if (rest.starts_with("<!-->")) return 5;
            if (rest.starts_with("<!--->")) return 6;
            return until("-->", 4, 0);
        }
        if (rest.starts_with("<?")) return until("?>", 2, 1);
        if (rest.starts_with("<![CDATA[")) return until("]]>", 9, 2);
        if (rest.starts_with("<!") && rest.size() > 2 && isAlpha(rest[2])) return until(">", 2, 3);
        if (const std::size_t length = matchCloseTag(text_, position_)) return length;
        return matchOpenTag(text_, position_);
    }

    void readAngle() {
        if (readAutolink()) return;
        if (const std::size_t length = matchMarkup()) {
            tree_.root->append(make(Inline::Kind::Html, std::string(text_.substr(position_, length))));
            position_ += length;
            return;
        }
        addText("<");
        ++position_;
    }

    void readEntity() {
        std::string decoded;
        const std::size_t used = decodeStrictEntity(text_, position_, decoded);
        addText(used ? std::string_view(decoded) : std::string_view("&"));
        position_ += std::max<std::size_t>(used, 1);
    }

    template<class Visit>
    void walk(Visit visit) {
        Inline* node = tree_.root;
        while (node) {
            if (visit(node) && node->first) {
                node = node->first;
                continue;
            }
            while (node && !node->next) node = node->parent;
            if (node) node = node->next;
        }
    }

    void mergeText() {
        walk([](Inline* node) {
            for (Inline* child = node->first; child; child = child->next) {
                if (child->kind != Inline::Kind::Text) continue;
                while (child->next && child->next->kind == Inline::Kind::Text) {
                    child->text += child->next->text;
                    child->next->unlink();
                }
            }
            return true;
        });
    }

    static std::size_t domainLength(std::string_view text) {
        std::size_t length = 0;
        std::size_t dots = 0;
        while (length < text.size() && (isAlnum(text[length]) || text[length] == '-' || text[length] == '_' || text[length] == '.'
            || static_cast<unsigned char>(text[length]) >= 0x80)) dots += text[length++] == '.';
        return dots ? length : 0;
    }

    static std::size_t addressLength(std::string_view text) {
        std::size_t start = 0;
        if (startsWithNoCase(text, "http://")) start = 7;
        else if (startsWithNoCase(text, "https://")) start = 8;
        else if (startsWithNoCase(text, "ftp://")) start = 6;
        else if (!text.starts_with("www.")) return 0;
        if (!domainLength(text.substr(start))) return 0;
        std::size_t end = 0;
        while (end < text.size() && !isSpace(text[end]) && text[end] != '<') ++end;
        std::ptrdiff_t balance = 0;
        for (const char letter : text.substr(0, end)) balance += letter == '(' ? 1 : letter == ')' ? -1 : 0;
        while (end > start) {
            const char last = text[end - 1];
            if (last == ')' && balance < 0) {
                ++balance;
                --end;
            } else if (std::string_view("?!.,:*_~'\"").find(last) != std::string_view::npos) {
                --end;
            } else if (last == ';') {
                std::size_t mark = end - 1;
                while (mark > start && isAlnum(text[mark - 1])) --mark;
                end = mark > start && text[mark - 1] == '&' ? mark - 1 : end - 1;
            } else if (text.substr(0, end).ends_with("\xC2\xBB") || text.substr(0, end).ends_with("\xC2\xA0")) {
                end -= 2;
            } else {
                break;
            }
        }
        return end;
    }

    void linkText(Inline* node) {
        const std::string text = std::move(node->text);
        node->text.clear();
        std::size_t plain = 0;
        Inline* tail = node;
        const auto flush = [&](std::size_t end) {
            if (end == plain) return;
            Inline* const part = make(Inline::Kind::Text, text.substr(plain, end - plain));
            tail->insertAfter(part);
            tail = part;
        };
        const auto insert = [&](std::size_t start, std::size_t length, std::string prefix) {
            flush(start);
            Inline* const link = make(Inline::Kind::Link);
            link->url = std::move(prefix) + text.substr(start, length);
            link->append(make(Inline::Kind::Text, text.substr(start, length)));
            tail->insertAfter(link);
            tail = link;
            plain = start + length;
        };
        for (std::size_t position = text.find_first_of("hHfFw@"); position != text.npos; position = text.find_first_of("hHfFw@", position)) {
            if (text[position] == '@') {
                std::size_t start = position;
                while (start > plain && (isAlnum(text[start - 1]) || std::string_view(".-_+").find(text[start - 1]) != std::string_view::npos)) --start;
                std::size_t end = position + 1;
                while (end < text.size() && (isAlnum(text[end]) || std::string_view(".-_").find(text[end]) != std::string_view::npos)) ++end;
                while (end > position + 1 && text[end - 1] == '.') --end;
                const std::string_view address = std::string_view(text).substr(start, end - start);
                if (address.find('.', position - start) != address.npos && isEmail(address)) insert(start, end - start, "mailto:");
                position = end;
                continue;
            }
            const char before = position ? text[position - 1] : ' ';
            const bool boundary = isSpace(before) || std::string_view("*_~(\"'").find(before) != std::string_view::npos
                || std::string_view(text).substr(0, position).ends_with("\xC2\xAB");
            const std::size_t length = boundary ? addressLength(std::string_view(text).substr(position)) : 0;
            if (length) insert(position, length, lower(text[position]) == 'w' ? "http://" : "");
            position += std::max<std::size_t>(length, 1);
        }
        flush(text.size());
        node->unlink();
    }

    void linkAddresses() {
        std::vector<Inline*> texts;
        walk([&](Inline* node) {
            if (node->kind == Inline::Kind::Text) texts.push_back(node);
            return node->kind != Inline::Kind::Link;
        });
        for (Inline* node : texts) {
            if (node->text.find("://") != std::string::npos || node->text.find("www.") != std::string::npos || node->text.find('@') != std::string::npos) linkText(node);
        }
    }

    std::string_view text_;
    const MarkdownReferences& references_;
    const MarkdownOptions& options_;
    InlineTree tree_;
    std::size_t position_ = 0;
    std::deque<Delimiter> delimiters_;
    Delimiter* lastDelimiter_ = nullptr;
    std::vector<Bracket> brackets_;
    std::size_t inactiveBelow_ = 0;
    std::map<std::size_t, std::size_t> lastTicks_;
    bool ticksScanned_ = false;
    std::array<bool, 4> missingMarks_{};
};

}

InlineTree parseInlines(std::string_view text, const MarkdownReferences& references, const MarkdownOptions& options) {
    return InlineParser(text, references, options).parse();
}

std::size_t parseReference(std::string_view text, MarkdownReferences& references) {
    const std::size_t length = labelLength(text, 0);
    if (length <= 2 || length >= text.size() || text[length] != ':') return 0;
    const std::string label = normalizeLabel(text.substr(1, length - 2));
    if (label.empty()) return 0;
    std::size_t position = length + 1;
    skipSpacesAndLine(text, position);
    if (position >= text.size()) return 0;
    const std::size_t start = position;
    auto url = parseDestination(text, position);
    if (!url || position == start) return 0;
    const std::size_t afterUrl = position;
    const auto lineEnd = [&](std::size_t from) -> std::size_t {
        while (from < text.size() && (text[from] == ' ' || text[from] == '\t')) ++from;
        if (from == text.size()) return from;
        return text[from] == '\n' ? from + 1 : 0;
    };
    skipSpacesAndLine(text, position);
    std::optional<std::string> title;
    std::size_t end = 0;
    if (position > afterUrl) {
        title = parseTitle(text, position);
        if (title) end = lineEnd(position);
    }
    if (!end) {
        title.reset();
        end = lineEnd(afterUrl);
    }
    if (!end) return 0;
    references.links.try_emplace(label, LinkTarget{std::move(*url), title.value_or("")});
    return end;
}

}
