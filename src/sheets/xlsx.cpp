#include "detail.h"

#include <windows.h>

#include <array>

namespace mt::sheets::detail {
namespace {

constexpr auto mainNs = "http://schemas.openxmlformats.org/spreadsheetml/2006/main"sv;
constexpr auto strictNs = "http://purl.oclc.org/ooxml/spreadsheetml/main"sv;
constexpr auto officeRel = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"sv;
constexpr auto strictRel = "http://purl.oclc.org/ooxml/officeDocument/relationships"sv;
constexpr auto packageRel = "http://schemas.openxmlformats.org/package/2006/relationships"sv;
constexpr auto contentNs = "http://schemas.openxmlformats.org/package/2006/content-types"sv;

std::string spreadsheetRoot(XmlReader& xml, std::string_view name) {
    for (;;) {
        const auto event = next(xml);
        if (event == XmlEvent::EndDocument) fail();
        if (event != XmlEvent::StartElement) continue;
        const auto ns = xml.namespaceUri();
        if (xml.localName() != name || (ns != mainNs && ns != strictNs)) fail();
        return std::string(ns);
    }
}

struct Relationship {
    std::string type, target;
    bool external = false;
};

using Relations = std::map<std::string, Relationship, std::less<>>;

Relations relations(Package& package, std::string_view part) {
    Relations result;
    package.xml(part, [&](XmlReader& xml) {
        root(xml, "Relationships", packageRel);
        children(xml, [&](auto name, auto ns) {
            if (name != "Relationship" || ns != packageRel) return false;
            const auto id = attr(xml, "Id");
            const auto type = attr(xml, "Type");
            const auto target = attr(xml, "Target");
            if (id.empty() || type.empty() || target.empty()) fail();
            if (result.size() >= maxZipEntries || id.size() > 1024 || type.size() > 2048 || target.size() > 4096) fail(limit);
            const auto mode = attr(xml, "TargetMode");
            if (!mode.empty() && mode != "Internal" && mode != "External") fail();
            if (!result.emplace(id, Relationship{std::string(type), std::string(target), mode == "External"}).second) fail();
            return false;
        });
    });
    return result;
}

bool typeIs(const Relationship& relation, std::string_view type) {
    const auto prefix = relation.type.starts_with(officeRel) ? officeRel : strictRel;
    const auto path = std::string_view(relation.type);
    return path.starts_with(prefix) && path.substr(prefix.size()).starts_with('/')
        && path.substr(prefix.size() + 1) == type;
}

std::string resolve(std::string_view base, const Relationship& relation) {
    if (relation.external) fail();
    const auto target = std::string_view(relation.target);
    std::string path;
    auto appendSegments = [&](std::string_view input) {
        while (!input.empty()) {
            const auto slash = input.find('/');
            const auto segment = input.substr(0, slash);
            std::string decoded;
            for (std::size_t i = 0; i < segment.size(); ++i) {
                unsigned char code = static_cast<unsigned char>(segment[i]);
                if (code == '%') {
                    unsigned value = 0;
                    if (segment.size() - i < 3) fail();
                    const auto first = segment.data() + i + 1;
                    const auto [end, error] = std::from_chars(first, first + 2, value, 16);
                    if (error != std::errc{} || end != first + 2) fail();
                    code = static_cast<unsigned char>(value);
                    i += 2;
                }
                if (code < 32 || code == '/' || code == '\\' || code == ':' || code == '?' || code == '#') fail();
                decoded += static_cast<char>(code);
            }
            if (decoded.empty()) fail();
            if (decoded == "..") {
                if (path.empty()) fail();
                const auto last = path.rfind('/');
                path.resize(last == path.npos ? 0 : last);
            } else if (decoded != ".") {
                if (!path.empty()) path += '/';
                path += decoded;
            }
            if (slash == input.npos) break;
            input.remove_prefix(slash + 1);
        }
    };
    if (!target.starts_with('/')) {
        const auto slash = base.rfind('/');
        if (slash != base.npos) appendSegments(base.substr(0, slash));
    }
    if (target.ends_with('/')) fail();
    appendSegments(target.starts_with('/') ? target.substr(1) : target);
    if (path.empty()) fail();
    return path;
}

std::string relPart(std::string_view part) {
    const auto base = part.rfind('/') + 1;
    return std::string(part.substr(0, base)) + "_rels/" + std::string(part.substr(base)) + ".rels";
}

struct SheetRef {
    std::string name, id;
    Visibility visibility;
};

struct BookRef {
    std::vector<SheetRef> sheets;
    bool date1904 = false;
};

BookRef bookRefs(Package& package, std::string_view part, Work& work) {
    BookRef result;
    package.xml(part, [&](XmlReader& xml) {
        const auto ns = spreadsheetRoot(xml, "workbook");
        children(xml, [&](auto name, auto uri) {
            if (uri != ns) return false;
            if (name == "workbookPr") {
                const auto value = attr(xml, "date1904");
                result.date1904 = value == "1" || value == "true";
            }
            if (name != "sheets") return false;
            children(xml, [&](auto element, auto sheetNs) {
                if (element != "sheet" || sheetNs != ns) return false;
                if (result.sheets.size() >= maxSheets) fail(limit);
                const auto sheetName = attr(xml, "name");
                auto id = attr(xml, "id", officeRel);
                if (id.empty()) id = attr(xml, "id", strictRel);
                if (sheetName.empty() || id.empty()) fail();
                if (sheetName.size() > 4096 || id.size() > 1024) fail(limit);
                const auto state = attr(xml, "state");
                const auto visibility = state == "veryHidden" ? Visibility::VeryHidden
                    : state == "hidden" ? Visibility::Hidden : Visibility::Visible;
                result.sheets.push_back({decodeOoxml(sheetName), std::string(id), visibility});
                work.check();
                return false;
            });
            return true;
        });
    });
    return result;
}

std::size_t index(std::string_view value, std::size_t ceiling) {
    std::size_t n = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), n);
    if (value.empty() || error != std::errc{} || end != value.data() + value.size() || n >= ceiling) fail();
    return n;
}

struct Styles {
    std::map<unsigned, std::string> custom;
    std::vector<unsigned> formats;

    std::string_view at(std::string_view style) const {
        if (style.empty() || (style == "0" && formats.empty())) return "General";
        const auto id = formats[index(style, formats.size())];
        const auto found = custom.find(id);
        return found == custom.end() ? standardFormat(id) : std::string_view(found->second);
    }
};

Styles readStyles(Package& package, std::string_view part, Work& work) {
    Styles result;
    package.xml(part, [&](XmlReader& xml) {
        const auto ns = spreadsheetRoot(xml, "styleSheet");
        children(xml, [&](auto name, auto uri) {
            if (uri != ns) return false;
            const bool patterns = name == "numFmts";
            if (!patterns && name != "cellXfs") return false;
            children(xml, [&](auto child, auto childNs) {
                if (childNs != ns) return false;
                const auto code = attr(xml, "numFmtId");
                const auto id = code.empty() ? 0u : static_cast<unsigned>(index(code, 65536));
                if (patterns && child == "numFmt") {
                    const auto pattern = attr(xml, "formatCode");
                    if (pattern.size() > 16384 || result.custom.size() >= 65536) fail(limit);
                    if (!result.custom.emplace(id, pattern).second) fail();
                } else if (!patterns && child == "xf") {
                    if (result.formats.size() >= 100000) fail(limit);
                    result.formats.push_back(id);
                }
                work.check();
                return false;
            });
            return true;
        });
    });
    return result;
}

std::vector<std::string> strings(Package& package, std::string_view part, Work& work) {
    std::vector<std::string> result;
    std::size_t bytes = 0;
    package.xml(part, [&](XmlReader& xml) {
        const auto ns = spreadsheetRoot(xml, "sst");
        children(xml, [&](auto name, auto uri) {
            if (name != "si" || uri != ns) return false;
            if (result.size() >= maxCells) fail(limit);
            auto value = readRichText(xml, ns);
            work.charge(bytes, value.size(), maxTextBytes);
            result.push_back(std::move(value));
            return true;
        });
    });
    return result;
}

Address address(std::string_view value) {
    std::size_t column = 0;
    std::size_t letters = 0;
    for (const char c : value) {
        if (c < 'A' || c > 'Z') break;
        column = 26 * column + static_cast<unsigned>(c - 'A' + 1);
        if (column > maxColumns) fail("error.sheets.columns");
        ++letters;
    }
    if (!column || letters == value.size()) fail();
    return {ordinal(value.substr(letters), 0, maxRows) - 1, column - 1};
}

std::string reference(Address cell) {
    std::string result;
    for (auto n = cell.column + 1; n; n = (n - 1) / 26) result += static_cast<char>('A' + (n - 1) % 26);
    std::ranges::reverse(result);
    return result + std::to_string(cell.row + 1);
}

using SharedStrings = std::vector<std::string>;

struct CellValue {
    std::string text;
    bool numeric = false;
};

CellValue cell(XmlReader& xml, std::string_view ns, const Styles& styles, const SharedStrings& shared,
               bool date1904, Work& work) {
    const std::string type(attr(xml, "t"));
    const auto pattern = styles.at(attr(xml, "s"));
    std::optional<std::string> value;
    std::optional<std::string> inlineText;
    bool formula = false;
    children(xml, [&](auto name, auto uri) {
        if (uri != ns) return false;
        if (name == "v") {
            if (value) fail();
            value = readText(xml);
            return true;
        }
        if (name == "is") {
            if (inlineText) fail();
            inlineText = readRichText(xml, ns);
            return true;
        }
        if (name == "f") formula = true;
        return false;
    });
    if (formula) {
        work.notice("notice.sheets.formulas");
        if ((!value || value->empty()) && !inlineText && type != "str") work.notice("notice.sheets.missing_cache");
    }
    if (type == "inlineStr") return {inlineText.value_or(std::string{})};
    if (!value || value->empty()) return {};
    if (type == "s") return {shared[index(*value, shared.size())]};
    if (type == "b") {
        if (*value == "1" || *value == "true") return {"TRUE"};
        if (*value == "0" || *value == "false") return {"FALSE"};
        fail();
    }
    if (type == "e" || type == "str" || type == "d") return {decodeOoxml(*value)};
    if (type.empty() || type == "n") {
        auto shown = displayNumber(*value, pattern, date1904, work);
        const bool numeric = safeNumber(shown) && number(shown) && number(*value) && std::format("{:.15g}", *number(shown)) == std::format("{:.15g}", *number(*value));
        return {std::move(shown), numeric};
    }
    fail();
}

void sheetRows(XmlReader& xml, std::string_view ns, Sheet& sheet, const Styles& styles,
               const SharedStrings& shared, bool date1904, Work& work) {
    std::size_t nextRow = 0;
    children(xml, [&](auto name, auto uri) {
        if (name != "row" || uri != ns) return false;
        const auto r = ordinal(attr(xml, "r"), nextRow + 1, maxRows) - 1;
        if (r >= maxRows) fail("error.sheets.rows");
        if (r < nextRow) fail();
        nextRow = r + 1;
        grow(sheet, nextRow, work);
        if ((r & 1023) == 0) work.tick("progress.sheets.rows", r);
        std::size_t nextColumn = 0;
        children(xml, [&](auto element, auto cellNs) {
            if (element != "c" || cellNs != ns) return false;
            const auto ref = attr(xml, "r");
            const auto at = ref.empty() ? Address{r, nextColumn} : address(ref);
            if (at.row != r || at.column < nextColumn) fail();
            nextColumn = at.column + 1;
            auto parsed = cell(xml, ns, styles, shared, date1904, work);
            setCell(sheet, at, std::move(parsed.text), work, parsed.numeric);
            return true;
        });
        return true;
    });
}

void sheetMerges(XmlReader& xml, std::string_view ns, Sheet& sheet, Work& work) {
    children(xml, [&](auto name, auto uri) {
        if (name != "mergeCell" || uri != ns) return false;
        const auto ref = attr(xml, "ref");
        const auto colon = ref.find(':');
        if (colon == ref.npos) fail();
        if (sheet.merges.size() >= 1000000) fail(limit);
        sheet.merges.push_back({address(ref.substr(0, colon)), address(ref.substr(colon + 1))});
        work.check();
        return false;
    });
}

std::size_t utf16Length(std::string_view text) {
    std::size_t length = 0;
    for (const unsigned char c : text) {
        if ((c & 0xc0) != 0x80) length += c >= 0xf0 ? 2 : 1;
    }
    return length;
}

std::wstring wideName(std::string_view name) {
    const auto size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(), static_cast<int>(name.size()), nullptr, 0);
    if (size <= 0) fail("error.sheets.encoding");
    if (size > 31 || name.find_first_of("[]:*?/\\") != name.npos || name.starts_with('\'') || name.ends_with('\'')
        || std::ranges::any_of(name, [](unsigned char c) { return c < 32; })) fail("error.sheets.sheet_name");
    std::wstring wide(size, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(), static_cast<int>(name.size()), wide.data(), size);
    return wide;
}

struct NameOrder {
    bool operator()(const std::wstring& a, const std::wstring& b) const {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};

std::string sheetPart(std::size_t id) { return "xl/worksheets/sheet" + std::to_string(id) + ".xml"; }

void relationship(XmlWriter& xml, std::string_view id, std::string_view type, std::string_view target) {
    xml.start("Relationship").attribute("Id", id).attribute("Type", std::string(officeRel) + "/" + std::string(type))
        .attribute("Target", target).end();
}

void writeStyles(XmlWriter& xml) {
    xml.start("styleSheet").attribute("xmlns", mainNs);
    xml.start("fonts").attribute("count", "2");
    xml.start("font").start("sz").attribute("val", "11").end().start("name").attribute("val", "Calibri").end().end();
    xml.start("font").start("b").end().start("sz").attribute("val", "11").end()
        .start("name").attribute("val", "Calibri").end().end().end();
    xml.start("fills").attribute("count", "3");
    for (const auto mode : {"none", "gray125", "solid"}) {
        xml.start("fill").start("patternFill").attribute("patternType", mode);
        if (std::string_view(mode) == "solid") xml.start("fgColor").attribute("rgb", "FFE5EBF2").end()
            .start("bgColor").attribute("indexed", "64").end();
        xml.end().end();
    }
    xml.end().start("borders").attribute("count", "1").start("border");
    for (const auto edge : {"left", "right", "top", "bottom", "diagonal"}) xml.start(edge).end();
    xml.end().end();
    const auto xf = [&](std::string_view font, std::string_view fill) -> XmlWriter& {
        return xml.start("xf").attribute("numFmtId", "0").attribute("fontId", font)
            .attribute("fillId", fill).attribute("borderId", "0");
    };
    xml.start("cellStyleXfs").attribute("count", "1");
    xf("0", "0").end().end();
    xml.start("cellXfs").attribute("count", "2");
    xf("0", "0").attribute("xfId", "0").end();
    xf("1", "2").attribute("xfId", "0").attribute("applyFont", "1").attribute("applyFill", "1").end().end();
    xml.start("cellStyles").attribute("count", "1").start("cellStyle").attribute("name", "Normal")
        .attribute("xfId", "0").attribute("builtinId", "0").end().end().end();
}

void writeSheet(XmlWriter& xml, const Sheet& sheet, Work& work) {
    xml.start("worksheet").attribute("xmlns", mainNs);
    std::vector<std::size_t> widths(width(sheet), 8);
    for (const auto& row : sheet.rows) {
        work.check();
        for (std::size_t c = 0; c < row.size(); ++c) {
            const auto& cellText = row[c];
            const auto length = utf16Length(cellText);
            if (length > 32767) fail("error.sheets.cell_length");
            widths[c] = std::max(widths[c], std::min<std::size_t>(80, length + 2));
        }
    }
    if (!widths.empty()) {
        xml.start("cols");
        for (std::size_t c = 0; c < widths.size(); ++c) {
            const auto n = std::to_string(c + 1);
            xml.start("col").attribute("min", n).attribute("max", n)
                .attribute("width", std::to_string(widths[c])).attribute("customWidth", "1").end();
        }
        xml.end();
    }
    xml.start("sheetData");
    for (std::size_t r = 0; r < sheet.rows.size(); ++r) {
        work.check();
        if ((r & 1023) == 0) work.tick("progress.sheets.rows", r, sheet.rows.size());
        xml.start("row").attribute("r", std::to_string(r + 1));
        const auto& row = sheet.rows[r];
        for (std::size_t c = 0; c < row.size(); ++c) {
            const auto& value = row[c];
            xml.start("c").attribute("r", reference({r, c}));
            if (r < sheet.headerRows) xml.attribute("s", "1");
            if (isNumber(sheet, {r, c}, value)) xml.element("v", value);
            else xml.attribute("t", "inlineStr").start("is").start("t").attribute("xml:space", "preserve")
                .text(ooxmlText(value)).end().end();
            xml.end();
        }
        xml.end();
    }
    xml.end();
    if (!sheet.merges.empty()) {
        xml.start("mergeCells").attribute("count", std::to_string(sheet.merges.size()));
        for (const auto& span : sheet.merges) {
            work.check();
            xml.start("mergeCell").attribute("ref", reference(span.first) + ":" + reference(span.last)).end();
        }
        xml.end();
    }
    xml.end();
}

}

Workbook readXlsx(Package& package, Work& work) {
    const auto top = relations(package, "_rels/.rels");
    std::string bookPart;
    for (const auto& [id, relation] : top) {
        if (!typeIs(relation, "officeDocument")) continue;
        if (!bookPart.empty()) fail();
        bookPart = resolve({}, relation);
    }
    if (bookPart.empty()) fail();
    const auto refs = bookRefs(package, bookPart, work);
    const auto links = relations(package, relPart(bookPart));
    SharedStrings shared;
    Styles styles;
    bool hasShared = false, hasStyles = false;
    for (const auto& [id, link] : links) {
        if (typeIs(link, "styles")) {
            if (std::exchange(hasStyles, true)) fail();
            styles = readStyles(package, resolve(bookPart, link), work);
        } else if (typeIs(link, "sharedStrings")) {
            if (std::exchange(hasShared, true)) fail();
            shared = strings(package, resolve(bookPart, link), work);
        }
    }
    Workbook result;
    std::size_t done = 0;
    for (const auto& ref : refs.sheets) {
        work.tick("progress.sheets.read", done++, refs.sheets.size());
        const auto link = links.find(ref.id);
        if (link == links.end()) fail();
        if (!typeIs(link->second, "worksheet")) {
            work.notice("notice.sheets.non_grid_sheet");
            continue;
        }
        Sheet sheet;
        sheet.name = ref.name;
        sheet.visibility = ref.visibility;
        sheet.inferNumbers = false;
        package.xml(resolve(bookPart, link->second), [&](XmlReader& xml) {
            const auto ns = spreadsheetRoot(xml, "worksheet");
            bool seenRows = false;
            children(xml, [&](auto name, auto uri) {
                if (uri != ns) return false;
                if (name == "sheetData") {
                    if (std::exchange(seenRows, true)) fail();
                    sheetRows(xml, ns, sheet, styles, shared, refs.date1904, work);
                } else if (name == "mergeCells") sheetMerges(xml, ns, sheet, work);
                else return false;
                return true;
            });
            if (!seenRows) fail();
        });
        nameSheet(result, std::move(sheet), work);
    }
    work.tick("progress.sheets.read", done, refs.sheets.size());
    return result;
}

void writeXlsx(ZipWriter& archive, const Workbook& book, Work& work) {
    std::set<std::wstring, NameOrder> used;
    std::vector<std::string> names;
    if (book.empty()) fail(invalid);
    bool visible = false;
    for (const auto& sheet : book) {
        const auto& name = names.emplace_back(sheet.name.empty() ? "Sheet " + std::to_string(names.size() + 1) : sheet.name);
        if (!used.insert(wideName(name)).second) fail("error.sheets.sheet_name");
        visible |= sheet.visibility == Visibility::Visible;
    }
    if (!visible) fail("error.sheets.visibility");
    xmlPart(archive, "[Content_Types].xml", work, [&](XmlWriter& xml) {
        xml.start("Types").attribute("xmlns", contentNs);
        xml.start("Default").attribute("Extension", "rels")
            .attribute("ContentType", "application/vnd.openxmlformats-package.relationships+xml").end();
        xml.start("Default").attribute("Extension", "xml").attribute("ContentType", "application/xml").end();
        const auto part = [&](std::string_view name, std::string_view type) {
            xml.start("Override").attribute("PartName", name).attribute("ContentType", type).end();
        };
        part("/xl/workbook.xml", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml");
        part("/xl/styles.xml", "application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml");
        for (std::size_t i = 1; i <= book.size(); ++i) {
            part("/" + sheetPart(i), "application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml");
        }
        xml.end();
    });
    xmlPart(archive, "_rels/.rels", work, [&](XmlWriter& xml) {
        xml.start("Relationships").attribute("xmlns", packageRel);
        relationship(xml, "rId1", "officeDocument", "xl/workbook.xml");
        xml.end();
    });
    xmlPart(archive, "xl/_rels/workbook.xml.rels", work, [&](XmlWriter& xml) {
        xml.start("Relationships").attribute("xmlns", packageRel);
        relationship(xml, "styles", "styles", "styles.xml");
        for (std::size_t i = 1; i <= book.size(); ++i) {
            relationship(xml, "rId" + std::to_string(i), "worksheet", std::string_view(sheetPart(i)).substr(3));
        }
        xml.end();
    });
    xmlPart(archive, "xl/workbook.xml", work, [&](XmlWriter& xml) {
        xml.start("workbook").attribute("xmlns", mainNs).attribute("xmlns:r", officeRel);
        const auto active = std::ranges::find_if(book, [](const auto& sheet) { return sheet.visibility == Visibility::Visible; });
        xml.start("bookViews").start("workbookView").attribute("activeTab", std::to_string(active - book.begin())).end().end();
        xml.start("sheets");
        for (std::size_t i = 0; i < book.size(); ++i) {
            const auto id = std::to_string(i + 1);
            xml.start("sheet").attribute("name", ooxmlText(names[i])).attribute("sheetId", id).attribute("r:id", "rId" + id);
            if (book[i].visibility != Visibility::Visible) {
                xml.attribute("state", book[i].visibility == Visibility::VeryHidden ? "veryHidden" : "hidden");
            }
            xml.end();
        }
        xml.end().end();
    });
    xmlPart(archive, "xl/styles.xml", work, writeStyles);
    for (std::size_t i = 0; i < book.size(); ++i) {
        work.tick("progress.sheets.write", i, book.size());
        xmlPart(archive, sheetPart(i + 1), work, [&](XmlWriter& xml) { writeSheet(xml, book[i], work); });
    }
    work.tick("progress.sheets.write", book.size(), book.size());
}

}

