#include "formats/zip.h"

#include "shared/strings.h"
#include "support.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <map>

using namespace mt::formats;
using namespace mt::formats::test;

namespace {

namespace fs = std::filesystem;

ZipReader openFixture(std::wstring_view name) {
    return ok(ZipReader::open(fixture(name)));
}

std::string slurp(const fs::path& path) {
    return std::string(asText(ok(readFileBytes(longPath(path), 1u << 26))));
}

std::size_t countFiles(const fs::path& folder) {
    std::size_t count = 0;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) count += entry.is_regular_file();
    return count;
}

Bytes makeZip(const std::vector<std::pair<std::string, std::string>>& files, ZipAddOptions options = {}) {
    MemorySink sink(1u << 28);
    ZipWriter writer(sink);
    for (const auto& [name, content] : files) {
        if (name.ends_with('/')) ok(writer.addDirectory(name, options));
        else ok(writer.add(name, asBytes(content), options));
    }
    ok(writer.finish());
    return sink.take();
}

std::map<std::wstring, std::string> treeOf(const fs::path& folder) {
    std::map<std::wstring, std::string> tree;
    for (const auto& entry : fs::recursive_directory_iterator(longPath(folder))) {
        if (entry.is_regular_file()) tree[fs::relative(entry.path(), longPath(folder)).generic_wstring()] = slurp(entry.path());
    }
    return tree;
}

class SparseFile final : public SeekableSink, public RandomAccess {
public:
    static constexpr std::size_t page = 1u << 16;
    Status write(ByteView bytes) override {
        store(size_, bytes);
        size_ += bytes.size();
        return {};
    }
    Status patch(std::uint64_t offset, ByteView bytes) override {
        store(offset, bytes);
        return {};
    }
    std::uint64_t size() const override { return size_; }
    Status readAt(std::uint64_t offset, std::span<std::uint8_t> buffer) override {
        while (!buffer.empty()) {
            const std::size_t start = static_cast<std::size_t>(offset % page);
            const std::size_t count = std::min(buffer.size(), page - start);
            const auto found = pages_.find(offset / page);
            if (found == pages_.end()) std::fill_n(buffer.begin(), count, std::uint8_t{0});
            else std::copy_n(found->second.begin() + static_cast<std::ptrdiff_t>(start), count, buffer.begin());
            buffer = buffer.subspan(count);
            offset += count;
        }
        return {};
    }

private:
    void store(std::uint64_t offset, ByteView bytes) {
        while (!bytes.empty()) {
            const std::size_t start = static_cast<std::size_t>(offset % page);
            const ByteView part = bytes.first(std::min(bytes.size(), page - start));
            const auto found = pages_.find(offset / page);
            const bool zero = part[0] == 0 && std::equal(part.begin() + 1, part.end(), part.begin());
            if (!zero || found != pages_.end()) {
                Bytes& target = found != pages_.end() ? found->second : pages_.emplace(offset / page, Bytes(page)).first->second;
                std::copy(part.begin(), part.end(), target.begin() + static_cast<std::ptrdiff_t>(start));
            }
            bytes = bytes.subspan(part.size());
            offset += part.size();
        }
    }

    std::map<std::uint64_t, Bytes> pages_;
    std::uint64_t size_ = 0;
};

class ZeroSource final : public ByteSource {
public:
    explicit ZeroSource(std::uint64_t size) : left_(size) {}
    Result<std::size_t> read(std::span<std::uint8_t> buffer) override {
        const std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(left_, buffer.size()));
        std::fill_n(buffer.begin(), count, std::uint8_t{0});
        left_ -= count;
        return count;
    }

private:
    std::uint64_t left_;
};

}

MT_TEST(zip_reads_archives_of_other_programs) {
    const std::string hello = "Привет, мир!\r\n";
    for (const std::wstring_view name : {L"python.zip", L"names866.zip", L"names1251.zip", L"dotnet.zip", L"tar.zip", L"winrar.zip"}) {
        const ZipReader archive = openFixture(name);
        const ZipEntry* greeting = archive.find("Привет.txt");
        if (!greeting) std::wcerr << name << '\n';
        MT_CHECK(greeting);
        const Bytes content = ok(archive.read(*greeting, 1000));
        MT_EQ(content.size(), hello.size() * 20);
        MT_CHECK(asText(content).starts_with(hello));
        MT_CHECK(archive.find("Папка/Отчёт 2026.txt"));
        MT_CHECK(asText(ok(archive.read("Папка/Подпапка/данные.csv", 1000))).ends_with("Иван;0015\n"));
        ok(testZip(archive));
        MT_EQ(failure(archive.read(*greeting, 10)), "too_large");
    }
    MT_CHECK(openFixture(L"names866.zip").nameEncoding() == Encoding::Cp866);
    MT_CHECK(openFixture(L"names1251.zip").nameEncoding() == Encoding::Windows1251);
    const ZipReader western = openFixture(L"names437.zip");
    MT_CHECK(western.nameEncoding() == Encoding::Cp437);
    MT_CHECK(western.find("Übergröße.txt") && western.find("café/naïve.txt"));
    const ZipReader forced = ok(ZipReader::open(fixture(L"names437.zip"), {.nameEncoding = Encoding::Cp866}));
    MT_CHECK(!forced.find("Übergröße.txt"));
    MT_EQ(failure(forced.read("missing", 1)), "zip.missing_entry");
}

MT_TEST(zip_reads_office_files) {
    for (const auto& [file, part] : std::vector<std::pair<std::wstring_view, std::string_view>>{
             {L"letter.docx", "word/document.xml"}, {L"table.xlsx", "xl/workbook.xml"}, {L"letter.odt", "content.xml"}}) {
        const ZipReader archive = openFixture(file);
        MT_CHECK(asText(ok(archive.read(part, 1u << 24))).starts_with("<?xml"));
        ok(testZip(archive));
    }
    MT_EQ(openFixture(L"letter.odt").entries()[0].name, "mimetype");
}

MT_TEST(zip_reads_timestamps) {
    const ZipReader winrar = openFixture(L"winrar.zip");
    MT_EQ(winrar.find("readme.txt")->modifiedUnix, 1700000000);
    const ZipReader python = openFixture(L"python.zip");
    const std::int64_t stamp = python.find("readme.txt")->modifiedUnix.value();
    MT_CHECK(std::abs(stamp - 1709634030) <= 14 * 3600);
}

MT_TEST(zip_leaves_zero_dos_timestamp_unknown) {
    MemorySink sink(1u << 20);
    ZipWriter writer(sink);
    ok(writer.add("unknown", asBytes("content")));
    ok(writer.add("epoch", asBytes("content"), {.modifiedUnix = 0}));
    ok(writer.finish());
    MT_CHECK(std::all_of(sink.bytes().begin() + 10, sink.bytes().begin() + 14, [](auto byte) { return byte == 0; }));
    const ZipReader archive = ok(ZipReader::open(sink.take()));
    MT_CHECK(!archive.find("unknown")->modifiedUnix);
    MT_EQ(archive.find("epoch")->modifiedUnix.value(), 0);

    MemorySink copied(1u << 20);
    ZipWriter copy(copied);
    ok(copy.copy(archive, *archive.find("unknown"), "unknown"));
    ok(copy.finish());
    MT_CHECK(!ok(ZipReader::open(copied.take())).find("unknown")->modifiedUnix);

    const TemporaryFolder folder;
    const auto extracted = ok(extractZip(archive, folder.path()));
    MT_CHECK(ok(ok(InputFile::open(extracted.files[0]))->modifiedUnix()) > 315532800);
    MT_EQ(ok(ok(InputFile::open(extracted.files[1]))->modifiedUnix()), 0);
}

MT_TEST(zip_reports_encrypted_entries) {
    const ZipReader archive = openFixture(L"winrar_locked.zip");
    const ZipEntry* entry = archive.find("readme.txt");
    MT_CHECK(entry && entry->encrypted && !entry->readable());
    MT_EQ(failure(archive.read(*entry, 1000)), "zip.encrypted");
    const TemporaryFolder folder;
    MT_EQ(failure(extractZip(archive, folder.path() / "out")), "zip.encrypted");
    MT_CHECK(!fs::exists(folder.path() / "out"));
}

MT_TEST(zip_writer_round_trip) {
    std::vector<std::pair<std::string, std::string>> files{
        {"mimetype", "application/epub+zip"}, {"Папка/", ""}, {"Папка/Файл №1.txt", std::string(100000, 'x')}, {"empty.txt", ""}, {"a.bin", "\x01\x02"}};
    MemorySink sink(1u << 24);
    ZipWriter writer(sink);
    ok(writer.add("mimetype", asBytes(files[0].second), {.method = ZipMethod::Stored}));
    ok(writer.addDirectory("Папка"));
    ok(writer.add(files[2].first, asBytes(files[2].second), {.modifiedUnix = 1700000001}));
    MemorySource empty({});
    ok(writer.add("empty.txt", empty));
    MemorySource binary(asBytes(files[4].second));
    ok(writer.add("a.bin", binary, {.level = DeflateLevel::Fast}));
    ok(writer.finish());
    const Bytes bytes = sink.take();
    MT_CHECK(asText(ByteView(bytes).subspan(30, 28)) == "mimetypeapplication/epub+zip");
    const ZipReader archive = ok(ZipReader::open(bytes));
    MT_EQ(archive.entries().size(), files.size());
    for (std::size_t index = 0; index < files.size(); ++index) {
        MT_EQ(archive.entries()[index].name, files[index].first);
        MT_CHECK(asText(ok(archive.read(archive.entries()[index], 1u << 20))) == files[index].second);
    }
    MT_CHECK(archive.entries()[1].directory && !archive.entries()[2].directory);
    MT_EQ(archive.entries()[2].modifiedUnix, 1700000001);
    MT_CHECK(archive.entries()[2].compressedSize < 1000);
}

MT_TEST(zip_writer_rejects_misuse) {
    const auto attempt = [](std::string_view name) {
        MemorySink sink(1000);
        ZipWriter writer(sink);
        return failure(writer.add(name, asBytes("x")));
    };
    for (const std::string_view name : {"", "/a", "../a", "a/../b", "C:/a", "a/"}) MT_EQ(attempt(name), "unsafe_path");
    MemorySink sink(1000);
    ZipWriter writer(sink);
    ok(writer.add("a", asBytes("x")));
    MT_EQ(failure(writer.add("a", asBytes("x"))), "zip.duplicate_name");
    MT_EQ(failure(writer.finish()), "zip.duplicate_name");
    MemorySink small(20);
    ZipWriter limited(small);
    MT_EQ(failure(limited.add("a", asBytes("x"))), "too_large");
    MemorySink other(1000);
    ZipWriter wrong(other);
    MemorySource source(asBytes("abc"));
    MT_EQ(failure(wrong.add("a", source, {.expectedSize = 5})), "zip.size_changed");
}

MT_TEST(zip_writer_can_continue_after_missing_input_file) {
    const TemporaryFolder folder;
    const auto input = folder.path() / "input.txt";
    MemorySink sink(1u << 20);
    ZipWriter writer(sink);
    ok(writer.add("before", asBytes("one")));
    const auto before = sink.bytes().size();
    MT_EQ(failure(writer.addFile("input", input)), "file.open");
    MT_EQ(sink.bytes().size(), before);
    writeFile(input, asBytes("two"));
    ok(writer.addFile("input", input));
    ok(writer.finish());
    const ZipReader archive = ok(ZipReader::open(sink.take()));
    MT_EQ(archive.entries().size(), 2u);
    MT_EQ(asText(ok(archive.read("before", 3))), "one");
    MT_EQ(asText(ok(archive.read("input", 3))), "two");
}

MT_TEST(zip_copies_entries_without_recompression) {
    const ZipReader source = openFixture(L"letter.docx");
    MemorySink sink(1u << 24);
    ZipWriter writer(sink);
    for (const ZipEntry& entry : source.entries()) ok(writer.copy(source, entry, entry.name));
    ok(writer.finish());
    const ZipReader copy = ok(ZipReader::open(sink.take()));
    MT_EQ(copy.entries().size(), source.entries().size());
    for (const ZipEntry& entry : source.entries()) MT_CHECK(ok(copy.read(entry.name, 1u << 24)) == ok(source.read(entry, 1u << 24)));
}

MT_TEST(zip_is_readable_by_other_programs) {
    const TemporaryFolder folder;
    fs::create_directories(folder.path() / "tar");
    {
        const auto file = ok(OutputFile::create(folder.path() / L"наш архив.zip"));
        ZipWriter writer(*file);
        ok(writer.add("Папка/Файл №1.txt", asBytes("Привет"), {.modifiedUnix = 1700000000}));
        const std::string filler(50000, 'z');
        MemorySource unknown(asBytes(filler));
        ok(writer.add("stream.txt", unknown));
        ok(writer.addDirectory("Пусто"));
        ok(writer.finish());
        ok(file->commit());
    }
    const std::wstring archive = (folder.path() / L"наш архив.zip").native();
    MT_EQ(runProgram(L"\"" + systemProgram(L"tar.exe").native() + L"\" -xf \"" + archive + L"\" -C tar", folder.path()), 0);
    const std::wstring script = L"Add-Type -A System.IO.Compression.FileSystem;[IO.Compression.ZipFile]::ExtractToDirectory('" + archive + L"','"
        + (folder.path() / "net").native() + L"')";
    MT_EQ(runProgram(L"powershell.exe -NoProfile -NonInteractive -Command \"" + script + L"\"", folder.path()), 0);
    for (const char* tool : {"tar", "net"}) {
        const auto tree = treeOf(folder.path() / tool);
        MT_EQ(tree.size(), 2u);
        MT_EQ(tree.at(L"Папка/Файл №1.txt"), "Привет");
        MT_EQ(tree.at(L"stream.txt").size(), 50000u);
        MT_CHECK(fs::is_directory(folder.path() / tool / L"Пусто"));
    }
}

MT_TEST(zip_extracts_safely) {
    const TemporaryFolder folder;
    for (int index = 0; index < 6; ++index) {
        const ZipReader archive = openFixture(L"unsafe" + std::to_wstring(index) + L".zip");
        MT_EQ(failure(extractZip(archive, folder.path() / "bad" / "deep")), "unsafe_path");
        MT_CHECK(fs::is_empty(folder.path()));
        const ExtractReport report = ok(extractZip(archive, folder.path() / "skip" / std::to_string(index), {.unsafe = UnsafeEntries::Skip}));
        MT_EQ(report.files.size(), 1u);
        MT_EQ(report.notes.size(), 1u);
        MT_EQ(report.notes[0].key, "notice.formats.unsafe_skipped");
        MT_EQ(countFiles(folder.path()), 1u);
        fs::remove_all(folder.path() / "skip");
    }
    const ExtractReport links = ok(extractZip(openFixture(L"links.zip"), folder.path() / "links"));
    MT_EQ(links.files.size(), 1u);
    MT_EQ(links.notes[0].key, "notice.formats.link_skipped");
}

MT_TEST(zip_extracts_difficult_names) {
    const TemporaryFolder folder;
    const std::string deep = [] {
        std::string path;
        for (int level = 0; level < 12; ++level) path += "очень длинное имя папки " + std::to_string(level) + "/";
        return path + "файл.txt";
    }();
    const Bytes bytes = makeZip({{"a.txt", "1"}, {"A.TXT", "2"}, {"dir", "file"}, {"DIR/x.txt", "3"}, {"dir/y.txt", "4"}, {"NUL", "5"},
        {"con.txt", "6"}, {"note.txt:stream", "7"}, {"dot.", "8"}, {"what?.txt", "9"}, {"COM1/z", "10"}, {deep, "11"},
        {"exe\xE2\x80\xAEtxt.scr", "12"}, {std::string(300, 'n') + ".txt", "13"}}, {.modifiedUnix = 1700000000});
    const ExtractReport report = ok(extractZip(ok(ZipReader::open(bytes)), folder.path() / "out"));
    const auto tree = treeOf(folder.path() / "out");
    MT_EQ(tree.size(), 14u);
    MT_EQ(tree.at(L"a.txt"), "1");
    MT_EQ(tree.at(L"A (2).TXT"), "2");
    MT_EQ(tree.at(L"dir"), "file");
    MT_EQ(tree.at(L"DIR (2)/x.txt"), "3");
    MT_EQ(tree.at(L"DIR (2)/y.txt"), "4");
    MT_EQ(tree.at(L"_NUL"), "5");
    MT_EQ(tree.at(L"_con.txt"), "6");
    MT_EQ(tree.at(L"note.txt_stream"), "7");
    MT_EQ(tree.at(L"dot"), "8");
    MT_EQ(tree.at(L"what_.txt"), "9");
    MT_EQ(tree.at(L"_COM1/z"), "10");
    MT_EQ(tree.at(*mt::utf8ToWide(deep)), "11");
    MT_EQ(tree.at(L"exe_txt.scr"), "12");
    MT_EQ(tree.at(std::wstring(236, L'n') + L".txt"), "13");
    MT_EQ(report.notes.size(), 8u);
    const auto time = fs::last_write_time(folder.path() / "out" / "a.txt");
    const auto expected = std::chrono::clock_cast<std::chrono::file_clock>(std::chrono::sys_seconds(std::chrono::seconds(1700000000)));
    MT_CHECK(time == expected);
    const ExtractReport again = ok(extractZip(ok(ZipReader::open(bytes)), folder.path() / "out"));
    MT_EQ(treeOf(folder.path() / "out").size(), 28u);
    MT_EQ(tree.at(L"a.txt"), "1");
    MT_EQ(again.files[0].filename().native(), L"a (3).txt");
    MT_CHECK(fs::exists(again.files[0]));
}

MT_TEST(zip_extraction_does_not_follow_junctions) {
    const TemporaryFolder folder;
    fs::create_directories(folder.path() / "outside");
    fs::create_directories(folder.path() / "out");
    const std::wstring command = L"cmd.exe /d /c mklink /J \"" + (folder.path() / "out" / "dir").native() + L"\" \"" + (folder.path() / "outside").native() + L"\"";
    MT_EQ(runProgram(command, folder.path()), 0);
    const ExtractReport report = ok(extractZip(ok(ZipReader::open(makeZip({{"dir/x.txt", "1"}}))), folder.path() / "out"));
    MT_CHECK(fs::is_empty(folder.path() / "outside"));
    MT_CHECK(report.files[0].native().ends_with(L"out\\dir (2)\\x.txt"));
    RemoveDirectoryW((folder.path() / "out" / "dir").c_str());
}

MT_TEST(zip_extraction_cleans_up) {
    const TemporaryFolder folder;
    fs::create_directories(folder.path() / "out" / "a");
    writeFile(folder.path() / "out" / "mine.txt", asBytes("mine"));
    Bytes bytes = makeZip({{"a/one.txt", "first"}, {"b/two.txt", "second"}}, {.method = ZipMethod::Stored});
    const std::string_view text = asText(bytes);
    bytes[text.find("second")] ^= 1;
    MT_EQ(failure(extractZip(ok(ZipReader::open(bytes)), folder.path() / "out")), "checksum");
    MT_EQ(countFiles(folder.path() / "out"), 1u);
    MT_CHECK(fs::exists(folder.path() / "out" / "a") && !fs::exists(folder.path() / "out" / "b"));
    std::stop_source stop;
    const ExtractOptions options{.progress = [&](std::uint64_t, std::uint64_t) { stop.request_stop(); }, .stop = stop.get_token()};
    MT_CHECK(extractZip(ok(ZipReader::open(makeZip({{"b/1", "1"}, {"b/2", "2"}}))), folder.path() / "out", options).cancelled());
    MT_EQ(countFiles(folder.path() / "out"), 1u);
    MT_CHECK(!fs::exists(folder.path() / "out" / "b"));
}

MT_TEST(zip_limits_bombs) {
    const TemporaryFolder folder;
    MemorySink sink(1u << 26);
    ZipWriter writer(sink);
    ZeroSource zeros(30000000);
    ok(writer.add("zeros", zeros));
    ok(writer.finish());
    const Bytes bomb = sink.take();
    MT_CHECK(bomb.size() < 100000);
    const ZipReader archive = ok(ZipReader::open(bomb));
    const auto extract = [&](ExtractLimits limits) { return failure(extractZip(archive, folder.path() / "out", {.limits = limits})); };
    MT_EQ(extract({.maxTotalBytes = 1000000}), "too_large");
    MT_EQ(extract({.maxRatio = 100, .ratioAllowance = 1000000}), "suspicious_ratio");
    MT_EQ(extract({.maxEntries = 0}), "too_many_files");
    MT_CHECK(fs::is_empty(folder.path()));
    ok(extractZip(archive, folder.path() / "out"));

    Bytes overlapped = makeZip({{"a", std::string(1000, 'a')}, {"b", std::string(1000, 'b')}});
    const std::string_view text = asText(overlapped);
    const std::size_t second = text.rfind(std::string_view("PK\1\2"));
    std::fill_n(overlapped.begin() + static_cast<std::ptrdiff_t>(second + 42), 4, std::uint8_t{0});
    MT_EQ(failure(extractZip(ok(ZipReader::open(overlapped)), folder.path() / "overlap")), "zip.overlap");

    Bytes lying = makeZip({{"a", std::string(1000, 'a')}});
    const std::size_t central = asText(lying).rfind(std::string_view("PK\1\2"));
    lying[central + 24] = 10;
    lying[central + 25] = 0;
    const ZipReader liar = ok(ZipReader::open(lying));
    MT_EQ(failure(liar.read("a", 1000)), "zip.corrupt");
}

MT_TEST(zip_read_rejects_overlapping_local_ranges) {
    const Bytes bytes = makeZip({{"a", "1"}, {"b", "2"}, {"c", "3"}}, {.method = ZipMethod::Stored});
    const ZipReader valid = ok(ZipReader::open(bytes));
    MT_EQ(asText(ok(valid.read("b", 1))), "2");

    Bytes aliased = bytes;
    const std::size_t central = asText(aliased).find("PK\1\2");
    std::fill_n(aliased.begin() + static_cast<std::ptrdiff_t>(central + 47 + 42), 4, std::uint8_t{0});
    const ZipReader aliases = ok(ZipReader::open(std::move(aliased)));
    MT_EQ(failure(aliases.read("c", 1)), "zip.overlap");

    Bytes overlapping = bytes;
    overlapping[28] = 1;
    const ZipReader extra = ok(ZipReader::open(std::move(overlapping)));
    MT_EQ(failure(extra.read(*extra.find("b"), 1)), "zip.overlap");
}

MT_TEST(zip_read_limits_total_uncompressed_size) {
    const Bytes bytes = makeZip({{"a", "123"}, {"b", "456"}});
    const ZipReader limited = ok(ZipReader::open(bytes, {.maxTotalBytes = 5}));
    const auto result = limited.read("a", 3);
    MT_CHECK(!result);
    MT_EQ(result.error().key, "error.formats.zip.total_size");
    MT_EQ(result.error().detail, "5");
    const ZipReader exact = ok(ZipReader::open(bytes, {.maxTotalBytes = 6}));
    MT_EQ(asText(ok(exact.read("a", 3))), "123");
    MT_EQ(failure(exact.read("a", 2)), "too_large");
    std::stop_source stop;
    stop.request_stop();
    MT_EQ(failure(exact.read("a", 3, stop.get_token())), "cancelled");
}

MT_TEST(zip_many_entries) {
    MemorySink sink(1u << 28);
    ZipWriter writer(sink);
    constexpr unsigned count = 66000;
    for (unsigned index = 0; index < count; ++index) ok(writer.add("f" + std::to_string(index), asBytes("x"), {.method = ZipMethod::Stored}));
    ok(writer.finish());
    const Bytes bytes = sink.take();
    const ZipReader archive = ok(ZipReader::open(bytes));
    MT_EQ(archive.entries().size(), count);
    MT_EQ(asText(ok(archive.read("f65999", 1))), "x");
    MT_EQ(failure(ZipReader::open(bytes, {.maxEntries = 1000})), "too_many_files");
}

MT_TEST(zip_over_four_gigabytes) {
#ifdef NDEBUG
    const auto file = std::make_shared<SparseFile>();
    ZipWriter writer(*file);
    constexpr std::uint64_t size = (std::uint64_t{1} << 32) + 12345;
    ZeroSource big(size);
    ok(writer.add("big", big, {.method = ZipMethod::Stored}));
    ok(writer.add("after.txt", asBytes("after")));
    ok(writer.finish());
    const ZipReader archive = ok(ZipReader::open(file));
    MT_EQ(archive.find("big")->size, size);
    MT_CHECK(archive.find("after.txt")->headerOffset > size);
    MT_EQ(asText(ok(archive.read("after.txt", 10))), "after");
    ok(testZip(archive));
#endif
}

MT_TEST(zip_rejects_damaged_files) {
    MT_EQ(failure(ZipReader::open(Bytes{})), "zip.not_zip");
    MT_EQ(failure(ZipReader::open(Bytes(1000, std::uint8_t{'x'}))), "zip.not_zip");
    MT_EQ(failure(ZipReader::open(fixture(L"none.zip"))), "file.open");
    const Bytes good = fixtureBytes(L"python.zip");
    MT_EQ(failure(ZipReader::open(Bytes(good.begin(), good.begin() + 200))), "truncated");
    Bytes prefixed(500, std::uint8_t{'M'});
    prefixed.insert(prefixed.end(), good.begin(), good.end());
    ok(testZip(ok(ZipReader::open(prefixed))));
    MT_EQ(ok(ZipReader::open(makeZip({}))).entries().size(), 0u);
}

MT_TEST(output_file_never_overwrites) {
    const TemporaryFolder folder;
    const fs::path target = folder.path() / L"итог.txt";
    writeFile(target, asBytes("old"));
    {
        const auto file = ok(OutputFile::create(target));
        ok(file->write(asBytes("new")));
        MT_EQ(ok(file->commit()).filename().native(), L"итог (2).txt");
        const auto dropped = ok(OutputFile::create(target));
        ok(dropped->write(asBytes("zzz")));
    }
    MT_EQ(slurp(target), "old");
    MT_EQ(slurp(folder.path() / L"итог (2).txt"), "new");
    MT_EQ(countFiles(folder.path()), 2u);
    const auto big = ok(OutputFile::create(folder.path() / "big"));
    ok(big->write(Bytes(300000, std::uint8_t{1})));
    ok(big->write(asBytes("tail")));
    ok(big->patch(299999, asBytes("ABC")));
    ok(big->patch(0, asBytes("Z")));
    const std::string text = slurp(ok(big->commit()));
    MT_CHECK(text.size() == 300004 && text[0] == 'Z' && text.substr(299999) == "ABCil");
}

MT_TEST(output_file_keeps_first_write_error) {
    const TemporaryFolder folder;
    const auto target = folder.path() / "target";
    {
        const auto file = ok(OutputFile::create(target));
        ok(file->write(asBytes("part")));
        const auto first = file->patch(5, asBytes("x"));
        MT_EQ(failure(first), "file.write");
        const auto retry = file->write(asBytes("tail"));
        MT_CHECK(!retry);
        MT_EQ(retry.error().key, first.error().key);
        MT_EQ(retry.error().detail, first.error().detail);
        const auto committed = file->commit();
        MT_CHECK(!committed);
        MT_EQ(committed.error().key, first.error().key);
        MT_EQ(committed.error().detail, first.error().detail);
        MT_CHECK(!fs::exists(target));
    }
    MT_CHECK(fs::is_empty(folder.path()));
}

MT_TEST(output_file_shortens_long_colliding_names) {
    const TemporaryFolder folder;
    for (const std::size_t length : {252u, 255u}) {
        const wchar_t letter = length == 252 ? L'a' : L'b';
        const auto target = folder.path() / (std::wstring(length - 4, letter) + L".txt");
        writeFile(longPath(target), asBytes("old"));
        for (const int number : {2, 3}) {
            const auto file = ok(OutputFile::create(target));
            ok(file->write(asBytes("new")));
            const auto actual = ok(file->commit());
            MT_EQ(actual.filename().native(), std::wstring(247, letter) + L" (" + std::to_wstring(number) + L").txt");
            MT_EQ(slurp(actual), "new");
        }
        MT_EQ(slurp(target), "old");
    }
}

MT_TEST(fuzz_zip) {
    const std::vector<Bytes> seeds{fixtureBytes(L"python.zip"), fixtureBytes(L"winrar.zip"), fixtureBytes(L"names866.zip"),
        makeZip({{"a/b.txt", std::string(500, 'q')}, {"c", "d"}})};
    Random random(3001);
    unsigned opened = 0;
    for (unsigned round = 0; round < fuzzRounds(40000); ++round) {
        Bytes bytes = seeds[random.below(4)];
        mutate(bytes, random);
        const auto archive = ZipReader::open(std::move(bytes));
        if (!archive) continue;
        ++opened;
        for (const ZipEntry& entry : archive->entries()) {
            const auto content = archive->read(entry, 100000);
            MT_CHECK(!content || content->size() == entry.size);
            static_cast<void>(safeRelativeName(entry.name));
        }
        static_cast<void>(testZip(*archive));
    }
    MT_CHECK(opened > 0);
}

MT_TEST(speed_zip) {
    std::string text;
    while (text.size() < 20000000) text += "<row r=\"" + std::to_string(text.size() * 7919 % 100003) + "\"><c><v>" + std::to_string(text.size()) + "</v></c></row>";
    const Bytes bytes = makeZip({{"sheet.xml", text}});
    const ZipReader archive = ok(ZipReader::open(bytes));
    const double speed = measureMegabytesPerSecond(text.size(), [&] { ok(archive.read("sheet.xml", text.size())); });
    std::printf("SPEED zip entry read %.0f MB/s, ratio %.1f\n", speed, static_cast<double>(text.size()) / static_cast<double>(bytes.size()));
#ifdef NDEBUG
    MT_CHECK(speed >= 100);
#endif
}
