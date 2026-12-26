#include "detail.h"
#include "formats/html.h"

#include <windows.h>

namespace mt::sheets::detail {
namespace {

bool ignored(const HtmlNode& node) {
    return node.is("script") || node.is("style") || node.is("template") || node.is("iframe")
        || node.is("object") || node.is("noscript") || node.is("head");
}

bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

class CellText {
public:
    explicit CellText(bool preserve) : preserve_(preserve) {}

    std::string read(const HtmlNode& node) {
        visit(node);
        if (!preserve_) while (value_.ends_with('\n')) value_.pop_back();
        return std::move(value_);
    }

private:
    void line() {
        pending_ = false;
        if (preserve_ || (!value_.empty() && !value_.ends_with('\n'))) append(value_, "\n");
    }

    void visit(const HtmlNode& node) {
        if (node.is("table") || ignored(node)) return;
        if (node.kind == HtmlNode::Kind::Text) {
            if (preserve_) append(value_, node.text);
            else for (const char c : node.text) {
                if (space(c)) pending_ = true;
                else {
                    if (pending_ && !value_.empty() && !value_.ends_with('\n')) append(value_, " ");
                    pending_ = false;
                    append(value_, std::string_view(&c, 1));
                }
            }
            return;
        }
        const bool block = node.is("p") || node.is("div") || node.is("li");
        if (block || node.is("br")) line();
        for (const auto& child : node.children) visit(child);
        if (block) line();
    }

    bool preserve_;
    bool pending_ = false;
    std::string value_;
};

struct InputRow {
    const HtmlNode* node;
    std::size_t groupEnd;
    bool header;
};

void addRows(const HtmlNode& group, std::vector<InputRow>& rows, bool header) {
    const auto start = rows.size();
    for (const auto& child : group.children) {
        if (!child.is("tr")) continue;
        if (rows.size() >= maxRows) fail("error.sheets.rows");
        const bool hasTh = std::ranges::any_of(child.children, [](const HtmlNode& cell) { return cell.is("th"); });
        const bool hasTd = std::ranges::any_of(child.children, [](const HtmlNode& cell) { return cell.is("td"); });
        rows.push_back({&child, 0, header || (hasTh && !hasTd)});
    }
    for (auto i = start; i < rows.size(); ++i) rows[i].groupEnd = rows.size();
}

std::size_t spanValue(const HtmlNode& node, std::string_view key, std::size_t maximum, std::size_t zero) {
    auto text = node.attribute(key).value_or(""sv);
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    if (text.starts_with('+')) text.remove_prefix(1);
    unsigned long long quantity = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), quantity);
    if (error == std::errc::result_out_of_range || quantity > maximum) fail(limit);
    if (error != std::errc{} || end == text.data()) return 1;
    return quantity == 0 ? zero : static_cast<std::size_t>(quantity);
}

class RowSpans {
public:
    void advance(std::size_t row) {
        while (!ends_.empty() && ends_.begin()->first < row) {
            columns_.erase(ends_.begin()->second);
            ends_.erase(ends_.begin());
        }
    }

    std::size_t position(std::size_t column, std::size_t width) const {
        auto it = columns_.lower_bound(column);
        if (it != columns_.begin() && std::prev(it)->second >= column) column = std::prev(it)->second + 1;
        while (it != columns_.end() && it->first == column) column = (it++)->second + 1;
        if (it != columns_.end() && width > it->first - column) fail(invalid);
        if (column >= maxColumns || width > maxColumns - column) fail("error.sheets.columns");
        return column;
    }

    void add(const Merge& merge) {
        columns_.emplace(merge.first.column, merge.last.column);
        ends_.emplace(merge.last.row, merge.first.column);
    }

private:
    std::map<std::size_t, std::size_t> columns_;
    std::multimap<std::size_t, std::size_t> ends_;
};

Sheet htmlTable(const HtmlNode& table, Work& work) {
    Sheet sheet;
    sheet.inferNumbers = false;
    sheet.headerRows = 0;
    if (const auto caption = std::ranges::find_if(table.children, [](const auto& child) { return child.is("caption"); });
        caption != table.children.end()) {
        sheet.name = CellText(caption->attribute("style") == "white-space:pre-wrap").read(*caption);
    }
    if (sheet.name.empty()) sheet.name = table.attribute("id").value_or(""sv);
    if (table.attribute("hidden")) sheet.visibility = Visibility::Hidden;
    std::vector<InputRow> rows;
    addRows(table, rows, false);
    for (const auto& group : table.children) {
        if (group.is("thead") || group.is("tbody") || group.is("tfoot")) addRows(group, rows, group.is("thead"));
    }
    grow(sheet, rows.size(), work);
    RowSpans spans;
    for (std::size_t r = 0; r < rows.size(); ++r) {
        if ((r & 1023) == 0) work.tick("progress.sheets.rows", r, rows.size());
        spans.advance(r);
        const auto& input = rows[r];
        if (input.header && sheet.headerRows == r) ++sheet.headerRows;
        std::size_t column = 0;
        for (const auto& cell : input.node->children) {
            if (!cell.is("td") && !cell.is("th")) continue;
            const auto across = spanValue(cell, "colspan", maxColumns, 1);
            const auto remaining = input.groupEnd - r;
            const auto down = std::min(remaining, spanValue(cell, "rowspan", maxRows, remaining));
            column = spans.position(column, across);
            const bool preserve = cell.attribute("style") == "white-space:pre-wrap";
            setCell(sheet, {r, column}, CellText(preserve).read(cell), work);
            if (across > 1 || down > 1) {
                if (sheet.merges.size() >= 1000000) fail(limit);
                const auto& merge = sheet.merges.emplace_back(Merge{{r, column}, {r + down - 1, column + across - 1}});
                if (down > 1) spans.add(merge);
            }
            column += across;
        }
    }
    return sheet;
}

void tables(const HtmlNode& node, Workbook& book, Work& work) {
    if (ignored(node)) return;
    if (node.is("table")) {
        work.tick("progress.sheets.read", book.size());
        if (book.size() >= maxSheets) fail(limit);
        nameSheet(book, htmlTable(node, work), work);
    }
    for (const auto& child : node.children) tables(child, book, work);
}

class HtmlOutput {
public:
    HtmlOutput(OutputFile& file, Work& work) : file_(file), work_(work) {}

    void write(std::string_view value) {
        work_.charge(bytes_, value.size(), static_cast<std::size_t>(maxFile));
        require(file_.write(asBytes(value)), io);
    }

    void escaped(std::string_view value) {
        if (!value.empty() && (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
            static_cast<int>(value.size()), nullptr, 0) || std::ranges::any_of(value, [](unsigned char c) {
                return c < 32 && c != '\t' && c != '\n' && c != '\r';
            }))) fail("error.sheets.encoding");
        std::size_t start = 0;
        auto end = value.find('\r');
        while (end != value.npos) {
            write(escapeHtml(value.substr(start, end - start)));
            write("&#13;");
            start = end + 1;
            end = value.find('\r', start);
        }
        write(escapeHtml(value.substr(start)));
    }

private:
    OutputFile& file_;
    Work& work_;
    std::size_t bytes_ = 0;
};

void writeTable(HtmlOutput& html, const Sheet& sheet, std::string_view name, Work& work) {
    html.write(sheet.visibility == Visibility::Visible ? "<table>" : "<table hidden>");
    if (sheet.visibility == Visibility::VeryHidden) work.notice("notice.sheets.visibility");
    html.write("<caption style=\"white-space:pre-wrap\">");
    html.escaped(name);
    html.write("</caption>\n");
    auto rows = sheet.rows.size();
    auto headers = sheet.headerRows;
    for (const auto& merge : sheet.merges) {
        rows = std::max(rows, merge.last.row + 1);
        if (merge.first.row < headers && merge.last.row >= headers) {
            headers = 0;
            work.notice("notice.sheets.header_merge");
        }
    }
    headers = std::min(headers, rows);
    Spans spans(sheet.merges);
    html.write(headers ? "<thead>\n" : "<tbody>\n");
    std::size_t budget = 0;
    for (std::size_t r = 0; r < rows; ++r) {
        if ((r & 1023) == 0) work.tick("progress.sheets.rows", r, rows);
        if (headers && r == headers) html.write("</thead>\n<tbody>\n");
        html.write("<tr>");
        spans.row(r);
        auto span = spans.active().begin();
        const auto* row = r < sheet.rows.size() ? &sheet.rows[r] : nullptr;
        const auto size = row ? row->size() : 0;
        const auto cols = spans.active().empty() ? size : std::max(size, spans.active().rbegin()->second->last.column + 1);
        for (std::size_t c = 0; c < cols;) {
            work.charge(budget, 1, maxCells);
            const auto* merge = span != spans.active().end() && span->first == c ? (span++)->second : nullptr;
            if (!merge || merge->first.row == r) {
                html.write(r < headers ? "<th" : "<td");
                if (merge) {
                    if (merge->last.row > r) html.write(" rowspan=\"" + std::to_string(merge->last.row - r + 1) + "\"");
                    if (merge->last.column > c) html.write(" colspan=\"" + std::to_string(merge->last.column - c + 1) + "\"");
                }
                html.write(" style=\"white-space:pre-wrap\">");
                if (c < size) html.escaped((*row)[c]);
                html.write(r < headers ? "</th>" : "</td>");
            }
            const auto end = merge ? merge->last.column + 1 : c + 1;
            for (auto i = merge && merge->first.row != r ? c : c + 1; i < std::min(end, size); ++i) {
                if (!(*row)[i].empty()) work.notice("notice.sheets.merge_layout");
            }
            c = end;
        }
        html.write("</tr>\n");
    }
    html.write(headers && rows == headers ? "</thead>\n</table>\n" : "</tbody>\n</table>\n");
}

}

Workbook readHtml(const std::filesystem::path& path, Work& work) {
    auto input = take(InputFile::open(path), io);
    if (input->size() > maxFile) fail(limit);
    MemorySink buffer(maxFile);
    const auto size = input->size();
    take(copyAll(*input, buffer, work.options.stop, [&](auto done) { work.tick("progress.sheets.bytes", done, size); }), io);
    auto decoded = take(decodeHtml(buffer.bytes()), "error.sheets.encoding");
    if (decoded.invalidSequences) work.notice("notice.sheets.encoding");
    buffer.take();
    const auto cap = std::size_t{768} << 20;
    if (decoded.utf8.size() > cap) fail(limit);
    HtmlTokenizer tokenizer(decoded.utf8);
    std::size_t tokens = 0;
    while (tokenizer.next().kind != HtmlTokenKind::End) {
        if (++tokens > 12000000) fail(limit);
        if ((tokens & 4095) == 0) work.check();
    }
    const auto document = take(parseHtml(decoded.utf8, {.maxBytes = cap, .maxDepth = maxDepth, .stop = work.options.stop}));
    std::string{}.swap(decoded.utf8);
    Workbook book;
    tables(document, book, work);
    work.tick("progress.sheets.read", book.size(), book.size());
    return book;
}

void writeHtml(OutputFile& file, const Workbook& book, Work& work) {
    HtmlOutput html(file, work);
    html.write("<!doctype html>\n<html><head><meta charset=\"utf-8\">"
        "<style>table{border-collapse:collapse;margin-block:1em}td,th{border:1px solid #bdc7d3;padding:.3em}"
        "th{background:#e5ebf2}caption{text-align:left;font-weight:bold}</style></head><body>\n");
    for (std::size_t i = 0; i < book.size(); ++i) {
        work.tick("progress.sheets.write", i, book.size());
        const auto name = book[i].name.empty() ? "Sheet " + std::to_string(i + 1) : book[i].name;
        writeTable(html, book[i], name, work);
    }
    html.write("</body></html>\n");
    work.tick("progress.sheets.write", book.size(), book.size());
}

}

