#include "html_detail.h"

#include "detail.h"

#include <algorithm>
#include <map>
#include <set>

namespace mt::formats {

namespace detail {

bool oneOf(std::string_view name, std::initializer_list<std::string_view> names) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

bool isVoidElement(std::string_view name) {
    return oneOf(name, {"area", "base", "basefont", "bgsound", "br", "col", "embed", "frame", "hr", "img", "input", "keygen", "link",
        "meta", "param", "source", "track", "wbr"});
}

bool isRawTextElement(std::string_view name) {
    return oneOf(name, {"script", "style", "xmp", "iframe", "noembed", "noframes", "plaintext"});
}

bool isHeading(std::string_view name) {
    return name.size() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6';
}

bool isBlockElement(std::string_view name) {
    return isHeading(name) || oneOf(name, {"address", "article", "aside", "blockquote", "body", "caption", "center", "dd", "details",
        "dialog", "dir", "div", "dl", "dt", "fieldset", "figcaption", "figure", "footer", "form", "header", "hgroup", "hr", "html", "legend",
        "li", "listing", "main", "menu", "nav", "ol", "p", "plaintext", "pre", "section", "summary", "table", "tbody", "td", "tfoot", "th",
        "thead", "tr", "ul", "xmp"});
}

bool isHidden(const HtmlNode& node) {
    if (node.kind != HtmlNode::Kind::Element) return node.kind == HtmlNode::Kind::Comment || node.kind == HtmlNode::Kind::Doctype;
    if (oneOf(node.name, {"head", "script", "style", "template", "iframe", "object", "noembed", "noframes", "title", "select", "textarea",
            "datalist", "canvas", "audio", "video", "svg", "math"})) return true;
    if (node.attribute("hidden")) return true;
    const auto style = node.attribute("style");
    if (!style || style->find(':') == style->npos) return false;
    std::string compact;
    for (const char letter : *style) {
        if (!isSpace(letter)) compact += lower(letter);
    }
    return compact.find("display:none") != compact.npos || compact.find("visibility:hidden") != compact.npos;
}

std::string collapseSpaces(std::string_view text) {
    std::string result;
    for (const char letter : text) {
        if (!isSpace(letter)) result += letter;
        else if (!result.empty() && result.back() != ' ') result += ' ';
    }
    if (result.ends_with(' ')) result.pop_back();
    return result;
}

}

namespace {

using detail::oneOf;

constexpr std::size_t maxPendingFormats = 12;

bool isFormatting(std::string_view name) {
    return oneOf(name, {"a", "b", "big", "code", "em", "font", "i", "nobr", "s", "small", "strike", "strong", "tt", "u"});
}

bool isScopeBoundary(std::string_view name) {
    return oneOf(name, {"applet", "button", "caption", "html", "body", "marquee", "object", "table", "td", "template", "th"});
}

bool isFormatBarrier(std::string_view name) {
    return oneOf(name, {"applet", "caption", "marquee", "object", "table", "td", "template", "th"});
}

bool isTablePart(std::string_view name) {
    return oneOf(name, {"table", "tbody", "thead", "tfoot", "tr", "colgroup"});
}

bool closesParagraph(std::string_view name) {
    return detail::isHeading(name) || oneOf(name, {"address", "article", "aside", "blockquote", "center", "dd", "details", "dialog",
        "dir", "div", "dl", "dt", "fieldset", "figcaption", "figure", "footer", "form", "header", "hgroup", "hr", "li", "listing", "main",
        "menu", "nav", "ol", "p", "plaintext", "pre", "section", "summary", "table", "ul", "xmp"});
}

bool belongsToHead(std::string_view name) {
    return oneOf(name, {"base", "link", "meta", "title", "style", "script", "basefont", "bgsound"});
}

bool isBlank(std::string_view text) {
    return std::all_of(text.begin(), text.end(), detail::isSpace);
}

class TreeBuilder {
public:
    explicit TreeBuilder(const HtmlParseOptions& options) : options_(options) {
        stack_.push_back({element("body"), {}, false});
        inBody_ = options.fragment;
    }

    HtmlNode build(std::string_view html) {
        copyBudget_ = std::min(html.size(), std::size_t{4} << 20) * 64 + (std::size_t{16} << 20);
        HtmlTokenizer tokenizer(html);
        HtmlNode document{HtmlNode::Kind::Document, {}, {}, {}, {}};
        std::uint64_t count = 0;
        while (true) {
            if (++count % 4096 == 0) detail::checkStop(options_.stop);
            const HtmlToken& token = tokenizer.next();
            if (token.kind == HtmlTokenKind::End) break;
            switch (token.kind) {
            case HtmlTokenKind::Text: text(token.text); break;
            case HtmlTokenKind::Comment: append({HtmlNode::Kind::Comment, {}, token.text, {}, {}}); break;
            case HtmlTokenKind::Doctype:
                if (document.children.empty() && !options_.fragment) document.children.push_back({HtmlNode::Kind::Doctype, {}, token.text, {}, {}});
                break;
            case HtmlTokenKind::StartTag: start(token, tokenizer); break;
            case HtmlTokenKind::EndTag: end(token.name); break;
            case HtmlTokenKind::End: break;
            }
        }
        while (stack_.size() > 1) pop();
        HtmlNode body = std::move(stack_.front().node);
        if (options_.fragment) {
            document.children = std::move(body.children);
            return document;
        }
        html_.children.push_back(std::move(head_));
        html_.children.push_back(std::move(body));
        document.children.push_back(std::move(html_));
        return document;
    }

private:
    struct Frame {
        HtmlNode node;
        std::vector<HtmlNode> savedFormats;
        bool fostered = false;
    };

    static HtmlNode element(std::string_view name) {
        return {HtmlNode::Kind::Element, std::string(name), {}, {}, {}};
    }

    static std::size_t attributeCost(const HtmlNode& node) {
        std::size_t cost = 0;
        for (const auto& attribute : node.attributes) cost += attribute.name.size() + attribute.value.size();
        return cost;
    }

    void charge(const HtmlNode& node) {
        const std::size_t cost = attributeCost(node);
        if (cost > copyBudget_) detail::fail("too_large", "formatting");
        copyBudget_ -= cost;
    }

    HtmlNode shallow(const HtmlNode& node) {
        charge(node);
        HtmlNode copy{HtmlNode::Kind::Element, node.name, {}, node.attributes, {}};
        std::erase_if(copy.attributes, [](const HtmlAttribute& attribute) { return attribute.name == "id"; });
        return copy;
    }

    std::string_view current() const { return stack_.back().node.name; }

    std::size_t fosterIndex() const {
        for (std::size_t index = stack_.size(); index-- > 1;) {
            if (stack_[index].node.name == "table") return index - 1;
        }
        return stack_.size() - 1;
    }

    void append(HtmlNode node) {
        if (!inBody_) {
            head_.children.push_back(std::move(node));
            return;
        }
        stack_.back().node.children.push_back(std::move(node));
    }

    void push(HtmlNode node) {
        const bool fostered = isTablePart(current()) && !isTablePart(node.name) && !oneOf(node.name, {"td", "th", "caption"});
        if (stack_.size() >= options_.maxDepth) {
            ++suppressed_[node.name];
            stack_[fostered ? fosterIndex() : stack_.size() - 1].node.children.push_back(std::move(node));
            return;
        }
        Frame frame{std::move(node), {}, fostered};
        if (isFormatBarrier(frame.node.name)) {
            frame.savedFormats = std::move(formats_);
            formats_.clear();
        }
        stack_.push_back(std::move(frame));
    }

    void pop() {
        Frame frame = std::move(stack_.back());
        stack_.pop_back();
        if (isFormatBarrier(frame.node.name)) formats_ = std::move(frame.savedFormats);
        const std::size_t parent = frame.fostered ? fosterIndex() : stack_.size() - 1;
        stack_[parent].node.children.push_back(std::move(frame.node));
    }

    void popThrough(std::size_t index) {
        if (!index) return;
        std::vector<HtmlNode> interrupted;
        while (stack_.size() > index) {
            const bool last = stack_.size() == index + 1;
            if (!last && isFormatting(current())) interrupted.push_back(shallow(stack_.back().node));
            if (isFormatBarrier(current())) interrupted.clear();
            pop();
        }
        for (auto place = interrupted.rbegin(); place != interrupted.rend(); ++place) {
            if (formats_.size() < maxPendingFormats) formats_.push_back(std::move(*place));
        }
    }

    void restoreFormats() {
        std::vector<HtmlNode> formats = std::move(formats_);
        formats_.clear();
        for (HtmlNode& format : formats) push(std::move(format));
    }

    template<class Match, class Stop>
    std::size_t findOpen(Match match, Stop stop) const {
        for (std::size_t index = stack_.size(); index-- > 1;) {
            const std::string_view name = stack_[index].node.name;
            if (match(name)) return index;
            if (stop(name)) return 0;
        }
        return 0;
    }

    std::size_t findInScope(std::string_view wanted) const {
        return findOpen([&](std::string_view name) { return name == wanted; }, isScopeBoundary);
    }

    bool inForeign() const {
        return findOpen([](std::string_view name) { return name == "svg" || name == "math"; }, [](std::string_view name) { return isScopeBoundary(name); }) != 0;
    }

    void text(const std::string& value) {
        if (value.empty()) return;
        const bool blank = isBlank(value);
        if (!inBody_) {
            if (blank) return;
            inBody_ = true;
        }
        if (isTablePart(current())) {
            if (blank) return;
            if (formats_.empty()) {
                addText(stack_[fosterIndex()].node, value);
                return;
            }
        }
        if (!blank) restoreFormats();
        if (skipNewline_ && value.starts_with('\n')) {
            skipNewline_ = false;
            if (value.size() > 1) addText(stack_.back().node, std::string_view(value).substr(1));
            return;
        }
        skipNewline_ = false;
        addText(stack_.back().node, value);
    }

    static void addText(HtmlNode& parent, std::string_view value) {
        if (!parent.children.empty() && parent.children.back().kind == HtmlNode::Kind::Text) parent.children.back().text += value;
        else parent.children.push_back({HtmlNode::Kind::Text, {}, std::string(value), {}, {}});
    }

    static void mergeAttributes(HtmlNode& node, std::set<std::string, std::less<>>& names, const std::vector<HtmlAttribute>& attributes) {
        for (const auto& attribute : attributes) {
            if (names.insert(attribute.name).second) node.attributes.push_back(attribute);
        }
    }

    void closeParagraph() {
        if (const std::size_t index = findInScope("p")) popThrough(index);
    }

    bool openTablePart(const std::string& name) {
        const std::size_t table = findOpen([](std::string_view open) { return open == "table"; }, [](std::string_view open) { return open == "template"; });
        if (!table) return false;
        const auto popTo = [&](std::initializer_list<std::string_view> parents) {
            std::size_t index = stack_.size();
            while (index > table + 1 && !oneOf(stack_[index - 1].node.name, parents)) --index;
            if (index < stack_.size()) popThrough(index);
        };
        if (oneOf(name, {"caption", "colgroup", "tbody", "thead", "tfoot"})) {
            popTo({"table"});
        } else if (name == "col") {
            popTo({"colgroup"});
            if (current() == "table") push(element("colgroup"));
        } else {
            const bool row = name == "tr";
            if (row) popTo({"tbody", "thead", "tfoot"});
            else popTo({"tr", "tbody", "thead", "tfoot"});
            if (current() == "table") push(element("tbody"));
            if (!row && current() != "tr") push(element("tr"));
        }
        formats_.clear();
        return true;
    }

    void start(const HtmlToken& token, HtmlTokenizer& tokenizer) {
        const std::string name = token.name;
        HtmlNode node{HtmlNode::Kind::Element, name, {}, token.attributes, {}};
        const bool selfClosing = token.selfClosing;
        if (name == "html" || name == "body" || name == "head" || name == "frameset") {
            if (options_.fragment) return;
            if (name == "html") mergeAttributes(html_, htmlNames_, node.attributes);
            if (name == "body") {
                inBody_ = true;
                mergeAttributes(stack_.front().node, bodyNames_, node.attributes);
            }
            return;
        }
        if (name == "image") node.name = "img";
        const bool raw = detail::isRawTextElement(name) || name == "title" || name == "textarea";
        if (!inBody_ && !belongsToHead(name) && name != "noscript" && name != "template") inBody_ = true;
        if (!inBody_ && !raw) {
            if (detail::isVoidElement(name)) head_.children.push_back(std::move(node));
            else inBody_ = true;
            if (!inBody_) return;
        }
        skipNewline_ = false;

        if (inForeign()) {
            if (closesParagraph(name) || oneOf(name, {"br", "img", "span", "b", "i", "em", "strong"})) {
                popThrough(findOpen([](std::string_view open) { return open == "svg" || open == "math"; }, [](std::string_view) { return false; }));
            } else if (!raw) {
                if (selfClosing) append(std::move(node));
                else push(std::move(node));
                return;
            }
        }
        if (closesParagraph(name)) closeParagraph();
        if (raw) {
            readRaw(std::move(node), tokenizer);
            return;
        }
        if (name == "table" && isTablePart(current())) {
            if (const std::size_t table = findOpen([](std::string_view open) { return open == "table"; }, [](std::string_view) { return false; })) {
                popThrough(table);
            }
        }
        if (oneOf(name, {"caption", "col", "colgroup", "tbody", "thead", "tfoot", "tr", "td", "th"})) {
            if (!openTablePart(name)) return;
            if (name == "col") append(std::move(node));
            else push(std::move(node));
            return;
        }
        if (name == "li") {
            const std::size_t index = findOpen([](std::string_view open) { return open == "li"; },
                [](std::string_view open) { return oneOf(open, {"ul", "ol", "menu", "dir"}) || isScopeBoundary(open); });
            if (index) popThrough(index);
        } else if (name == "dd" || name == "dt") {
            const std::size_t index = findOpen([](std::string_view open) { return open == "dd" || open == "dt"; },
                [](std::string_view open) { return open == "dl" || isScopeBoundary(open); });
            if (index) popThrough(index);
        } else if (detail::isHeading(name)) {
            if (detail::isHeading(current())) popThrough(stack_.size() - 1);
        } else if (name == "option" || name == "optgroup") {
            if (current() == "option") pop();
            if (name == "optgroup" && current() == "optgroup") pop();
        } else if (name == "button") {
            if (const std::size_t index = findOpen([](std::string_view open) { return open == "button"; }, isFormatBarrier)) popThrough(index);
        } else if (name == "a") {
            endFormatting("a");
        }
        if (!closesParagraph(name)) restoreFormats();
        if (detail::isVoidElement(node.name)) {
            if (isTablePart(current())) stack_[fosterIndex()].node.children.push_back(std::move(node));
            else append(std::move(node));
            return;
        }
        push(std::move(node));
        skipNewline_ = name == "pre" || name == "listing";
    }

    void readRaw(HtmlNode node, HtmlTokenizer& tokenizer) {
        const std::string name = node.name;
        while (true) {
            const HtmlToken& token = tokenizer.next();
            if (token.kind == HtmlTokenKind::End || token.kind == HtmlTokenKind::EndTag) break;
            if (token.kind == HtmlTokenKind::Text) addText(node, name == "textarea" && token.text.starts_with('\n') ? std::string_view(token.text).substr(1) : std::string_view(token.text));
        }
        append(std::move(node));
    }

    void endFormatting(std::string_view name) {
        const auto pending = std::find_if(formats_.rbegin(), formats_.rend(), [&](const HtmlNode& node) { return node.name == name; });
        if (pending != formats_.rend()) {
            formats_.erase(std::next(pending).base());
            return;
        }
        const std::size_t index = findOpen([&](std::string_view open) { return open == name; }, isScopeBoundary);
        if (!index) return;
        std::size_t block = index + 1;
        while (block < stack_.size() && !detail::isBlockElement(stack_[block].node.name)) ++block;
        if (block == stack_.size()) {
            popThrough(index);
            return;
        }
        std::vector<Frame> kept;
        const HtmlNode format = shallow(stack_[index].node);
        for (std::size_t position = block; position < stack_.size(); ++position) {
            HtmlNode& node = stack_[position].node;
            if (!node.children.empty()) {
                charge(format);
                HtmlNode wrapper = format;
                wrapper.children = std::move(node.children);
                node.children.clear();
                node.children.push_back(std::move(wrapper));
            }
            kept.push_back(std::move(stack_[position]));
        }
        stack_.resize(block);
        std::vector<HtmlNode> between;
        for (std::size_t position = index + 1; position < block; ++position) between.push_back(shallow(stack_[position].node));
        while (stack_.size() > index) pop();
        for (HtmlNode& node : between) push(std::move(node));
        kept.front().fostered = isTablePart(current()) && !isTablePart(kept.front().node.name);
        for (Frame& frame : kept) stack_.push_back(std::move(frame));
    }

    void end(const std::string& name) {
        skipNewline_ = false;
        const auto suppressed = suppressed_.find(name);
        if (suppressed != suppressed_.end() && suppressed->second) {
            --suppressed->second;
            return;
        }
        if (oneOf(name, {"html", "body", "head"})) {
            if (name == "head" && !options_.fragment) inBody_ = true;
            return;
        }
        if (name == "br") {
            inBody_ = true;
            append(element("br"));
            return;
        }
        if (isFormatting(name)) {
            endFormatting(name);
            return;
        }
        std::size_t index = 0;
        if (detail::isHeading(name)) {
            index = findOpen(detail::isHeading, isScopeBoundary);
        } else if (oneOf(name, {"table", "tbody", "thead", "tfoot", "tr", "td", "th", "caption", "colgroup"})) {
            index = findOpen([&](std::string_view open) { return open == name; }, [](std::string_view open) { return open == "table" || open == "template"; });
            if (index) {
                popThrough(index);
                if (!oneOf(name, {"table", "td", "th", "caption"})) formats_.clear();
            }
            return;
        } else if (detail::isBlockElement(name) || isScopeBoundary(name)) {
            index = findInScope(name);
        } else {
            index = findOpen([&](std::string_view open) { return open == name; }, [](std::string_view open) { return detail::isBlockElement(open) || isScopeBoundary(open); });
        }
        if (index) popThrough(index);
    }

    const HtmlParseOptions& options_;
    std::vector<Frame> stack_;
    std::vector<HtmlNode> formats_;
    std::map<std::string, std::size_t, std::less<>> suppressed_;
    std::set<std::string, std::less<>> htmlNames_;
    std::set<std::string, std::less<>> bodyNames_;
    std::size_t copyBudget_ = 0;
    HtmlNode html_ = element("html");
    HtmlNode head_ = element("head");
    bool inBody_ = false;
    bool skipNewline_ = false;
};

void escapeInto(std::string& output, std::string_view text) {
    for (std::size_t position = 0; position < text.size(); ++position) {
        const char letter = text[position];
        if (letter == '&') output += "&amp;";
        else if (letter == '<') output += "&lt;";
        else if (letter == '>') output += "&gt;";
        else if (letter == '"') output += "&quot;";
        else if (letter == '\xC2' && position + 1 < text.size() && text[position + 1] == '\xA0') {
            output += "&nbsp;";
            ++position;
        } else {
            output += letter;
        }
    }
}

void writeNode(std::string& output, const HtmlNode& node) {
    switch (node.kind) {
    case HtmlNode::Kind::Document:
        for (const HtmlNode& child : node.children) writeNode(output, child);
        return;
    case HtmlNode::Kind::Text:
        escapeInto(output, node.text);
        return;
    case HtmlNode::Kind::Comment: {
        std::string safe;
        for (const char letter : node.text) {
            if (letter == '-' && safe.ends_with('-')) safe += ' ';
            safe += letter;
        }
        if (safe.starts_with('>') || safe.starts_with('-')) safe.insert(safe.begin(), ' ');
        if (safe.ends_with('-')) safe += ' ';
        output.append("<!--").append(safe).append("-->");
        return;
    }
    case HtmlNode::Kind::Doctype:
        output += "<!DOCTYPE ";
        escapeInto(output, node.text.empty() ? "html" : node.text.substr(0, node.text.find_first_of(" \"'<>")));
        output += ">\n";
        return;
    case HtmlNode::Kind::Element:
        break;
    }
    output.append("<").append(node.name);
    for (const auto& attribute : node.attributes) {
        output.append(" ").append(attribute.name);
        output += "=\"";
        escapeInto(output, attribute.value);
        output += '"';
    }
    output += '>';
    if (detail::isVoidElement(node.name)) return;
    if (detail::isRawTextElement(node.name)) {
        const std::string raw = node.textContent();
        for (std::size_t position = 0; position < raw.size(); ++position) {
            output += raw[position];
            if (raw[position] == '<' && position + 1 < raw.size() && raw[position + 1] == '/') output += '\\';
        }
    } else {
        const bool leadingLine = oneOf(node.name, {"pre", "textarea", "listing"}) && !node.children.empty()
            && node.children.front().kind == HtmlNode::Kind::Text && node.children.front().text.starts_with('\n');
        if (leadingLine) output += '\n';
        for (const HtmlNode& child : node.children) writeNode(output, child);
    }
    output.append("</").append(node.name).append(">");
}

std::string metaEncoding(std::string_view head) {
    HtmlTokenizer tokenizer(head);
    if (head.starts_with("<?xml")) {
        const std::string_view declaration = head.substr(0, head.find("?>"));
        const std::size_t mark = declaration.find("encoding=");
        if (mark != declaration.npos && mark + 10 < declaration.size()) {
            const std::size_t end = declaration.find(declaration[mark + 9], mark + 10);
            if (end != declaration.npos) return std::string(declaration.substr(mark + 10, end - mark - 10));
        }
    }
    while (true) {
        const HtmlToken& token = tokenizer.next();
        if (token.kind == HtmlTokenKind::End) return {};
        if (token.kind != HtmlTokenKind::StartTag || token.name != "meta") continue;
        for (const auto& attribute : token.attributes) {
            if (attribute.name == "charset") return detail::collapseSpaces(attribute.value);
            if (attribute.name != "content") continue;
            std::string lower;
            for (const char letter : attribute.value) lower += detail::lower(letter);
            const std::size_t mark = lower.find("charset=");
            if (mark == lower.npos) continue;
            const std::size_t end = lower.find_first_of(" ;,", mark + 8);
            return lower.substr(mark + 8, end == lower.npos ? end : end - mark - 8);
        }
    }
}

}

const HtmlNode* HtmlNode::find(std::string_view element) const {
    for (const HtmlNode& child : children) {
        if (child.is(element)) return &child;
        if (const HtmlNode* found = child.find(element)) return found;
    }
    return nullptr;
}

std::optional<std::string_view> HtmlNode::attribute(std::string_view wanted) const {
    for (const auto& entry : attributes) {
        if (entry.name == wanted) return entry.value;
    }
    return std::nullopt;
}

std::string HtmlNode::textContent() const {
    if (kind == Kind::Text) return text;
    std::string result;
    for (const HtmlNode& child : children) result += child.textContent();
    return result;
}

Result<DecodedText> decodeHtml(ByteView bytes) {
    return detail::guarded([&] {
        const DetectedEncoding detected = detectEncoding(bytes);
        const bool wide = detected.encoding == Encoding::Utf16Le || detected.encoding == Encoding::Utf16Be;
        if (detected.bom || wide || detected.ascii) return detail::need(decodeText(bytes, detected.encoding));
        const auto declared = encodingFromName(metaEncoding(asText(bytes.first(std::min<std::size_t>(bytes.size(), 4096)))));
        Encoding encoding = declared.value_or(detected.encoding);
        if (encoding == Encoding::Utf16Le || encoding == Encoding::Utf16Be) encoding = Encoding::Utf8;
        const bool wrongUtf8 = encoding == Encoding::Utf8 && detected.encoding != Encoding::Utf8;
        const bool trustDeclaration = declared == Encoding::Iso8859_5 || declared == Encoding::Windows1250 || declared == Encoding::Koi8U;
        const bool missedUtf8 = !trustDeclaration && encoding != Encoding::Utf8 && detected.encoding == Encoding::Utf8 && detected.confidence > 0.95;
        if (wrongUtf8 || missedUtf8) encoding = detected.encoding;
        return detail::need(decodeText(bytes, encoding));
    });
}

Result<HtmlNode> parseHtml(std::string_view utf8, const HtmlParseOptions& options) {
    return detail::guarded([&] {
        if (utf8.size() > options.maxBytes) detail::fail("too_large", std::to_string(options.maxBytes));
        return TreeBuilder(options).build(utf8);
    });
}

std::string writeHtml(const HtmlNode& node) {
    std::string output;
    writeNode(output, node);
    return output;
}

std::string escapeHtml(std::string_view text) {
    std::string output;
    escapeInto(output, text);
    return output;
}

}
