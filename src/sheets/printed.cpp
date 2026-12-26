#include "detail.h"

#include <cmath>

namespace mt::sheets::detail {
namespace {

constexpr double letterEm = 0.6, boldEm = 1.12;
constexpr double paddingPt = 4;
constexpr double shortSidePt = 595.3, longSidePt = 841.9, marginPt = 36;
constexpr double smallestPt = 5.5;
constexpr std::size_t widestLetters = 48, widestWord = 24;

struct Extent {
    std::size_t line = 0, word = 0;
};

Extent extent(std::string_view text) {
    Extent result;
    std::size_t line = 0, word = 0;
    for (const unsigned char c : text) {
        if ((c & 0xC0) == 0x80) continue;
        const bool breaks = c == '\n';
        line = breaks ? 0 : line + 1;
        word = breaks || c == ' ' || c == '\t' ? 0 : word + 1;
        result.line = std::max(result.line, line);
        result.word = std::max(result.word, word);
    }
    return result;
}

bool amount(std::string_view text) {
    if (text.size() > 40) return false;
    std::size_t letters = 0, digits = 0;
    for (const unsigned char c : text) {
        if (c >= '0' && c <= '9') ++digits;
        else if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == 0xD0 || c == 0xD1) ++letters;
        else if (c == '\n') return false;
    }
    return digits > 0 && letters <= 3 && digits >= letters;
}

std::string joined(std::string_view text) {
    std::string result;
    for (const char c : text) {
        if (c == ' ') result += "\xc2\xa0";
        else result += c;
    }
    return result;
}

bool numeric(std::string_view text) {
    if (!text.empty() && (text.front() == '-' || text.front() == '+')) text.remove_prefix(1);
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    if (text.empty() || !digit(text.front())) return false;
    if (text.size() > 1 && text[0] == '0' && digit(text[1])) return false;
    std::size_t marks = 0;
    for (std::size_t at = 0; at < text.size(); ++at) {
        if (digit(text[at])) continue;
        if ((text[at] == '.' || text[at] == ',') && !marks++) continue;
        if ((text[at] == 'e' || text[at] == 'E') && at + 1 < text.size()) {
            auto power = text.substr(at + 1);
            if (power.front() == '-' || power.front() == '+') power.remove_prefix(1);
            return !power.empty() && std::all_of(power.begin(), power.end(), digit);
        }
        return false;
    }
    return text.back() != '.' && text.back() != ',';
}

double widthOf(std::size_t letters, double sizePt) {
    return static_cast<double>(letters) * letterEm * sizePt + 2 * paddingPt;
}

}

std::string_view PrintedSheet::text(std::size_t row, std::size_t column) const {
    if (row >= sheet_.rows.size() || column >= sheet_.rows[row].size()) return {};
    return sheet_.rows[row][column];
}

void PrintedSheet::measure() {
    for (std::size_t row = 0; row < sheet_.rows.size(); ++row) {
        const auto& cells = sheet_.rows[row];
        const auto last = std::find_if(cells.rbegin(), cells.rend(), [](const std::string& cell) { return !cell.empty(); });
        if (last == cells.rend()) continue;
        rows_ = row + 1;
        columns_ = std::max(columns_, static_cast<std::size_t>(cells.rend() - last));
    }
    for (const auto& merge : sheet_.merges) {
        if (text(merge.first.row, merge.first.column).empty()) continue;
        rows_ = std::max(rows_, merge.last.row + 1);
        columns_ = std::max(columns_, merge.last.column + 1);
    }
    if (columns_ && rows_ > 2000000 / columns_) fail(limit);
}

void PrintedSheet::fit(documents::Page& page) {
    std::vector<std::vector<std::size_t>> lines(columns_);
    std::vector<std::size_t> words(columns_, 1);
    Spans spans(sheet_.merges);
    for (std::size_t row = 0; row < rows_; ++row) {
        if ((row & 255) == 0) work_.check();
        spans.row(row);
        for (std::size_t column = 0; column < columns_; ++column) {
            const auto shown = text(row, column);
            if (shown.empty() || spans.active().contains(column)) continue;
            auto size = extent(shown);
            if (amount(shown)) size.word = size.line;
            if (row < sheet_.headerRows) {
                size.word = static_cast<std::size_t>(std::ceil(static_cast<double>(size.word) * boldEm));
                size.line = static_cast<std::size_t>(std::ceil(static_cast<double>(size.line) * boldEm));
            }
            const bool free = column + 1 < columns_ && text(row, column + 1).empty();
            if (free && size.line > widestWord) continue;
            lines[column].push_back(size.line);
            words[column] = std::max(words[column], std::min(size.word, widestWord));
        }
    }
    std::vector<std::size_t> wanted(columns_, 3);
    for (std::size_t column = 0; column < columns_; ++column) {
        auto& all = lines[column];
        if (all.empty()) continue;
        const auto at = all.begin() + static_cast<std::ptrdiff_t>((all.size() - 1) * 95 / 100);
        std::nth_element(all.begin(), at, all.end());
        wanted[column] = std::clamp(*at, words[column], widestLetters);
    }
    const auto total = [&](const std::vector<std::size_t>& letters) {
        double width = 0;
        for (const auto count : letters) width += widthOf(count, sizePt_);
        return width;
    };
    page.leftPt = page.rightPt = page.topPt = page.bottomPt = marginPt;
    const bool wide = total(wanted) > shortSidePt - 2 * marginPt;
    page.widthPt = wide ? longSidePt : shortSidePt;
    page.heightPt = wide ? shortSidePt : longSidePt;
    const double room = page.widthPt - 2 * marginPt;
    while (total(words) > room && sizePt_ > smallestPt) sizePt_ -= 0.5;
    const double least = total(words), most = total(wanted);
    if (least > room) {
        page.widthPt = least + 2 * marginPt;
        page.heightPt = page.widthPt * shortSidePt / longSidePt;
    }
    const double available = std::max(room, least);
    const double share = most <= available || most <= least ? 1 : (available - least) / (most - least);
    widths_.resize(columns_);
    for (std::size_t column = 0; column < columns_; ++column) {
        const double low = widthOf(words[column], sizePt_), high = widthOf(wanted[column], sizePt_);
        widths_[column] = low + (high - low) * share;
    }
}

std::size_t PrintedSheet::overflow(std::size_t row, std::size_t column, const std::vector<bool>& taken) const {
    const double needed = widthOf(extent(text(row, column)).line, sizePt_);
    double width = widths_[column];
    auto next = column + 1;
    while (width < needed && next < columns_ && !taken[next] && text(row, next).empty()) width += widths_[next++];
    return next;
}

void PrintedSheet::fill(documents::Block& table) {
    auto headers = sheet_.headerRows;
    for (const auto& merge : sheet_.merges) {
        if (merge.first.row < headers && merge.last.row >= headers) {
            headers = 0;
            work_.notice("notice.sheets.header_merge");
        }
    }
    Spans spans(sheet_.merges);
    std::vector<bool> taken(columns_);
    for (std::size_t r = 0; r < rows_; ++r) {
        if ((r & 255) == 0) work_.tick("progress.sheets.convert", r, rows_);
        spans.row(r);
        std::fill(taken.begin(), taken.end(), false);
        for (const auto& entry : spans.active()) {
            for (auto c = entry.first; c <= entry.second->last.column && c < columns_; ++c) taken[c] = true;
        }
        auto& row = table.rows.emplace_back();
        row.header = r < headers;
        for (std::size_t c = 0; c < columns_;) {
            const auto found = spans.active().find(c);
            const Merge* span = found == spans.active().end() ? nullptr : found->second;
            const auto shown = text(r, c);
            const auto next = span ? std::min(span->last.column + 1, columns_) : shown.empty() ? c + 1 : overflow(r, c, taken);
            if (!span || span->first.row == r) {
                auto& cell = row.cells.emplace_back();
                cell.columns = static_cast<int>(next - c);
                if (span) cell.rows = static_cast<int>(std::min(span->last.row + 1, rows_) - r);
                cell.paddingPt = {1.5, paddingPt, 1.5, paddingPt};
                if (row.header) cell.background = 0xE5EBF2;
                for (auto& edge : cell.edges) edge = {0.5, 0xBDC7D3, 0};
                if (!shown.empty()) {
                    auto& block = cell.blocks.emplace_back();
                    if (isNumber(sheet_, {r, c}, shown) || (sheet_.inferNumbers && numeric(shown))) block.align = documents::Align::End;
                    auto& run = block.content.emplace_back();
                    run.text = amount(shown) ? joined(shown) : std::string(shown);
                    run.style.font = "Arial";
                    run.style.sizePt = sizePt_;
                    run.style.bold = row.header;
                }
            }
            c = next;
        }
    }
    work_.tick("progress.sheets.convert", rows_, rows_);
}

documents::Document PrintedSheet::document() {
    documents::Document result;
    result.title = sheet_.name;
    result.text.font = "Arial";
    result.text.sizePt = 9;
    measure();
    if (!columns_) return result;
    fit(result.page);
    auto& table = result.blocks.emplace_back();
    table.kind = documents::Block::Kind::Table;
    table.columnsPt = widths_;
    fill(table);
    return result;
}

}
