#include "html_detail.h"

#include "detail.h"
#include "entities.h"

#include <algorithm>

namespace mt::formats {

namespace {

constexpr std::size_t maxAttributes = 1000;

std::string lowerCase(std::string_view text) {
    std::string result(text);
    for (char& letter : result) letter = detail::lower(letter);
    return result;
}

std::string cleanText(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t position = 0; position < text.size(); ++position) {
        const char letter = text[position];
        if (letter == '\r') {
            result += '\n';
            if (position + 1 < text.size() && text[position + 1] == '\n') ++position;
        } else if (letter == '\0') {
            result += "\xEF\xBF\xBD";
        } else {
            result += letter;
        }
    }
    return result;
}

}

void HtmlTokenizer::addText(std::string_view raw, bool entities) {
    const bool plain = raw.find_first_of(std::string_view("\r\0", 2)) == raw.npos;
    const std::string cleaned = plain ? std::string{} : cleanText(raw);
    const std::string_view text = plain ? raw : std::string_view(cleaned);
    if (entities) token_.text += detail::decodeHtmlText(text, false);
    else token_.text += text;
}

void HtmlTokenizer::readAttribute() {
    const std::size_t start = position_;
    if (html_[position_] == '=') ++position_;
    while (position_ < html_.size() && !detail::isSpace(html_[position_]) && html_[position_] != '=' && html_[position_] != '>'
        && html_[position_] != '/') ++position_;
    HtmlAttribute attribute{lowerCase(html_.substr(start, position_ - start)), {}};
    std::size_t next = position_;
    while (next < html_.size() && detail::isSpace(html_[next])) ++next;
    if (next < html_.size() && html_[next] == '=') {
        position_ = next + 1;
        while (position_ < html_.size() && detail::isSpace(html_[position_])) ++position_;
        if (position_ >= html_.size()) return;
        const char quote = html_[position_];
        std::string_view raw;
        if (quote == '"' || quote == '\'') {
            const std::size_t end = html_.find(quote, position_ + 1);
            if (end == html_.npos) {
                position_ = html_.size();
                return;
            }
            raw = html_.substr(position_ + 1, end - position_ - 1);
            position_ = end + 1;
        } else {
            const std::size_t valueStart = position_;
            while (position_ < html_.size() && !detail::isSpace(html_[position_]) && html_[position_] != '>') ++position_;
            raw = html_.substr(valueStart, position_ - valueStart);
        }
        attribute.value = detail::decodeHtmlText(cleanText(raw), true);
    }
    if (token_.attributes.size() >= maxAttributes) return;
    const bool known = std::any_of(token_.attributes.begin(), token_.attributes.end(),
        [&](const HtmlAttribute& other) { return other.name == attribute.name; });
    if (!known) token_.attributes.push_back(std::move(attribute));
}

bool HtmlTokenizer::readTag(bool closing) {
    position_ += closing ? 2 : 1;
    const std::size_t start = position_;
    while (position_ < html_.size() && !detail::isSpace(html_[position_]) && html_[position_] != '/' && html_[position_] != '>') ++position_;
    token_.name = lowerCase(html_.substr(start, position_ - start));
    while (position_ < html_.size()) {
        const char letter = html_[position_];
        if (letter == '>') {
            ++position_;
            token_.kind = closing ? HtmlTokenKind::EndTag : HtmlTokenKind::StartTag;
            if (closing) token_.attributes.clear();
            else if (detail::isRawTextElement(token_.name) || token_.name == "title" || token_.name == "textarea") rawName_ = token_.name;
            return true;
        }
        if (detail::isSpace(letter)) {
            ++position_;
        } else if (letter == '/') {
            ++position_;
            token_.selfClosing = position_ < html_.size() && html_[position_] == '>';
        } else {
            readAttribute();
        }
    }
    return false;
}

void HtmlTokenizer::readMarkup() {
    const std::string_view rest = html_.substr(position_);
    token_.kind = HtmlTokenKind::Comment;
    if (rest.starts_with("<!--")) {
        if (rest.starts_with("<!-->") || rest.starts_with("<!--->")) {
            position_ += rest[4] == '>' ? 5 : 6;
            return;
        }
        std::size_t end = rest.find("--", 4);
        while (end != rest.npos && end + 2 < rest.size() && rest[end + 2] != '>' && !rest.substr(end + 2).starts_with("!>")) {
            end = rest.find("--", end + 1);
        }
        if (end == rest.npos || end + 2 >= rest.size()) {
            token_.text = cleanText(rest.substr(4));
            position_ = html_.size();
            return;
        }
        token_.text = cleanText(rest.substr(4, end - 4));
        position_ += end + (rest[end + 2] == '>' ? 3 : 4);
        return;
    }
    const std::size_t end = rest.find('>');
    const std::size_t length = end == rest.npos ? rest.size() : end;
    if (detail::startsWithNoCase(rest, "<!doctype")) {
        token_.kind = HtmlTokenKind::Doctype;
        token_.text = detail::collapseSpaces(cleanText(rest.substr(9, length - 9)));
    } else {
        const std::size_t skipped = rest[1] == '?' ? 1 : 2;
        token_.text = cleanText(rest.substr(skipped, length - skipped));
    }
    position_ += end == rest.npos ? rest.size() : end + 1;
}

void HtmlTokenizer::readRawText() {
    const std::string name = std::move(rawName_);
    rawName_.clear();
    std::size_t end = name == "plaintext" ? html_.npos : html_.find("</", position_);
    while (end != html_.npos) {
        const std::string_view tail = html_.substr(end + 2);
        if (detail::startsWithNoCase(tail, name) && (tail.size() == name.size() || detail::isSpace(tail[name.size()])
            || tail[name.size()] == '/' || tail[name.size()] == '>')) break;
        end = html_.find("</", end + 2);
    }
    const std::size_t stop = end == html_.npos ? html_.size() : end;
    addText(html_.substr(position_, stop - position_), name == "title" || name == "textarea");
    position_ = stop;
    token_.kind = HtmlTokenKind::Text;
}

const HtmlToken& HtmlTokenizer::next() {
    token_ = {};
    if (!rawName_.empty()) {
        readRawText();
        if (!token_.text.empty()) return token_;
    }
    while (position_ < html_.size()) {
        std::size_t mark = position_;
        while (true) {
            mark = html_.find('<', mark);
            if (mark == html_.npos || mark + 1 >= html_.size()) {
                mark = html_.size();
                break;
            }
            const char next = html_[mark + 1];
            if (detail::isAlpha(next) || next == '!' || next == '?' || (next == '/' && mark + 2 < html_.size() && html_[mark + 2] != ' ')) break;
            ++mark;
        }
        if (mark > position_) {
            token_.kind = HtmlTokenKind::Text;
            addText(html_.substr(position_, mark - position_), true);
            position_ = mark;
            return token_;
        }
        const char next = html_[position_ + 1];
        if (next == '!' || next == '?') {
            readMarkup();
            return token_;
        }
        if (next == '/' && !detail::isAlpha(html_[position_ + 2])) {
            if (html_[position_ + 2] == '>') position_ += 3;
            else readMarkup();
            if (token_.kind == HtmlTokenKind::Comment) return token_;
            continue;
        }
        if (readTag(next == '/')) return token_;
        token_ = {};
    }
    token_ = {};
    return token_;
}

}
