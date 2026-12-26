#include "detail.h"

#include <tuple>

namespace mt::sheets::detail {

void grow(Sheet& sheet, std::size_t rows, Work& work) {
    if (rows > maxRows) fail("error.sheets.rows");
    if (rows <= sheet.rows.size()) return;
    work.charge(work.rows, rows - sheet.rows.size(), maxCells);
    sheet.rows.resize(rows);
}

void setCell(Sheet& sheet, Address address, std::string value, Work& work, bool numeric) {
    if (address.column >= maxColumns) fail("error.sheets.columns");
    grow(sheet, address.row + 1, work);
    auto& row = sheet.rows[address.row];
    if (row.size() <= address.column) {
        work.charge(work.cells, address.column + 1 - row.size(), maxCells);
        row.resize(address.column + 1);
    }
    work.text(value.size());
    row[address.column] = std::move(value);
    if (numeric && safeNumber(row[address.column])) sheet.numbers.push_back(address);
}

std::size_t width(const Sheet& sheet) {
    std::size_t columns = 0;
    for (const auto& row : sheet.rows) columns = std::max(columns, row.size());
    for (const auto& merge : sheet.merges) columns = std::max(columns, merge.last.column + 1);
    return columns;
}

void nameSheet(Workbook& book, Sheet sheet, Work& work) {
    work.check();
    if (book.size() >= maxSheets) fail(limit);
    if (sheet.name.empty()) sheet.name = "Sheet " + std::to_string(book.size() + 1);
    if (sheet.name.size() > 4096) fail(limit);
    std::sort(sheet.numbers.begin(), sheet.numbers.end());
    validateMerges(sheet, work);
    book.push_back(std::move(sheet));
}

Spans::Spans(const std::vector<Merge>& merges) {
    pending_.reserve(merges.size());
    for (const auto& merge : merges) pending_.push_back(&merge);
    std::sort(pending_.begin(), pending_.end(), [](const Merge* a, const Merge* b) {
        return a->first < b->first;
    });
}

void Spans::row(std::size_t index) {
    const auto expire = [&](std::size_t at) {
        while (!ends_.empty() && ends_.begin()->first < at) {
            active_.erase(ends_.begin()->second);
            ends_.erase(ends_.begin());
        }
    };
    while (next_ < pending_.size() && pending_[next_]->first.row <= index) {
        const auto* merge = pending_[next_++];
        expire(merge->first.row);
        const auto column = merge->first.column;
        const auto after = active_.lower_bound(column);
        if ((after != active_.end() && after->first <= merge->last.column)
            || (after != active_.begin() && std::prev(after)->second->last.column >= column)) fail(invalid);
        active_.emplace_hint(after, column, merge);
        ends_.emplace(merge->last.row, column);
    }
    expire(index);
}

void validateMerges(const Sheet& sheet, Work& work) {
    if (sheet.merges.size() > 1000000) fail(limit);
    for (const auto& merge : sheet.merges) {
        work.check();
        if (merge.first.row > merge.last.row || merge.first.column > merge.last.column
            || merge.first == merge.last || merge.last.row >= maxRows || merge.last.column >= maxColumns) fail(invalid);
    }
    Spans spans(sheet.merges);
    spans.row(maxRows);
}

void validateSheet(const Sheet& sheet, Work& work) {
    if (sheet.rows.size() > maxRows) fail("error.sheets.rows");
    if (sheet.name.size() > 4096 || sheet.headerRows > maxRows || sheet.numbers.size() > maxCells) fail(limit);
    if (!std::is_sorted(sheet.numbers.begin(), sheet.numbers.end())) fail(invalid);
    work.charge(work.rows, sheet.rows.size(), maxCells);
    work.text(sheet.name.size());
    for (const auto& row : sheet.rows) {
        if (row.size() > maxColumns) fail("error.sheets.columns");
        work.charge(work.cells, row.size(), maxCells);
        for (const auto& cell : row) work.text(cell.size());
    }
    validateMerges(sheet, work);
}

void validate(const Workbook& book, Work& work) {
    if (book.size() > maxSheets) fail(limit);
    for (const auto& sheet : book) validateSheet(sheet, work);
}

bool isNumber(const Sheet& sheet, Address address, std::string_view text) {
    return (sheet.inferNumbers || std::binary_search(sheet.numbers.begin(), sheet.numbers.end(), address))
        && safeNumber(text);
}

std::string readText(XmlReader& xml) {
    std::string result;
    for (;;) {
        switch (next(xml)) {
        case XmlEvent::Text: append(result, xml.text()); break;
        case XmlEvent::StartElement: fail();
        case XmlEvent::EndElement: return result;
        case XmlEvent::EndDocument: fail();
        default: break;
        }
    }
}

std::string readRichText(XmlReader& xml, std::string_view ns) {
    std::string result;
    std::size_t depth = 1;
    while (depth) {
        const auto event = next(xml);
        if (event == XmlEvent::EndElement) --depth;
        if (event == XmlEvent::EndDocument) fail();
        if (event != XmlEvent::StartElement) continue;
        if (xml.namespaceUri() != ns) {
            require(xml.skipElement());
        } else if (xml.localName() == "t") {
            append(result, decodeOoxml(readText(xml)));
        } else if (xml.localName() == "r") {
            ++depth;
        } else {
            require(xml.skipElement());
        }
    }
    return result;
}

ZipReader Package::openZip(const std::filesystem::path& source) {
    auto file = take(InputFile::open(source), io);
    if (file->size() > maxFile) fail(limit);
    return take(ZipReader::open(std::shared_ptr<RandomAccess>(std::move(file)), {.nameEncoding = {}, .maxEntries = maxZipEntries}));
}

Package::Package(const std::filesystem::path& source, Work& work) : work_(work), zip_(openZip(source)) {}

std::unique_ptr<ByteSource> Package::open(std::string_view name) {
    const auto* entry = zip_.find(name);
    if (!entry || entry->directory || entry->link) fail();
    if (entry->encrypted) fail("error.sheets.encrypted");
    if (entry->size > maxPart
        || (entry->size > (std::uint64_t{64} << 20) && (entry->size >> 9) > entry->compressedSize)
        || entry->size > maxPackage - work_.package) fail(limit);
    work_.package += entry->size;
    return take(zip_.openEntry(*entry, work_.options.stop));
}

void addPart(ZipWriter& archive, std::string_view name, std::string_view bytes, Work& work, ZipMethod method) {
    work.check();
    if (bytes.size() > maxPart || bytes.size() > maxPackage - work.package) fail(limit);
    work.package += bytes.size();
    require(archive.add(name, asBytes(bytes), {.method = method, .level = DeflateLevel::Fast,
        .modifiedUnix = {}, .expectedSize = {}, .stop = work.options.stop}), io);
}

}

namespace mt::sheets {

Result<Workbook> readWorkbook(Format format, const std::filesystem::path& source, const Options& options) noexcept {
    return detail::guard<Workbook>(options, [&](detail::Work& work) {
        work.tick("progress.sheets.read", 0);
        if (format == Format::Html) return detail::readHtml(source, work);
        detail::Package package(source, work);
        switch (format) {
        case Format::Xlsm:
            work.notice("notice.sheets.macros");
            [[fallthrough]];
        case Format::Xlsx: return detail::readXlsx(package, work);
        case Format::Ods: return detail::readOds(package, work);
        default: detail::fail(detail::invalid);
        }
    });
}

Result<std::filesystem::path> writeWorkbook(Format format, const std::filesystem::path& target,
                                           const Workbook& workbook, const Options& options) noexcept {
    return detail::guard<std::filesystem::path>(options, [&](detail::Work& work) {
        work.tick("progress.sheets.write", 0);
        detail::validate(workbook, work);
        if (format == Format::Xlsm) detail::fail("error.sheets.unsupported");
        auto file = detail::take(formats::OutputFile::create(target), detail::io);
        if (format == Format::Html) {
            detail::writeHtml(*file, workbook, work);
        } else {
            formats::ZipWriter archive(*file);
            if (format == Format::Xlsx) detail::writeXlsx(archive, workbook, work);
            else if (format == Format::Ods) detail::writeOds(archive, workbook, work);
            else detail::fail(detail::invalid);
            detail::require(archive.finish(), detail::io);
        }
        work.check();
        return detail::take(file->commit(), detail::io);
    });
}

Result<std::vector<data::Table>> sheetsToTables(const Workbook& workbook, const Options& options) noexcept {
    return detail::guard<std::vector<data::Table>>(options, [&](detail::Work& work) {
        detail::validate(workbook, work);
        std::vector<data::Table> result;
        result.reserve(workbook.size());
        for (const auto& sheet : workbook) {
            work.tick("progress.sheets.convert", result.size(), workbook.size());
            auto& table = result.emplace_back();
            table.reserve(sheet.rows.size());
            for (const auto& row : sheet.rows) {
                work.check();
                table.push_back(row);
            }
            for (const auto& merge : sheet.merges) {
                work.check();
                if (merge.last.row >= table.size()) {
                    work.charge(work.rows, merge.last.row + 1 - table.size(), maxCells);
                    table.resize(merge.last.row + 1);
                }
            }
            detail::Spans spans(sheet.merges);
            for (std::size_t r = 0; r < table.size(); ++r) {
                work.check();
                spans.row(r);
                if (spans.active().empty()) continue;
                auto& row = table[r];
                const auto columns = spans.active().rbegin()->second->last.column + 1;
                if (columns > row.size()) {
                    work.charge(work.cells, columns - row.size(), maxCells);
                    row.resize(columns);
                }
            }
            if (!sheet.merges.empty()) work.notice("notice.sheets.merge_layout");
        }
        work.tick("progress.sheets.convert", result.size(), workbook.size());
        return result;
    });
}

Result<documents::Document> sheetToDocument(const Sheet& sheet, const Options& options) noexcept {
    return detail::guard<documents::Document>(options, [&](detail::Work& work) {
        detail::validateSheet(sheet, work);
        return detail::PrintedSheet(sheet, work).document();
    });
}

}
