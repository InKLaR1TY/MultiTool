#include "detail.h"

#include <windows.h>

#include <atomic>
#include <bit>

namespace mt::sheets::detail {
namespace {

struct Database;
struct Statement;

constexpr int ok = 0, row = 100, done = 101;
constexpr int typeInteger = 1, typeFloat = 2, typeBlob = 4, typeNull = 5;
constexpr int readOnly = 0x01, readWrite = 0x02, create = 0x04, noVtab = 0x04;
constexpr int limitLength = 0, limitSql = 1, limitColumns = 2, limitAttached = 7;
constexpr std::size_t sqliteColumns = 2000;
using Destructor = void (*)(void*);

class Module {
public:
    Module() : module_(LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        if (!module_) fail("error.sheets.sqlite_unavailable");
    }
    ~Module() { FreeLibrary(module_); }
    Module(const Module&) = delete;
    Module& operator=(const Module&) = delete;

    template<class T>
    T load(const char* name) const {
        const auto address = GetProcAddress(module_, name);
        if (!address) fail("error.sheets.sqlite_unavailable");
        return std::bit_cast<T>(address);
    }

private:
    HMODULE module_;
};

struct Api {
    Module library;
    int (*open)(const char*, Database**, int, const char*) = library.load<decltype(open)>("sqlite3_open_v2");
    int (*close)(Database*) = library.load<decltype(close)>("sqlite3_close");
    int (*prepare)(Database*, const char*, int, unsigned, Statement**, const char**) =
        library.load<decltype(prepare)>("sqlite3_prepare_v3");
    int (*step)(Statement*) = library.load<decltype(step)>("sqlite3_step");
    int (*finalize)(Statement*) = library.load<decltype(finalize)>("sqlite3_finalize");
    int (*reset)(Statement*) = library.load<decltype(reset)>("sqlite3_reset");
    int (*clear)(Statement*) = library.load<decltype(clear)>("sqlite3_clear_bindings");
    int (*changes)(Database*, int, int) = library.load<decltype(changes)>("sqlite3_limit");
    void (*progress)(Database*, int, int (*)(void*), void*) = library.load<decltype(progress)>("sqlite3_progress_handler");
    int (*columnCount)(Statement*) = library.load<decltype(columnCount)>("sqlite3_column_count");
    const char* (*columnName)(Statement*, int) = library.load<decltype(columnName)>("sqlite3_column_name");
    int (*columnType)(Statement*, int) = library.load<decltype(columnType)>("sqlite3_column_type");
    const unsigned char* (*columnText)(Statement*, int) = library.load<decltype(columnText)>("sqlite3_column_text");
    const void* (*columnBlob)(Statement*, int) = library.load<decltype(columnBlob)>("sqlite3_column_blob");
    int (*columnBytes)(Statement*, int) = library.load<decltype(columnBytes)>("sqlite3_column_bytes");
    int (*bindText)(Statement*, int, const char*, int, Destructor) = library.load<decltype(bindText)>("sqlite3_bind_text");
    int (*bindInt)(Statement*, int, std::int64_t) = library.load<decltype(bindInt)>("sqlite3_bind_int64");
    int (*bindDouble)(Statement*, int, double) = library.load<decltype(bindDouble)>("sqlite3_bind_double");
};

void requireSql(int code, Work& work, std::string_view fallback = "error.sheets.sqlite") {
    if (code == ok) return;
    work.check();
    if (code == 18 || code == 13) fail(limit);
    if (code == 5 || code == 6) fail("error.sheets.sqlite_busy");
    fail(fallback);
}

std::string utf8Path(const std::filesystem::path& path) {
    const auto utf8 = longPath(path).u8string();
    return {utf8.begin(), utf8.end()};
}

class Connection {
public:
    Connection(const Api& api, const std::filesystem::path& path, int flags, Work& work)
        : api_(api), work_(work), db_(nullptr, api.close) {
        Database* raw = nullptr;
        const auto code = api_.open(utf8Path(path).c_str(), &raw, flags, nullptr);
        db_.reset(raw);
        requireSql(code, work_, io);
        api_.changes(db_.get(), limitLength, 64 << 20);
        api_.changes(db_.get(), limitSql, 16 << 20);
        api_.changes(db_.get(), limitColumns, static_cast<int>(sqliteColumns));
        api_.changes(db_.get(), limitAttached, 0);
        api_.progress(db_.get(), 1000, [](void* context) {
            return static_cast<Work*>(context)->options.stop.stop_requested() ? 1 : 0;
        }, &work_);
    }

    const Api& api() const { return api_; }
    Database* get() const { return db_.get(); }
    Work& work() const { return work_; }

private:
    const Api& api_;
    Work& work_;
    std::unique_ptr<Database, int (*)(Database*)> db_;
};

class Query {
public:
    Query(const Connection& db, std::string_view sql, std::string_view error = "error.sheets.sqlite")
        : db_(db), statement_(nullptr, db.api().finalize) {
        Statement* raw = nullptr;
        const auto code = db.api().prepare(db.get(), sql.data(), static_cast<int>(sql.size()), noVtab, &raw, nullptr);
        statement_.reset(raw);
        requireSql(code, db.work(), error);
        if (!statement_) fail(error);
    }

    bool next() const {
        const auto code = db_.api().step(get());
        if (code == row) return true;
        if (code == done) return false;
        requireSql(code, db_.work());
        return false;
    }

    void reset() const {
        requireSql(db_.api().reset(get()), db_.work());
        requireSql(db_.api().clear(get()), db_.work());
    }

    std::string text(int index, std::size_t maximum = maxCellBytes) const {
        const auto* value = db_.api().columnText(get(), index);
        const auto size = static_cast<std::size_t>(db_.api().columnBytes(get(), index));
        if (size > maximum) fail(limit);
        if (!value) {
            if (type(index) == typeNull) return {};
            fail("error.sheets.sqlite");
        }
        if (size && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, reinterpret_cast<const char*>(value),
            static_cast<int>(size), nullptr, 0)) fail("error.sheets.encoding");
        return {reinterpret_cast<const char*>(value), size};
    }

    std::string blob(int index) const {
        const auto* value = static_cast<const unsigned char*>(db_.api().columnBlob(get(), index));
        const auto size = static_cast<std::size_t>(db_.api().columnBytes(get(), index));
        if (size > (maxCellBytes - 2) / 2) fail(limit);
        if (!value && size) fail("error.sheets.sqlite");
        std::string result(2 + size * 2, '0');
        result[1] = 'x';
        constexpr auto hex = "0123456789ABCDEF"sv;
        for (std::size_t i = 0; i < size; ++i) {
            result[2 + i * 2] = hex[value[i] >> 4];
            result[3 + i * 2] = hex[value[i] & 15];
        }
        return result;
    }

    int type(int index) const { return db_.api().columnType(get(), index); }
    int columns() const { return db_.api().columnCount(get()); }

    std::string name(int index) const {
        const auto* name = db_.api().columnName(get(), index);
        if (!name) fail("error.sheets.sqlite");
        return name;
    }

    void bind(int index, const std::string& value, bool numeric) const {
        if (!value.empty() && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
            static_cast<int>(value.size()), nullptr, 0)) fail("error.sheets.encoding");
        if (numeric) {
            std::int64_t integer = 0;
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), integer);
            if (error == std::errc{} && end == value.data() + value.size()) {
                requireSql(db_.api().bindInt(get(), index, integer), db_.work());
                return;
            }
            if (const auto real = number(value)) {
                requireSql(db_.api().bindDouble(get(), index, *real), db_.work());
                return;
            }
        }
        requireSql(db_.api().bindText(get(), index, value.c_str(), static_cast<int>(value.size()), nullptr), db_.work());
    }

private:
    Statement* get() const { return statement_.get(); }
    const Connection& db_;
    std::unique_ptr<Statement, int (*)(Statement*)> statement_;
};

void run(const Connection& db, std::string_view sql) {
    Query query(db, sql);
    while (query.next()) db.work().check();
}

void configureReader(const Connection& db) {
    run(db, "PRAGMA query_only=ON");
    run(db, "PRAGMA trusted_schema=OFF");
    run(db, "PRAGMA temp_store=MEMORY");
    run(db, "BEGIN");
}

std::string lowerAscii(std::string_view name) {
    std::string lower(name);
    for (auto& c : lower) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return lower;
}

bool tableName(std::string_view name) {
    return !name.empty() && name.size() <= 4096 && name.find('\0') == name.npos
        && !lowerAscii(name).starts_with("sqlite_");
}

std::vector<std::string> list(const Connection& db) {
    Query query(db, "PRAGMA main.table_list");
    std::vector<std::string> result;
    if (query.columns() < 3) fail("error.sheets.sqlite_unavailable");
    while (query.next()) {
        db.work().check();
        const auto type = query.text(2, 32);
        if (type != "table") {
            if (type == "virtual" || type == "shadow") db.work().notice("notice.sheets.sqlite_virtual");
            continue;
        }
        auto name = query.text(1, 4096);
        if (!tableName(name)) continue;
        if (result.size() >= maxSheets) fail(limit);
        result.push_back(std::move(name));
    }
    std::sort(result.begin(), result.end());
    return result;
}

std::string quote(std::string_view name) {
    if (name.find('\0') != name.npos) fail(invalid);
    if (name.size() > 4096) fail(limit);
    if (!name.empty() && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(),
        static_cast<int>(name.size()), nullptr, 0)) fail("error.sheets.encoding");
    std::string result = "\"";
    for (const char c : name) {
        result += c;
        if (c == '"') result += c;
    }
    return result + '"';
}

Sheet readTable(const Connection& db, std::string_view name, Work& work) {
    Sheet sheet;
    sheet.name = name;
    sheet.inferNumbers = false;
    Query query(db, "SELECT * FROM main." + quote(name), "error.sheets.sqlite_table");
    const auto count = query.columns();
    grow(sheet, 1, work);
    for (int c = 0; c < count; ++c) setCell(sheet, {0, static_cast<std::size_t>(c)}, query.name(c), work);
    std::size_t r = 1;
    while (query.next()) {
        if ((r & 1023) == 1) work.tick("progress.sheets.rows", r - 1);
        for (int c = 0; c < count; ++c) {
            const Address at{r, static_cast<std::size_t>(c)};
            const auto type = query.type(c);
            if (type == typeNull) work.notice("notice.sheets.sqlite_null");
            if (type == typeBlob) {
                work.notice("notice.sheets.sqlite_blob");
                setCell(sheet, at, query.blob(c), work);
            } else setCell(sheet, at, query.text(c), work, type == typeInteger || type == typeFloat);
        }
        ++r;
    }
    work.tick("progress.sheets.rows", r - 1, r - 1);
    return sheet;
}

void inputLimit(const std::filesystem::path& path) {
    const auto file = take(InputFile::open(path), io);
    if (file->size() > maxFile) fail(limit);
    const auto wal = std::filesystem::path(path.native() + L"-wal");
    std::error_code error;
    const auto size = std::filesystem::file_size(longPath(wal), error);
    if (!error && size > maxFile - file->size()) fail(limit);
}

class Scratch {
public:
    explicit Scratch(const std::filesystem::path& target) {
        static std::atomic<unsigned> serial = 0;
        const auto parent = longPath(target).parent_path();
        for (int attempt = 0; attempt < 100; ++attempt) {
            auto folder = parent / (L"~mt-sqlite-" + std::to_wstring(GetCurrentProcessId()) + L"-"
                + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(++serial));
            if (CreateDirectoryW(folder.c_str(), nullptr)) {
                folder_.swap(folder);
                return;
            }
            if (GetLastError() != ERROR_ALREADY_EXISTS) break;
        }
        fail(io);
    }

    ~Scratch() {
        const auto directory = folder_.c_str();
        try {
            for (const auto name : {L"work.db-journal", L"work.db-wal", L"work.db-shm", L"work.db"}) {
                DeleteFileW((folder_ / name).c_str());
            }
        } catch (...) {}
        RemoveDirectoryW(directory);
    }
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;
    std::filesystem::path path() const { return folder_ / L"work.db"; }

private:
    std::filesystem::path folder_;
};

std::vector<std::string> columns(const Sheet& sheet, std::size_t count, Work& work) {
    std::set<std::string, std::less<>> used;
    std::vector<std::string> result;
    for (std::size_t c = 0; c < count; ++c) {
        const auto label = sheet.headerRows && !sheet.rows.empty() && c < sheet.rows.front().size()
            ? std::string_view(sheet.rows.front()[c]) : ""sv;
        std::string name(label);
        if (label.empty() || label.find('\0') != label.npos || label.size() > 4096 || used.contains(lowerAscii(label))) {
            name = "column_" + std::to_string(c + 1);
            while (used.contains(lowerAscii(name))) name += '_';
            if (sheet.headerRows && !sheet.rows.empty()) work.notice("notice.sheets.sqlite_column_names");
        }
        used.insert(lowerAscii(name));
        result.push_back(std::move(name));
    }
    return result;
}

void writeTable(const Connection& db, std::string_view name, const Sheet& sheet, Work& work) {
    auto count = width(sheet);
    if (count > sqliteColumns) fail("error.sheets.columns");
    if (count == 0) count = 1;
    auto names = columns(sheet, count, work);
    std::string schema = "CREATE TABLE main." + quote(name) + " (";
    std::string insert = "INSERT INTO main." + quote(name) + " VALUES (";
    for (const auto& column : names) {
        if (!schema.ends_with('(')) {
            schema += ',';
            insert += ',';
        }
        schema += quote(column);
        insert += '?';
    }
    run(db, schema + ")");
    Query query(db, insert + ")");
    if (!sheet.merges.empty()) work.notice("notice.sheets.merge_layout");
    if (sheet.visibility != Visibility::Visible) work.notice("notice.sheets.visibility");
    const std::size_t first = sheet.headerRows && !sheet.rows.empty() ? 1 : 0;
    for (auto r = first; r < sheet.rows.size(); ++r) {
        work.check();
        if (((r - first) & 1023) == 0) work.tick("progress.sheets.rows", r - first, sheet.rows.size() - first);
        const auto& values = sheet.rows[r];
        for (std::size_t c = 0; c < values.size(); ++c) {
            query.bind(static_cast<int>(c + 1), values[c], isNumber(sheet, {r, c}, values[c]));
        }
        if (query.next()) fail("error.sheets.sqlite");
        query.reset();
    }
}

template<class T, class F>
sheets::Result<T> readDatabase(const std::filesystem::path& source, const Options& options, F&& action) noexcept {
    return guard<T>(options, [&](Work& work) {
        work.tick("progress.sheets.read", 0);
        inputLimit(source);
        const Api api;
        const Connection db(api, source, readOnly, work);
        configureReader(db);
        return action(db, work);
    });
}

}

}

namespace mt::sheets {

Result<std::vector<std::string>> listSqliteTables(const std::filesystem::path& source, const Options& options) noexcept {
    return detail::readDatabase<std::vector<std::string>>(source, options, [](const auto& db, auto&) { return detail::list(db); });
}

Result<Sheet> readSqliteTable(const std::filesystem::path& source, std::string_view table, const Options& options) noexcept {
    return detail::readDatabase<Sheet>(source, options, [&](const auto& db, auto& work) {
        if (!detail::tableName(table)) detail::fail("error.sheets.sqlite_table");
        const auto tables = detail::list(db);
        if (!std::binary_search(tables.begin(), tables.end(), table)) detail::fail("error.sheets.sqlite_table");
        return detail::readTable(db, table, work);
    });
}

Result<Workbook> readSqlite(const std::filesystem::path& source, const Options& options) noexcept {
    return detail::readDatabase<Workbook>(source, options, [](const auto& db, auto& work) {
        const auto tables = detail::list(db);
        Workbook result;
        for (const auto& name : tables) {
            work.tick("progress.sheets.read", result.size(), tables.size());
            result.push_back(detail::readTable(db, name, work));
        }
        work.tick("progress.sheets.read", result.size(), tables.size());
        return result;
    });
}

Result<std::filesystem::path> writeSqlite(const std::filesystem::path& target, const Workbook& workbook,
                                         const Options& options) noexcept {
    return detail::guard<std::filesystem::path>(options, [&](auto& work) {
        work.tick("progress.sheets.write", 0);
        detail::validate(workbook, work);
        const detail::Scratch scratch(target);
        const auto path = scratch.path();
        {
            const detail::Api api;
            const detail::Connection db(api, path, detail::readWrite | detail::create, work);
            detail::run(db, "PRAGMA temp_store=MEMORY");
            detail::run(db, "PRAGMA journal_mode=MEMORY");
            detail::run(db, "PRAGMA page_size=4096");
            detail::run(db, "PRAGMA max_page_count=262144");
            detail::run(db, "BEGIN");
            std::set<std::string, std::less<>> used;
            for (std::size_t i = 0; i < workbook.size(); ++i) {
                work.tick("progress.sheets.write", i, workbook.size());
                const auto& sheet = workbook[i];
                const auto name = sheet.name.empty() ? "Sheet " + std::to_string(i + 1) : sheet.name;
                if (!detail::tableName(name) || !used.insert(detail::lowerAscii(name)).second) {
                    detail::fail("error.sheets.sqlite_table");
                }
                detail::writeTable(db, name, sheet, work);
            }
            detail::run(db, "COMMIT");
        }
        auto input = detail::take(formats::InputFile::open(path), detail::io);
        const auto size = input->size();
        if (size > detail::maxFile) detail::fail(detail::limit);
        auto output = detail::take(formats::OutputFile::create(target), detail::io);
        detail::take(formats::copyAll(*input, *output, options.stop, [&](auto bytes) {
            if (options.progress) options.progress({"progress.sheets.bytes", bytes, size});
        }), detail::io);
        work.check();
        return detail::take(output->commit(), detail::io);
    });
}

}

