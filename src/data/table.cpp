#include "detail.h"

#include <optional>

namespace mt::data {
namespace {

using namespace detail;

struct TableStats {
    bool valid = true;
    std::size_t records = 0;
    std::size_t width = 0;
    std::size_t multi = 0;
    std::size_t matched = 0;
    std::size_t quoted = 0;
    std::size_t loose = 0;
};

bool lineEnd(char c) { return c == '\r' || c == '\n'; }

void terminator(Cursor& cursor) {
    if (!cursor.eat("\r\n")) cursor.take();
}

Dialect tableDialect(TableFormat format, Dialect dialect, bool writing) {
    if (format != TableFormat::Csv && format != TableFormat::Tsv) fail("error.data.format");
    if (!dialect.delimiter && (writing || format == TableFormat::Tsv)) {
        dialect.delimiter = format == TableFormat::Csv ? ',' : '\t';
    }
    if (!dialect.quote && writing) dialect.quote = '"';
    if ((dialect.delimiter != '\0' && dialect.delimiter != ',' && dialect.delimiter != ';' &&
         dialect.delimiter != '\t' && dialect.delimiter != '|') ||
        (format == TableFormat::Tsv && dialect.delimiter != '\t') ||
        (dialect.quote != '\0' && dialect.quote != '"' && dialect.quote != '\'')) fail("error.data.dialect");
    return dialect;
}

bool field(Cursor& cursor, Dialect dialect, std::string* out, TableStats& stats) {
    const auto delimiter = dialect.delimiter;
    const auto quoteChar = dialect.quote;
    if (cursor.peek() != quoteChar || cursor.rest.empty()) {
        const auto original = cursor.rest;
        while (!cursor.rest.empty() && cursor.peek() != delimiter && !lineEnd(cursor.peek())) cursor.take();
        if (out) out->append(original.substr(0, original.size() - cursor.rest.size()));
        return true;
    }
    cursor.take();
    while (!cursor.rest.empty()) {
        const auto c = cursor.take();
        if (c == quoteChar) {
            if (cursor.peek() != quoteChar || cursor.rest.empty()) {
                ++stats.quoted;
                if (cursor.rest.empty() || cursor.peek() == delimiter || lineEnd(cursor.peek())) return true;
                ++stats.loose;
                const auto original = cursor.rest;
                while (!cursor.rest.empty() && cursor.peek() != delimiter && !lineEnd(cursor.peek())) cursor.take();
                if (out) out->append(original.substr(0, original.size() - cursor.rest.size()));
                return true;
            }
            cursor.take();
        }
        if (out) out->push_back(c);
    }
    return false;
}

TableStats scanTable(std::string_view input, Dialect dialect, Work& work, Table* table = nullptr) {
    Cursor cursor{input, work};
    TableStats stats;
    std::size_t cells = 0;
    while (!cursor.rest.empty()) {
        work.check();
        Row row;
        std::size_t width = 0;
        do {
            if (table && ++cells > maxItems) fail("error.data.limit");
            ++width;
            if (table) row.emplace_back();
            if (!field(cursor, dialect, table ? &row.back() : nullptr, stats)) {
                stats.valid = false;
                return stats;
            }
        } while (cursor.eat(std::string_view(&dialect.delimiter, 1)));
        if (!cursor.rest.empty()) terminator(cursor);
        if (table) table->push_back(std::move(row));
        if (stats.records == 0) stats.width = width;
        ++stats.records;
        if (width > 1) ++stats.multi;
        if (width == stats.width) ++stats.matched;
    }
    return stats;
}

int consistency(const TableStats& stats) {
    if (stats.multi == 0) return 0;
    if (stats.matched == stats.records && stats.width > 1) return 2;
    return 1;
}

bool better(const TableStats& candidate, const TableStats& best) {
    if (!candidate.valid) return false;
    if (!best.valid) return true;
    if ((candidate.loose == 0) != (best.loose == 0)) return candidate.loose == 0;
    if (consistency(candidate) != consistency(best)) return consistency(candidate) > consistency(best);
    if (candidate.quoted != best.quoted) return candidate.quoted > best.quoted;
    if (candidate.multi != best.multi) return candidate.multi > best.multi;
    return candidate.width > best.width;
}

Dialect detect(std::string_view input, Dialect requested, Work& work) {
    if (requested.delimiter && requested.quote) return requested;
    Dialect found = requested;
    TableStats best;
    best.valid = false;
    std::optional<Dialect> semicolon;
    for (const char delimiter : ",;\t|"sv) {
        if (requested.delimiter && requested.delimiter != delimiter) continue;
        for (const char quoteChar : "\"'"sv) {
            if (requested.quote && requested.quote != quoteChar) continue;
            const Dialect candidate{delimiter, quoteChar};
            const auto stats = scanTable(input, candidate, work);
            if (!requested.quote && quoteChar == '\'' && stats.quoted == 0) continue;
            if (delimiter == ';' && stats.valid && !stats.loose && consistency(stats) == 2 && !semicolon) semicolon = candidate;
            if (better(stats, best)) {
                found = candidate;
                best = stats;
            }
        }
    }
    if (!best.valid) fail("error.data.table_quote");
    if (found.delimiter == ',' && semicolon) return *semicolon;
    return found;
}

std::size_t checkTable(const Table& table, Work& work, bool rectangular) {
    if (table.empty()) return 0;
    const auto width = table.front().size();
    if (table.size() > maxItems) fail("error.data.limit");
    for (const auto& row : table) {
        if (rectangular && row.size() != width) fail("error.data.table_shape");
        work.count(row.size());
        for (const auto& cell : row) {
            work.charge(cell.size());
            validateText(cell, work);
        }
    }
    return width;
}

void writeCell(Sink& out, std::string_view cell, Dialect dialect, Work& work, bool force) {
    if (!force && cell.find(dialect.delimiter) == cell.npos && cell.find(dialect.quote) == cell.npos &&
        cell.find_first_of("\r\n") == cell.npos) {
        out.add(cell);
        return;
    }
    out.put(dialect.quote);
    Cursor cursor{cell, work};
    while (!cursor.rest.empty()) {
        const auto c = cursor.take();
        if (c == dialect.quote) out.put(c);
        out.put(c);
    }
    out.put(dialect.quote);
}

std::string tableCell(const Value& value, Work& work) {
    if (const auto* text = std::get_if<std::string>(&value.data)) return *text;
    work.notice("notice.data.type_loss");
    if (const auto* number = std::get_if<Number>(&value.data)) return number->text;
    if (const auto* date = std::get_if<DateTime>(&value.data)) return date->text;
    if (std::holds_alternative<Value::Object>(value.data) || std::holds_alternative<Value::Array>(value.data)) {
        work.notice("notice.data.structure_loss");
    }
    auto encoded = writeValue(Format::Json, value, work.stop);
    if (!encoded) fail(encoded.errorKey);
    for (const auto& notice : encoded.notices) work.notice(notice.key);
    encoded.value.pop_back();
    return std::move(encoded.value);
}

void checkAxis(TableAxis axis) {
    if (axis != TableAxis::Rows && axis != TableAxis::Columns) fail("error.data.table_shape");
}

Row::const_iterator boundary(const Row& row, std::size_t index) {
    return row.begin() + static_cast<Row::difference_type>(index);
}

}

Result<DelimitedTable> readTable(TableFormat format, std::string_view input, Dialect dialect,
                                std::stop_token stop) noexcept {
    return guard<DelimitedTable>(stop, [&](Work& work) {
        input = inputText(input, work);
        dialect = detect(input, tableDialect(format, dialect, false), work);
        DelimitedTable result{{}, dialect};
        if (!scanTable(input, dialect, work, &result.rows).valid) fail("error.data.table_quote");
        return result;
    });
}

Result<std::string> writeTable(TableFormat format, const Table& table, Dialect dialect, std::stop_token stop) noexcept {
    return guard<std::string>(stop, [&](Work& work) {
        dialect = tableDialect(format, dialect, true);
        checkTable(table, work, false);
        Sink out;
        for (const auto& row : table) {
            work.check();
            if (row.empty()) fail("error.data.table_shape");
            bool first = true;
            for (const auto& cell : row) {
                if (!std::exchange(first, false)) out.put(dialect.delimiter);
                writeCell(out, cell, dialect, work, row.size() == 1 && cell.empty());
            }
            out.add("\r\n");
        }
        return std::move(out.text);
    });
}

Result<Table> objectsToTable(const Value& objects, std::stop_token stop) noexcept {
    return guard<Table>(stop, [&](Work& work) {
        validateValue(objects, work);
        const auto* array = std::get_if<Value::Array>(&objects.data);
        if (!array) fail("error.data.table_shape");
        if (array->empty()) return Table{};
        std::map<std::string_view, std::size_t> columns;
        Row header;
        for (const auto& value : *array) {
            const auto* object = std::get_if<Value::Object>(&value.data);
            if (!object) fail("error.data.table_shape");
            for (const auto& [key, child] : *object) {
                work.check();
                if (columns.emplace(key, columns.size()).second) header.push_back(key);
            }
        }
        if (header.empty()) fail("error.data.table_shape");
        if (header.size() > maxItems / (array->size() + 1)) fail("error.data.limit");
        std::size_t outputBytes = 0;
        const auto charge = [&](std::size_t length) {
            if (length > maxBytes - outputBytes) fail("error.data.limit");
            outputBytes += length;
        };
        for (const auto& key : header) charge(key.size());
        Table result;
        result.reserve(array->size() + 1);
        result.push_back(std::move(header));
        for (const auto& value : *array) {
            work.check();
            const auto& object = std::get<Value::Object>(value.data);
            if (object.size() != columns.size()) work.notice("notice.data.missing_cell");
            Row row(columns.size());
            for (const auto& [key, child] : object) {
                auto cell = tableCell(child, work);
                charge(cell.size());
                row[columns.at(key)] = std::move(cell);
            }
            result.push_back(std::move(row));
        }
        return result;
    });
}

Result<Value> tableToObjects(const Table& table, std::stop_token stop) noexcept {
    return guard<Value>(stop, [&](Work& work) -> Value {
        const auto width = checkTable(table, work, true);
        if (table.empty()) return {Value::Array{}};
        if (width == 0) fail("error.data.table_shape");
        const auto& header = table.front();
        std::set<std::string_view> unique;
        std::size_t headerBytes = 0;
        for (const auto& name : header) {
            work.check();
            if (!unique.insert(name).second) fail("error.data.duplicate_key");
            headerBytes += name.size();
        }
        const auto rows = table.size() - 1;
        if (rows > (maxItems - 1) / (width + 1)) fail("error.data.limit");
        if (rows != 0 && headerBytes > (maxBytes - (work.bytes - headerBytes)) / rows) fail("error.data.limit");
        Value::Array result;
        result.reserve(rows);
        for (std::size_t i = 1; i < table.size(); ++i) {
            work.check();
            Value::Object object;
            object.reserve(width);
            for (std::size_t j = 0; j < width; ++j) object.emplace_back(header[j], Value{table[i][j]});
            result.push_back({std::move(object)});
        }
        return {std::move(result)};
    });
}

Result<std::pair<Table, Table>> splitTable(const Table& table, TableAxis axis, std::size_t index,
                                           std::stop_token stop) noexcept {
    return guard<std::pair<Table, Table>>(stop, [&](Work& work) {
        checkAxis(axis);
        const auto width = checkTable(table, work, axis == TableAxis::Columns);
        std::pair<Table, Table> result;
        if (axis == TableAxis::Rows) {
            if (index > table.size()) fail("error.data.table_shape");
            for (std::size_t i = 0; i < table.size(); ++i) {
                work.check();
                (i < index ? result.first : result.second).push_back(table[i]);
            }
        } else {
            if (index > width) fail("error.data.table_shape");
            for (const auto& row : table) {
                work.check();
                result.first.emplace_back(row.begin(), boundary(row, index));
                result.second.emplace_back(boundary(row, index), row.end());
            }
        }
        return result;
    });
}

Result<Table> mergeTables(const Table& first, const Table& second, TableAxis axis, std::stop_token stop) noexcept {
    return guard<Table>(stop, [&](Work& work) {
        checkAxis(axis);
        const auto firstWidth = checkTable(first, work, true);
        const auto secondWidth = checkTable(second, work, true);
        Table result;
        if (axis == TableAxis::Rows) {
            if (!first.empty() && !second.empty() && firstWidth != secondWidth) fail("error.data.table_shape");
            if (second.size() > maxItems - first.size()) fail("error.data.limit");
            result.reserve(first.size() + second.size());
            for (const auto* source : {&first, &second}) {
                for (const auto& row : *source) {
                    work.check();
                    result.push_back(row);
                }
            }
        } else {
            if (first.size() != second.size()) fail("error.data.table_shape");
            result.reserve(first.size());
            for (std::size_t i = 0; i < first.size(); ++i) {
                work.check();
                auto row = first[i];
                row.insert(row.end(), second[i].begin(), second[i].end());
                result.push_back(std::move(row));
            }
        }
        return result;
    });
}

}
