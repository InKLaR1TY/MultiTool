#include "detail.h"

#include <chrono>
#include <cmath>
#include <format>

namespace mt::sheets::detail {
namespace {

constexpr auto office = "urn:oasis:names:tc:opendocument:xmlns:office:1.0"sv;
constexpr auto table = "urn:oasis:names:tc:opendocument:xmlns:table:1.0"sv;
constexpr auto text = "urn:oasis:names:tc:opendocument:xmlns:text:1.0"sv;
constexpr auto style = "urn:oasis:names:tc:opendocument:xmlns:style:1.0"sv;
constexpr auto num = "urn:oasis:names:tc:opendocument:xmlns:datastyle:1.0"sv;
constexpr auto manifest = "urn:oasis:names:tc:opendocument:xmlns:manifest:1.0"sv;
constexpr auto mime = "application/vnd.oasis.opendocument.spreadsheet"sv;

void odsRoot(XmlReader& xml, std::string_view name) {
    root(xml, name, office);
}

struct Styles {
    std::set<std::string, std::less<>> hidden;
    std::map<std::string, std::string, std::less<>> cells;
    std::map<std::string, std::string, std::less<>> formats;

    std::string_view mask(std::string_view name) const {
        const auto cell = cells.find(name);
        if (cell == cells.end()) return {};
        const auto format = formats.find(cell->second);
        return format == formats.end() ? ""sv : std::string_view(format->second);
    }
};

void numberMask(XmlReader& xml, std::string& pattern, bool& percent, std::string_view name, std::string_view ns) {
    if (ns != num) {
        require(xml.skipElement());
        return;
    }
    const auto longStyle = attr(xml, "style", num) == "long";
    if (name == "number" || name == "scientific-number") {
        const auto decimalsText = attr(xml, "decimal-places", num);
        const auto minText = attr(xml, "min-integer-digits", num);
        const auto decimals = decimalsText == "0" ? 0 : ordinal(decimalsText, 0, 30);
        const auto minimum = minText == "0" ? 0 : ordinal(minText, 1, 30);
        if (attr(xml, "grouping", num) == "true") append(pattern, "#,##");
        append(pattern, minimum ? std::string(minimum, '0') : "#");
        if (decimals) append(pattern, "." + std::string(decimals, '0'));
        if (name == "scientific-number") {
            const auto digits = ordinal(attr(xml, "min-exponent-digits", num), 2, 30);
            append(pattern, "E+" + std::string(digits, '0'));
        }
    } else if (name == "day") append(pattern, longStyle ? "dd" : "d");
    else if (name == "day-of-week") append(pattern, longStyle ? "dddd" : "ddd");
    else if (name == "month") {
        const bool textual = attr(xml, "textual", num) == "true";
        append(pattern, textual ? (longStyle ? "mmmm" : "mmm") : (longStyle ? "mm" : "m"));
    } else if (name == "year") append(pattern, longStyle ? "yyyy" : "yy");
    else if (name == "hours") append(pattern, longStyle ? "hh" : "h");
    else if (name == "minutes") append(pattern, longStyle ? "mm" : "m");
    else if (name == "seconds") {
        append(pattern, longStyle ? "ss" : "s");
        const auto precision = attr(xml, "decimal-places", num);
        if (!precision.empty() && precision != "0") append(pattern, "." + std::string(ordinal(precision, 0, 6), '0'));
    } else if (name == "am-pm") append(pattern, "AM/PM");
    else if (name == "currency-symbol" || name == "text") {
        const auto value = readText(xml);
        if (value.size() > 1024) fail(limit);
        for (const char c : value) {
            if (c == '%' && percent) {
                append(pattern, "%");
                percent = false;
            } else {
                append(pattern, "\\");
                append(pattern, std::string_view(&c, 1));
            }
        }
        return;
    }
    require(xml.skipElement());
}

void readStyles(XmlReader& xml, Styles& styles, Work& work) {
    children(xml, [&](auto name, auto ns) {
        work.check();
        if (ns == style && name == "style") {
            const auto family = attr(xml, "family", style);
            const std::string id(attr(xml, "name", style));
            if (id.size() > 4096) fail(limit);
            if (family == "table") {
                children(xml, [&](auto element, auto uri) {
                    if (element == "table-properties" && uri == style && attr(xml, "display", table) == "false") {
                        if (styles.hidden.size() >= 100000) fail(limit);
                        styles.hidden.insert(id);
                    }
                    return false;
                });
                return true;
            }
            if (family == "table-cell") {
                const auto format = attr(xml, "data-style-name", style);
                if (format.size() > 4096 || styles.cells.size() >= 100000) fail(limit);
                if (!format.empty()) styles.cells.insert_or_assign(id, format);
            }
        } else if (ns == num && (name == "number-style" || name == "currency-style" || name == "percentage-style"
                                || name == "date-style" || name == "time-style")) {
            const std::string id(attr(xml, "name", style));
            if (id.size() > 4096 || styles.formats.size() >= 100000) fail(limit);
            std::string pattern;
            bool percent = name == "percentage-style";
            children(xml, [&](auto element, auto uri) {
                numberMask(xml, pattern, percent, element, uri);
                if (pattern.size() > 1024) fail(limit);
                return true;
            });
            if (percent) append(pattern, "%");
            styles.formats.insert_or_assign(id, std::move(pattern));
            return true;
        }
        return false;
    });
}

void paragraph(XmlReader& xml, std::string& out) {
    for (;;) {
        const auto event = next(xml);
        if (event == XmlEvent::EndElement) return;
        if (event == XmlEvent::EndDocument) fail();
        if (event == XmlEvent::Text) append(out, xml.text());
        if (event != XmlEvent::StartElement) continue;
        if (xml.namespaceUri() != text) {
            require(xml.skipElement());
            continue;
        }
        const auto name = xml.localName();
        if (name == "s") {
            const auto count = ordinal(attr(xml, "c", text), 1, maxCellBytes);
            if (count > maxCellBytes - out.size()) fail(limit);
            out.append(count, ' ');
        } else if (name == "tab") append(out, "\t");
        else if (name == "line-break") append(out, "\n");
        else if (name == "span" || name == "a") {
            paragraph(xml, out);
            continue;
        }
        require(xml.skipElement());
    }
}

std::optional<double> duration(std::string_view value) {
    bool negative = value.starts_with('-');
    if (negative) value.remove_prefix(1);
    if (!value.starts_with('P')) return {};
    value.remove_prefix(1);
    double seconds = 0;
    bool clock = false;
    bool found = false;
    while (!value.empty()) {
        if (value.starts_with('T') && !clock) {
            value.remove_prefix(1);
            clock = true;
        }
        const auto end = value.find_first_not_of("0123456789.");
        if (end == value.npos) return {};
        const auto n = number(value.substr(0, end));
        if (!n) return {};
        const char unit = value[end];
        if (!clock && unit == 'D') seconds += *n * 86400;
        else if (clock && unit == 'H') seconds += *n * 3600;
        else if (clock && unit == 'M') seconds += *n * 60;
        else if (clock && unit == 'S') seconds += *n;
        else return {};
        value.remove_prefix(end + 1);
        found = true;
    }
    if (!found || !std::isfinite(seconds)) return {};
    return (negative ? -seconds : seconds) / 86400;
}

std::optional<double> dateSerial(std::string_view value) {
    using namespace std::chrono;
    if (value.size() < 10 || value[4] != '-' || value[7] != '-') return {};
    const auto yearValue = number(value.substr(0, 4));
    const auto monthValue = number(value.substr(5, 2));
    const auto dayValue = number(value.substr(8, 2));
    if (!yearValue || !monthValue || !dayValue) return {};
    const auto date = year{static_cast<int>(*yearValue)} / static_cast<unsigned>(*monthValue) / static_cast<unsigned>(*dayValue);
    if (!date.ok()) return {};
    const auto day = sys_days{date};
    const auto since = (day - sys_days{1899y / December / 31}).count();
    double result = static_cast<double>(since) + (since >= 60 ? 1 : 0);
    if (value.size() == 10) return result;
    if (value.size() < 19 || value[10] != 'T' || value[13] != ':' || value[16] != ':') return {};
    const auto h = number(value.substr(11, 2));
    const auto m = number(value.substr(14, 2));
    const auto s = number(value.substr(17));
    if (!h || !m || !s || *h < 0 || *h > 23 || *m < 0 || *m > 59 || *s < 0 || *s >= 60) return {};
    return result + (*h * 3600 + *m * 60 + *s) / 86400;
}

struct Cell {
    std::string value;
    std::size_t across = 1, down = 1;
    bool material = false;
    bool numeric = false;
};

Cell readCell(XmlReader& xml, const Styles& styles, Work& work) {
    Cell result;
    const std::string type(attr(xml, "value-type", office));
    const auto mask = styles.mask(attr(xml, "style-name", table));
    const std::string currency(attr(xml, "currency", office));
    const auto stringValue = xml.attribute("string-value", office);
    const std::string raw(type == "date" ? attr(xml, "date-value", office)
        : type == "time" ? attr(xml, "time-value", office)
        : type == "boolean" ? attr(xml, "boolean-value", office)
        : type == "string" ? stringValue.value_or(""sv) : attr(xml, "value", office));
    const bool formula = !attr(xml, "formula", table).empty();
    result.across = ordinal(attr(xml, "number-columns-spanned", table), 1, maxColumns);
    result.down = ordinal(attr(xml, "number-rows-spanned", table), 1, maxRows);
    bool hasText = false;
    children(xml, [&](auto name, auto ns) {
        if (ns != text || name != "p") return false;
        if (hasText) append(result.value, "\n");
        hasText = true;
        paragraph(xml, result.value);
        return true;
    });
    if (formula) {
        work.notice("notice.sheets.formulas");
        if (!hasText && raw.empty()) work.notice("notice.sheets.missing_cache");
    }
    result.material = hasText || !type.empty() || formula || result.across > 1 || result.down > 1;
    if (hasText) {
        result.numeric = type == "float" && raw == result.value;
        return result;
    }
    if (type == "boolean") result.value = raw == "true" || raw == "1" ? "TRUE" : "FALSE";
    else if (type == "float" || type == "percentage" || type == "currency") {
        if (!mask.empty()) result.value = displayNumber(raw, mask, false, work);
        else if (type == "percentage") result.value = displayNumber(raw, "0.############%", false, work);
        else if (type == "currency") result.value = currency.empty() ? raw : raw + " " + currency;
        else result.value = raw;
        result.numeric = type == "float" && result.value == raw;
    } else if (type == "time" || type == "date") {
        const auto serial = type == "time" ? duration(raw) : dateSerial(raw);
        const auto format = mask.empty() && type == "time" ? "[h]:mm:ss"sv : mask;
        result.value = serial && !format.empty() && *serial >= 0
            ? displayNumber(std::format("{}", *serial), format, false, work) : raw;
    } else result.value = raw;
    return result;
}

struct Run {
    std::size_t column, repeat;
    Cell cell;
};

void readRow(XmlReader& xml, Sheet& sheet, std::size_t& row, const Styles& styles, Work& work) {
    const auto repeat = ordinal(attr(xml, "number-rows-repeated", table), 1, maxRows);
    if (repeat > maxRows - row) fail("error.sheets.rows");
    std::vector<Run> runs;
    std::size_t column = 0;
    children(xml, [&](auto name, auto ns) {
        if (ns != table || (name != "table-cell" && name != "covered-table-cell")) return false;
        const auto count = ordinal(attr(xml, "number-columns-repeated", table), 1, maxColumns);
        if (count > maxColumns - column) fail("error.sheets.columns");
        const auto first = column;
        column += count;
        auto cell = readCell(xml, styles, work);
        if (name == "covered-table-cell") {
            if (!cell.value.empty()) work.notice("notice.sheets.merge_layout");
        } else if (cell.material) {
            if (cell.across > maxColumns - first || cell.down > maxRows - row
                || (count > 1 && cell.across > 1) || (repeat > 1 && cell.down > 1)) fail(invalid);
            runs.push_back({first, count, std::move(cell)});
        }
        return true;
    });
    if (!runs.empty() || repeat == 1) grow(sheet, row + repeat, work);
    for (auto r = row; !runs.empty() && r < row + repeat; ++r) {
        if ((r & 1023) == 0) work.tick("progress.sheets.rows", r);
        for (const auto& run : runs) {
            for (auto c = run.column; c < run.column + run.repeat; ++c) {
                if (run.cell.across > 1 || run.cell.down > 1) {
                    if (sheet.merges.size() >= 1000000) fail(limit);
                    sheet.merges.push_back({{r, c}, {r + run.cell.down - 1, c + run.cell.across - 1}});
                }
                setCell(sheet, {r, c}, run.cell.value, work, run.cell.numeric);
            }
        }
    }
    row += repeat;
}

void rows(XmlReader& xml, Sheet& sheet, std::size_t& row, const Styles& styles, Work& work, bool header) {
    children(xml, [&](auto name, auto ns) {
        if (ns != table) return false;
        if (name == "table-row") {
            readRow(xml, sheet, row, styles, work);
            if (header) sheet.headerRows = row;
        } else if (name == "table-header-rows" || name == "table-row-group" || name == "table-rows") {
            rows(xml, sheet, row, styles, work, header || (name == "table-header-rows" && row == 0));
        } else return false;
        return true;
    });
}

void writeText(XmlWriter& xml, std::string_view value) {
    xml.start("text:p");
    while (!value.empty()) {
        const auto special = value.find_first_of(" \t\n");
        if (special == value.npos) {
            xml.text(value);
            break;
        }
        if (special) xml.text(value.substr(0, special));
        value.remove_prefix(special);
        if (value.starts_with(' ')) {
            auto n = value.find_first_not_of(' ');
            if (n == value.npos) n = value.size();
            xml.start("text:s");
            if (n != 1) xml.attribute("text:c", std::to_string(n));
            xml.end();
            value.remove_prefix(n);
        } else {
            xml.start(value.front() == '\t' ? "text:tab" : "text:line-break").end();
            value.remove_prefix(1);
        }
    }
    xml.end();
}

void writeCell(XmlWriter& xml, std::string_view value, const Merge* span, bool numeric) {
    xml.start("table:table-cell");
    if (span && span->last.column > span->first.column) {
        xml.attribute("table:number-columns-spanned", std::to_string(span->last.column - span->first.column + 1));
    }
    if (span && span->last.row > span->first.row) {
        xml.attribute("table:number-rows-spanned", std::to_string(span->last.row - span->first.row + 1));
    }
    xml.attribute("office:value-type", numeric ? "float" : "string");
    if (numeric) xml.attribute("office:value", value);
    writeText(xml, value);
    xml.end();
}

void emptyCells(XmlWriter& xml, std::string_view element, std::size_t count) {
    if (!count) return;
    xml.start(element);
    if (count > 1) xml.attribute("table:number-columns-repeated", std::to_string(count));
    xml.end();
}

void writeRow(XmlWriter& xml, const Sheet& sheet, std::size_t r, const Spans& spans, Work& work) {
    const auto* row = r < sheet.rows.size() ? &sheet.rows[r] : nullptr;
    const auto cols = row ? row->size() : 0;
    const auto cellText = [&](std::size_t c) -> std::string_view { return c < cols ? (*row)[c] : ""sv; };
    const auto emit = [&](std::size_t c, const Merge* span) {
        const auto value = cellText(c);
        writeCell(xml, value, span, isNumber(sheet, {r, c}, value));
    };
    xml.start("table:table-row");
    std::size_t column = 0;
    for (const auto& [start, span] : spans.active()) {
        work.check();
        while (column < std::min(start, cols)) emit(column++, nullptr);
        if (column < start) {
            emptyCells(xml, "table:table-cell", start - column);
            column = start;
        }
        if (r == span->first.row) emit(column++, span);
        const auto end = span->last.column + 1;
        for (auto c = column; c < std::min(end, cols); ++c) {
            if (!cellText(c).empty()) work.notice("notice.sheets.merge_layout");
        }
        emptyCells(xml, "table:covered-table-cell", end - column);
        column = end;
    }
    while (column < cols) emit(column++, nullptr);
    xml.end();
}

void writeSheet(XmlWriter& xml, const Sheet& sheet, std::string_view name, Work& work) {
    xml.start("table:table").attribute("table:name", name);
    if (sheet.visibility != Visibility::Visible) xml.attribute("table:style-name", "mtHidden");
    if (sheet.visibility == Visibility::VeryHidden) work.notice("notice.sheets.visibility");
    auto count = sheet.rows.size();
    auto columns = width(sheet);
    for (const auto& span : sheet.merges) count = std::max(count, span.last.row + 1);
    if (columns) {
        xml.start("table:table-column");
        if (columns > 1) xml.attribute("table:number-columns-repeated", std::to_string(columns));
        xml.end();
    }
    auto headers = std::min(sheet.headerRows, count);
    for (const auto& span : sheet.merges) {
        if (span.first.row < headers && span.last.row >= headers) {
            headers = 0;
            work.notice("notice.sheets.header_merge");
        }
    }
    Spans spans(sheet.merges);
    if (headers) xml.start("table:table-header-rows");
    std::size_t budget = 0;
    for (std::size_t r = 0; r < count; ++r) {
        work.check();
        if ((r & 1023) == 0) work.tick("progress.sheets.rows", r, count);
        if (headers && r == headers) xml.end();
        spans.row(r);
        work.charge(budget, spans.active().size(), maxCells);
        writeRow(xml, sheet, r, spans, work);
    }
    if (headers && count == headers) xml.end();
    xml.end();
}

}

Workbook readOds(Package& package, Work& work) {
    if (package.has("META-INF/manifest.xml")) {
        package.xml("META-INF/manifest.xml", [&](XmlReader& xml) {
            root(xml, "manifest", manifest);
            children(xml, [&](auto name, auto ns) {
                if (name != "file-entry" || ns != manifest) return false;
                const bool required = attr(xml, "full-path", manifest) == "content.xml"
                    || attr(xml, "full-path", manifest) == "styles.xml";
                children(xml, [&](auto child, auto uri) {
                    if (required && child == "encryption-data" && uri == manifest) fail("error.sheets.encrypted");
                    return false;
                });
                return true;
            });
        });
    }
    Styles styles;
    if (package.has("styles.xml")) {
        package.xml("styles.xml", [&](XmlReader& xml) {
            odsRoot(xml, "document-styles");
            children(xml, [&](auto name, auto ns) {
                if (ns != office || (name != "styles" && name != "automatic-styles")) return false;
                readStyles(xml, styles, work);
                return true;
            });
        });
    }
    Workbook result;
    bool spreadsheet = false;
    package.xml("content.xml", [&](XmlReader& xml) {
        odsRoot(xml, "document-content");
        children(xml, [&](auto name, auto ns) {
            if (ns != office) return false;
            if (name == "automatic-styles") readStyles(xml, styles, work);
            else if (name == "body") {
                children(xml, [&](auto element, auto uri) {
                    if (element != "spreadsheet" || uri != office) return false;
                    if (std::exchange(spreadsheet, true)) fail();
                    children(xml, [&](auto child, auto childNs) {
                        if (child != "table" || childNs != table) return false;
                        if (result.size() >= maxSheets) fail(limit);
                        work.tick("progress.sheets.read", result.size());
                        Sheet sheet;
                        sheet.name = attr(xml, "name", table);
                        sheet.inferNumbers = false;
                        sheet.headerRows = 0;
                        if (styles.hidden.contains(attr(xml, "style-name", table)) || attr(xml, "display", table) == "false") {
                            sheet.visibility = Visibility::Hidden;
                        }
                        std::size_t row = 0;
                        rows(xml, sheet, row, styles, work, false);
                        nameSheet(result, std::move(sheet), work);
                        return true;
                    });
                    return true;
                });
            } else return false;
            return true;
        });
    });
    if (!spreadsheet) fail();
    work.tick("progress.sheets.read", result.size(), result.size());
    return result;
}

void writeOds(ZipWriter& archive, const Workbook& book, Work& work) {
    if (book.empty()) fail(invalid);
    addPart(archive, "mimetype", mime, work, ZipMethod::Stored);
    xmlPart(archive, "META-INF/manifest.xml", work, [](XmlWriter& xml) {
        xml.start("manifest:manifest").attribute("xmlns:manifest", manifest).attribute("manifest:version", "1.2")
            .start("manifest:file-entry").attribute("manifest:full-path", "/").attribute("manifest:media-type", mime)
            .attribute("manifest:version", "1.2").end().start("manifest:file-entry").attribute("manifest:full-path", "content.xml")
            .attribute("manifest:media-type", "text/xml").end().end();
    });
    xmlPart(archive, "content.xml", work, [&](XmlWriter& xml) {
        xml.start("office:document-content").attribute("xmlns:office", office).attribute("xmlns:table", table)
            .attribute("xmlns:text", text).attribute("xmlns:style", style).attribute("office:version", "1.2");
        xml.start("office:automatic-styles").start("style:style").attribute("style:name", "mtHidden")
            .attribute("style:family", "table").start("style:table-properties").attribute("table:display", "false").end().end().end();
        xml.start("office:body").start("office:spreadsheet");
        std::set<std::string, std::less<>> names;
        for (std::size_t i = 0; i < book.size(); ++i) {
            work.tick("progress.sheets.write", i, book.size());
            const auto name = book[i].name.empty() ? "Sheet " + std::to_string(i + 1) : book[i].name;
            if (!names.insert(name).second) fail("error.sheets.sheet_name");
            writeSheet(xml, book[i], name, work);
        }
        xml.end().end().end();
    });
    work.tick("progress.sheets.write", book.size(), book.size());
}

}

