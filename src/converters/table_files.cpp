#include "parts.h"

#include "documents/convert.h"
#include "formats/encoding.h"
#include "formats/io.h"
#include "shared/strings.h"
#include "sheets/sheets.h"

#include <windows.h>

#include <algorithm>
#include <set>

namespace mt::converters {
namespace {

using sheets::Workbook;

constexpr std::string_view csvMark = "\xEF\xBB\xBF";
constexpr std::size_t maxNameUnits = 31;

std::string cleanName(std::string_view name) {
    std::string result;
    std::size_t units = 0;
    for (std::size_t at = 0; at < name.size();) {
        const auto lead = static_cast<unsigned char>(name[at]);
        const std::size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        units += length == 4 ? 2 : 1;
        if (units > maxNameUnits) break;
        const bool forbidden = lead < 0x20 || std::string_view("[]:*?/\\'\"<>|").find(name[at]) != std::string_view::npos;
        if (forbidden) result += '_';
        else result += name.substr(at, length);
        at += length;
    }
    while (!result.empty() && (result.back() == ' ' || result.back() == '.')) result.pop_back();
    return result.empty() ? "Sheet" : result;
}

std::string shortened(std::string name, std::size_t drop) {
    for (; drop && !name.empty(); --drop) {
        while (name.size() > 1 && (static_cast<unsigned char>(name.back()) & 0xC0) == 0x80) name.pop_back();
        name.pop_back();
    }
    return name;
}

std::wstring lowered(std::string_view name) {
    auto text = utf8ToWide(name).value_or(L"");
    CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
    return text;
}

void nameSheets(Workbook& book) {
    std::set<std::wstring> used;
    for (auto& sheet : book) {
        const auto base = cleanName(sheet.name);
        auto name = base;
        for (unsigned number = 2; !used.insert(lowered(name)).second; ++number) {
            const auto suffix = " (" + std::to_string(number) + ")";
            const auto units = lowered(base).size() + suffix.size();
            name = shortened(base, units > maxNameUnits ? units - maxNameUnits : 0) + suffix;
        }
        sheet.name = std::move(name);
    }
}

void keepVisible(Workbook& book) {
    const auto visible = [](const sheets::Sheet& sheet) { return sheet.visibility == sheets::Visibility::Visible; };
    if (std::ranges::any_of(book, visible)) std::erase_if(book, [&](const auto& sheet) { return !visible(sheet); });
    std::erase_if(book, [count = book.size()](const auto& sheet) { return count > 1 && sheet.rows.empty(); });
}

void square(data::Table& table) {
    std::size_t columns = 0;
    for (const auto& row : table) columns = std::max(columns, row.size());
    if (columns == 0) table.clear();
    for (auto& row : table) row.resize(columns);
}

void nameColumns(data::Table& table) {
    if (table.empty()) return;
    std::set<std::string> used;
    for (std::size_t column = 0; auto& cell : table.front()) {
        ++column;
        const auto base = cell.empty() ? "column " + std::to_string(column) : cell;
        auto name = base;
        for (unsigned number = 2; !used.insert(name).second; ++number) name = base + " (" + std::to_string(number) + ")";
        cell = std::move(name);
    }
}

char listSeparator() {
    wchar_t text[8]{};
    return GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SLIST, text, 8) > 0 && text[0] == L';' ? ';' : ',';
}

class Tables {
public:
    explicit Tables(const FileJob& job) : job_(job) { options_.stop = job.stop; }

    ConvertResult run() {
        if (!read()) return failed(error_, detail_);
        if (job_.to == "xlsx") return book(sheets::Format::Xlsx);
        if (job_.to == "ods") return book(sheets::Format::Ods);
        if (job_.to == "sqlite") return database();
        keepVisible(book_);
        if (book_.empty()) book_.emplace_back();
        if (job_.to == "html") return book(sheets::Format::Html);
        if (job_.to == "pdf") return pages();
        if (job_.to == "json") return json();
        return delimited(job_.to == "tsv" ? data::TableFormat::Tsv : data::TableFormat::Csv);
    }

private:
    template<class T>
    bool keep(const data::Result<T>& result) {
        if (!result.errorKey.empty()) {
            error_ = result.errorKey;
            return false;
        }
        for (const auto& notice : result.notices) {
            if (std::ranges::none_of(notices_, [&](const Warning& known) { return known.key == notice.key; })) notices_.push_back({std::string(notice.key), std::string(notice.detail)});
        }
        return true;
    }

    bool take(data::Result<Workbook> result) {
        if (!keep(result)) return false;
        book_ = std::move(result.value);
        return true;
    }

    bool take(data::Table rows) {
        auto& sheet = book_.emplace_back();
        sheet.name = wideToUtf8(job_.input.stem().native()).value_or("");
        sheet.rows = std::move(rows);
        return true;
    }

    bool read() {
        if (job_.from == "xlsx") return take(sheets::readWorkbook(sheets::Format::Xlsx, job_.input, options_));
        if (job_.from == "xlsm") return take(sheets::readWorkbook(sheets::Format::Xlsm, job_.input, options_));
        if (job_.from == "ods") return take(sheets::readWorkbook(sheets::Format::Ods, job_.input, options_));
        if (job_.from == "sqlite") return take(sheets::readSqlite(job_.input, options_));
        const auto bytes = formats::readFileBytes(job_.input, data::maxBytes);
        if (!bytes) return stopped(bytes.error());
        const auto text = formats::decodeText(*bytes);
        if (!text) return stopped(text.error());
        if (job_.from == "json") {
            const auto value = data::readValue(data::Format::Json, text->utf8, job_.stop);
            if (!keep(value)) return false;
            auto rows = data::objectsToTable(value.value, job_.stop);
            return keep(rows) && take(std::move(rows.value));
        }
        auto rows = data::readTable(job_.from == "tsv" ? data::TableFormat::Tsv : data::TableFormat::Csv, text->utf8, {}, job_.stop);
        return keep(rows) && take(std::move(rows.value.rows));
    }

    bool stopped(const formats::Error& error) {
        error_ = error.key;
        detail_ = error.detail;
        return false;
    }

    ConvertResult finish(ConvertResult result) const {
        if (!result.errorKey.empty()) return result;
        auto warnings = notices_;
        if (std::ranges::any_of(warnings, [](const Warning& known) { return known.key == "notice.sheets.missing_cache"; }))
            std::erase_if(warnings, [](const Warning& known) { return known.key == "notice.sheets.formulas"; });
        warn(result, warnings);
        return result;
    }

    ConvertResult finish(const data::Result<std::filesystem::path>& saved) {
        if (!keep(saved)) return failed(error_);
        ConvertResult result;
        result.output = saved.value;
        return finish(std::move(result));
    }

    ConvertResult book(sheets::Format format) {
        nameSheets(book_);
        return finish(sheets::writeWorkbook(format, job_.output, book_, options_));
    }

    ConvertResult database() {
        std::erase_if(book_, [](const auto& sheet) { return sheet.rows.empty(); });
        nameSheets(book_);
        return finish(sheets::writeSqlite(job_.output, book_, options_));
    }

    ConvertResult pages() {
        documents::Document document;
        for (std::size_t index = 0; index < book_.size(); ++index) {
            auto page = sheets::sheetToDocument(book_[index], options_);
            if (!keep(page)) return failed(error_);
            if (index == 0) {
                document = std::move(page.value);
                document.title = wideToUtf8(job_.input.stem().native()).value_or("");
                if (book_.size() == 1) break;
                document.blocks.insert(document.blocks.begin(), title(index));
                continue;
            }
            document.blocks.push_back(title(index));
            if (page.value.page.widthPt > document.page.widthPt) document.page = page.value.page;
            std::ranges::move(page.value.blocks, std::back_inserter(document.blocks));
        }
        documents::ConvertOptions options;
        options.stop = job_.stop;
        auto written = documents::writeDocument(std::move(document), job_.output, options);
        if (!written) return failed(written.error().key, written.error().detail);
        ConvertResult result;
        result.output = std::move(written->output);
        return finish(std::move(result));
    }

    documents::Block title(std::size_t index) const {
        documents::Block block;
        block.kind = documents::Block::Kind::Heading;
        block.level = 2;
        block.afterPt = 6;
        block.pageBreakBefore = index != 0;
        auto& run = block.content.emplace_back();
        run.text = book_[index].name;
        run.style.font = "Arial";
        run.style.sizePt = 13;
        run.style.bold = true;
        return block;
    }

    ConvertResult json() {
        auto tables = sheets::sheetsToTables(book_, options_);
        if (!keep(tables)) return failed(error_);
        for (auto& table : tables.value) square(table);
        data::Value::Object all;
        nameSheets(book_);
        for (std::size_t index = 0; index < book_.size(); ++index) {
            nameColumns(tables.value[index]);
            auto objects = data::tableToObjects(tables.value[index], job_.stop);
            if (!keep(objects)) return failed(error_);
            all.emplace_back(book_[index].name, std::move(objects.value));
        }
        const auto text = data::writeValue(data::Format::Json, all.size() == 1 ? all.front().second : data::Value{std::move(all)}, job_.stop);
        if (!keep(text)) return failed(error_);
        return finish(saveBytes(job_.output, text.value));
    }

    ConvertResult delimited(data::TableFormat format) {
        auto tables = sheets::sheetsToTables(book_, options_);
        if (!keep(tables)) return failed(error_);
        for (auto& table : tables.value) square(table);
        nameSheets(book_);
        std::vector<std::string> texts;
        for (const auto& table : tables.value) {
            auto text = data::writeTable(format, table, {format == data::TableFormat::Csv ? listSeparator() : '\0', '\0'}, job_.stop);
            if (!keep(text)) return failed(error_);
            texts.push_back(format == data::TableFormat::Csv ? std::string(csvMark) + text.value : std::move(text.value));
        }
        ConvertResult first;
        for (std::size_t index = 0; index < texts.size(); ++index) {
            auto saved = saveBytes(sheetFile(index), texts[index]);
            if (!saved.errorKey.empty()) {
                std::error_code error;
                if (!first.output.empty()) std::filesystem::remove(first.output, error);
                for (const auto& page : first.morePages) std::filesystem::remove(page, error);
                return saved;
            }
            if (index == 0) first = std::move(saved);
            else first.morePages.push_back(std::move(saved.output));
        }
        return finish(std::move(first));
    }

    std::filesystem::path sheetFile(std::size_t index) const {
        if (book_.size() == 1) return job_.output;
        const auto name = job_.output.stem().native() + L" - " + utf8ToWide(book_[index].name).value_or(std::to_wstring(index + 1));
        return job_.output.parent_path() / (name + job_.output.extension().native());
    }

    const FileJob& job_;
    sheets::Options options_;
    Workbook book_;
    std::string error_, detail_;
    std::vector<Warning> notices_;
};

}

ConvertResult convertTable(const FileJob& job) {
    return Tables(job).run();
}

}
