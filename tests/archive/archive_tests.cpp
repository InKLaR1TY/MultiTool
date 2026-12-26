#include "archive/archive.h"
#include "formats/deflate.h"
#include "test.h"

#include <array>
#include <windows.h>

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>

using namespace mt::archive;

namespace {

namespace fs = std::filesystem;

struct Scratch {
    fs::path root;

    Scratch() {
        static unsigned counter = 0;
        root = fs::temp_directory_path() /
            (L"mt-archive-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++counter));
        std::error_code error;
        fs::remove_all(root, error);
        fs::create_directories(root);
    }
    ~Scratch() {
        std::error_code error;
        fs::remove_all(root, error);
    }
};

void writeFile(const fs::path& path, std::string_view content) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(content.data(), static_cast<std::streamsize>(content.size()));
    MT_CHECK(file.good());
}

std::string readFile(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    MT_CHECK(file.good());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

template<class T>
T ok(mt::formats::Result<T> result) {
    if (!result) std::cerr << "error: " << result.error().key << ' ' << result.error().detail << '\n';
    MT_CHECK(static_cast<bool>(result));
    return *std::move(result);
}

void okStatus(const mt::formats::Status& status) {
    if (!status) std::cerr << "error: " << status.error().key << ' ' << status.error().detail << '\n';
    MT_CHECK(static_cast<bool>(status));
}

template<class T>
std::string failure(const mt::formats::Result<T>& result) {
    MT_CHECK(!result);
    return result.error().key;
}

std::size_t countChildren(const fs::path& folder) {
    return static_cast<std::size_t>(std::distance(fs::directory_iterator(folder), fs::directory_iterator()));
}

fs::path makeTree(const fs::path& base) {
    const auto root = base / L"src";
    writeFile(root / L"a.txt", "alpha");
    writeFile(root / L"привет.txt", "кириллица");
    writeFile(root / L"sub" / L"b.bin", std::string(70000, 'x') + "end");
    fs::create_directories(root / L"empty");
    return root;
}

void checkTree(const fs::path& root) {
    MT_EQ(readFile(root / L"a.txt"), std::string("alpha"));
    MT_EQ(readFile(root / L"привет.txt"), std::string("кириллица"));
    MT_EQ(readFile(root / L"sub" / L"b.bin").size(), std::size_t{70003});
    MT_CHECK(fs::is_directory(root / L"empty"));
}

const Entry* findEntry(const Listing& listing, std::string_view name) {
    const auto found = std::find_if(listing.entries.begin(), listing.entries.end(),
        [&](const Entry& entry) { return entry.name == name; });
    return found == listing.entries.end() ? nullptr : &*found;
}

std::string rawZip(const std::vector<std::pair<std::string, std::string>>& files) {
    std::string out;
    std::string central;
    const auto u16 = [](std::string& bytes, std::uint32_t value) {
        bytes += static_cast<char>(value & 0xff);
        bytes += static_cast<char>((value >> 8) & 0xff);
    };
    const auto u32 = [&](std::string& bytes, std::uint32_t value) {
        u16(bytes, value & 0xffff);
        u16(bytes, value >> 16);
    };
    for (const auto& [name, content] : files) {
        const auto offset = static_cast<std::uint32_t>(out.size());
        const auto crc = mt::formats::crc32(mt::formats::asBytes(content));
        const auto size = static_cast<std::uint32_t>(content.size());
        const auto length = static_cast<std::uint32_t>(name.size());
        u32(out, 0x04034b50);
        for (const std::uint32_t value : {20u, 0x0800u, 0u, 0u, 0x21u}) u16(out, value);
        u32(out, crc);
        u32(out, size);
        u32(out, size);
        u16(out, length);
        u16(out, 0);
        out += name;
        out += content;
        u32(central, 0x02014b50);
        for (const std::uint32_t value : {20u, 20u, 0x0800u, 0u, 0u, 0x21u}) u16(central, value);
        u32(central, crc);
        u32(central, size);
        u32(central, size);
        u16(central, length);
        for (int index = 0; index < 4; ++index) u16(central, 0);
        u32(central, 0);
        u32(central, offset);
        central += name;
    }
    const auto start = static_cast<std::uint32_t>(out.size());
    const auto count = static_cast<std::uint32_t>(files.size());
    out += central;
    u32(out, 0x06054b50);
    u16(out, 0);
    u16(out, 0);
    u16(out, count);
    u16(out, count);
    u32(out, static_cast<std::uint32_t>(central.size()));
    u32(out, start);
    u16(out, 0);
    return out;
}

fs::path sevenZip() {
    std::error_code error;
    std::array<wchar_t, MAX_PATH> self{};
    GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size()));
    for (auto folder = fs::path(self.data()).parent_path(); folder != folder.parent_path(); folder = folder.parent_path()) {
        const auto tool = folder / L".engines" / L"7zip-extra" / L"x64" / L"7za.exe";
        if (fs::is_regular_file(tool, error)) return tool;
    }
    const fs::path tool = L"C:\\Program Files\\7-Zip\\7z.exe";
    if (fs::is_regular_file(tool, error)) return tool;
    std::cout << "SKIP 7-Zip is not installed\n";
    return {};
}

}

MT_TEST(zip_round_trip_keeps_tree_and_names) {
    Scratch scratch;
    const fs::path sources[]{makeTree(scratch.root)};
    const auto made = ok(createArchive(sources, scratch.root / L"out.zip"));
    MT_EQ(made.paths.size(), std::size_t{1});
    MT_EQ(made.paths.front().filename(), fs::path(L"out.zip"));

    const auto listing = ok(listArchive(made.paths.front()));
    MT_EQ(listing.entries.size(), std::size_t{6});
    const auto* cyrillic = findEntry(listing, "src/привет.txt");
    MT_CHECK(cyrillic != nullptr);
    MT_EQ(cyrillic->size, std::uint64_t{18});
    const auto* empty = findEntry(listing, "src/empty");
    MT_CHECK(empty != nullptr && empty->directory);
    okStatus(testArchive(made.paths.front()));

    const auto target = scratch.root / L"dest";
    fs::create_directories(target);
    const auto output = ok(extractArchive(made.paths.front(), target));
    MT_EQ(output.paths.size(), std::size_t{1});
    MT_EQ(output.paths.front().filename(), fs::path(L"src"));
    checkTree(target / L"src");
    MT_EQ(countChildren(target), std::size_t{1});

    const auto again = ok(extractArchive(made.paths.front(), target));
    MT_EQ(again.paths.front().filename(), fs::path(L"src (2)"));
    checkTree(target / L"src (2)");
    MT_EQ(countChildren(target), std::size_t{2});
}

MT_TEST(create_never_overwrites_existing_archive) {
    Scratch scratch;
    writeFile(scratch.root / L"out.zip", "keep me");
    const fs::path sources[]{makeTree(scratch.root)};
    const auto made = ok(createArchive(sources, scratch.root / L"out.zip"));
    MT_EQ(made.paths.front().filename(), fs::path(L"out (2).zip"));
    MT_EQ(readFile(scratch.root / L"out.zip"), std::string("keep me"));
    MT_EQ(countChildren(scratch.root), std::size_t{3});
}

MT_TEST(several_roots_extract_into_folder_named_after_archive) {
    Scratch scratch;
    writeFile(scratch.root / L"one.txt", "1");
    writeFile(scratch.root / L"two.txt", "2");
    const fs::path sources[]{scratch.root / L"one.txt", scratch.root / L"two.txt"};
    const auto made = ok(createArchive(sources, scratch.root / L"pair.zip"));
    const auto target = scratch.root / L"dest";
    fs::create_directories(target);
    const auto output = ok(extractArchive(made.paths.front(), target));
    MT_EQ(output.paths.front().filename(), fs::path(L"pair"));
    MT_EQ(readFile(target / L"pair" / L"one.txt"), std::string("1"));
    MT_EQ(readFile(target / L"pair" / L"two.txt"), std::string("2"));
}

MT_TEST(single_file_extracts_without_extra_folder) {
    Scratch scratch;
    writeFile(scratch.root / L"one.txt", "only");
    const fs::path sources[]{scratch.root / L"one.txt"};
    const auto made = ok(createArchive(sources, scratch.root / L"one.zip"));
    const auto target = scratch.root / L"dest";
    fs::create_directories(target);
    const auto output = ok(extractArchive(made.paths.front(), target));
    MT_EQ(output.paths.front(), target / L"one.txt");
    MT_EQ(readFile(target / L"one.txt"), std::string("only"));
}

MT_TEST(system_tar_formats_round_trip) {
    for (const auto* name : {L"out.tar", L"out.tar.gz", L"out.tgz", L"out.tar.bz2", L"out.tar.xz", L"out.tar.zst", L"out.7z"}) {
        std::wcout << L"format " << name << L'\n';
        Scratch scratch;
        const fs::path sources[]{makeTree(scratch.root)};
        const auto made = ok(createArchive(sources, scratch.root / name));
        MT_EQ(made.paths.front().filename(), fs::path(name));
        const auto listing = ok(listArchive(made.paths.front()));
        MT_EQ(listing.entries.size(), std::size_t{6});
        MT_CHECK(findEntry(listing, "src/sub/b.bin") != nullptr);
        okStatus(testArchive(made.paths.front()));
        const auto target = scratch.root / L"dest";
        fs::create_directories(target);
        const auto output = ok(extractArchive(made.paths.front(), target));
        MT_EQ(output.paths.front().filename(), fs::path(L"src"));
        checkTree(target / L"src");
        MT_EQ(countChildren(target), std::size_t{1});
    }
}

MT_TEST(plain_gzip_file_unpacks_to_its_stem) {
    Scratch scratch;
    mt::formats::DeflateOptions settings;
    settings.format = mt::formats::DeflateFormat::Gzip;
    const auto packed = ok(mt::formats::deflate(mt::formats::asBytes("hello gzip"), settings));
    writeFile(scratch.root / L"note.txt.gz", mt::formats::asText(packed));
    const auto listing = ok(listArchive(scratch.root / L"note.txt.gz"));
    MT_EQ(listing.entries.size(), std::size_t{1});
    MT_EQ(listing.entries.front().name, std::string("note.txt"));
    MT_EQ(listing.entries.front().size, std::uint64_t{10});
    const auto target = scratch.root / L"dest";
    fs::create_directories(target);
    const auto output = ok(extractArchive(scratch.root / L"note.txt.gz", target));
    MT_EQ(output.paths.front(), target / L"note.txt");
    MT_EQ(readFile(target / L"note.txt"), std::string("hello gzip"));
}

MT_TEST(entries_cannot_leave_target_folder) {
    Scratch scratch;
    writeFile(scratch.root / L"evil.zip", rawZip({{"../evil.txt", "bad"}}));
    const auto target = scratch.root / L"dest";
    fs::create_directories(target);
    const auto key = failure(extractArchive(scratch.root / L"evil.zip", target));
    MT_CHECK(key == "error.archive.unsafe_path" || key == "error.archive.invalid");
    MT_CHECK(!fs::exists(scratch.root / L"evil.txt"));
    MT_EQ(countChildren(target), std::size_t{0});

    writeFile(scratch.root / L"drive.zip", rawZip({{"C:/evil.txt", "bad"}}));
    const auto drive = failure(extractArchive(scratch.root / L"drive.zip", target));
    MT_CHECK(drive == "error.archive.unsafe_path" || drive == "error.archive.invalid");
    MT_EQ(countChildren(target), std::size_t{0});
}

MT_TEST(names_differing_only_in_case_are_refused) {
    Scratch scratch;
    writeFile(scratch.root / L"twins.zip", rawZip({{"a.txt", "1"}, {"A.txt", "2"}}));
    const auto target = scratch.root / L"dest";
    fs::create_directories(target);
    MT_EQ(failure(extractArchive(scratch.root / L"twins.zip", target)), std::string("error.archive.duplicate"));
    MT_EQ(countChildren(target), std::size_t{0});
}

MT_TEST(stored_zip_from_other_tools_extracts) {
    Scratch scratch;
    writeFile(scratch.root / L"plain.zip", rawZip({{"docs/readme.txt", "read me"}, {"docs/notes.txt", "notes"}}));
    const auto target = scratch.root / L"dest";
    fs::create_directories(target);
    const auto output = ok(extractArchive(scratch.root / L"plain.zip", target));
    MT_EQ(output.paths.front().filename(), fs::path(L"docs"));
    MT_EQ(readFile(target / L"docs" / L"readme.txt"), std::string("read me"));
}

MT_TEST(damaged_data_fails_test) {
    Scratch scratch;
    auto bytes = rawZip({{"hello.txt", "hello world"}});
    bytes[41] = static_cast<char>(bytes[41] ^ 0x20);
    writeFile(scratch.root / L"damaged.zip", bytes);
    MT_CHECK(!testArchive(scratch.root / L"damaged.zip"));
    const auto target = scratch.root / L"dest";
    fs::create_directories(target);
    MT_CHECK(!extractArchive(scratch.root / L"damaged.zip", target));
    MT_EQ(countChildren(target), std::size_t{0});
}

MT_TEST(compression_ratio_limit_stops_bombs) {
    Scratch scratch;
    writeFile(scratch.root / L"zeros.txt", std::string(200000, 'a'));
    const fs::path sources[]{scratch.root / L"zeros.txt"};
    const auto made = ok(createArchive(sources, scratch.root / L"zeros.zip"));
    Options options;
    options.limits.maxRatio = 5;
    options.limits.ratioAllowance = 1000;
    const auto listing = ok(listArchive(made.paths.front(), options));
    MT_EQ(listing.entries.size(), std::size_t{1});
    const auto target = scratch.root / L"dest";
    fs::create_directories(target);
    MT_EQ(failure(extractArchive(made.paths.front(), target, options)), std::string("error.archive.ratio"));
    MT_EQ(countChildren(target), std::size_t{0});
}

MT_TEST(entry_and_size_limits_apply) {
    Scratch scratch;
    writeFile(scratch.root / L"many.zip", rawZip({{"1.txt", "1"}, {"2.txt", "2"}, {"3.txt", "3"}}));
    const auto target = scratch.root / L"dest";
    fs::create_directories(target);
    Options options;
    options.limits.maxEntries = 2;
    MT_EQ(failure(extractArchive(scratch.root / L"many.zip", target, options)), std::string("error.archive.limit"));
    Options small;
    small.limits.maxEntryBytes = 0;
    MT_EQ(failure(extractArchive(scratch.root / L"many.zip", target, small)), std::string("error.archive.limit"));
    MT_EQ(countChildren(target), std::size_t{0});
}

MT_TEST(cancel_and_bad_input_report_clear_keys) {
    Scratch scratch;
    writeFile(scratch.root / L"plain.zip", rawZip({{"a.txt", "a"}}));
    std::stop_source stop;
    stop.request_stop();
    Options cancelled;
    cancelled.stop = stop.get_token();
    MT_EQ(failure(listArchive(scratch.root / L"plain.zip", cancelled)), std::string("error.archive.cancelled"));

    writeFile(scratch.root / L"bad.zip", "this is not an archive");
    MT_CHECK(failure(listArchive(scratch.root / L"bad.zip")).starts_with("error.archive."));
    writeFile(scratch.root / L"file.abc", "x");
    MT_EQ(failure(listArchive(scratch.root / L"file.abc")), std::string("error.archive.unsupported"));
    MT_EQ(failure(listArchive(scratch.root / L"missing.zip")), std::string("error.archive.io"));
    const fs::path none[]{scratch.root / L"missing.txt"};
    MT_EQ(failure(createArchive(none, scratch.root / L"x.zip")), std::string("error.archive.io"));
    MT_EQ(countChildren(scratch.root), std::size_t{3});
}

MT_TEST(archive_inside_its_own_source_is_refused) {
    Scratch scratch;
    const fs::path sources[]{makeTree(scratch.root)};
    MT_EQ(failure(createArchive(sources, scratch.root / L"src" / L"self.zip")), std::string("error.archive.destination"));
    MT_CHECK(!fs::exists(scratch.root / L"src" / L"self.zip"));
}

MT_TEST(progress_reports_stages) {
    Scratch scratch;
    const fs::path sources[]{makeTree(scratch.root)};
    std::vector<Stage> stages;
    CreateOptions create;
    create.progress = [&](const Progress& progress) { stages.push_back(progress.stage); };
    const auto made = ok(createArchive(sources, scratch.root / L"out.zip", create));
    MT_CHECK(std::find(stages.begin(), stages.end(), Stage::Write) != stages.end());
    MT_CHECK(std::find(stages.begin(), stages.end(), Stage::Verify) != stages.end());
    stages.clear();
    Options extract;
    extract.progress = create.progress;
    const auto target = scratch.root / L"dest";
    fs::create_directories(target);
    ok(extractArchive(made.paths.front(), target, extract));
    MT_CHECK(std::find(stages.begin(), stages.end(), Stage::Read) != stages.end());
    MT_CHECK(std::find(stages.begin(), stages.end(), Stage::Verify) != stages.end());
}

MT_TEST(seven_zip_password_round_trip) {
    const auto tool = sevenZip();
    if (tool.empty()) return;
    for (const auto* name : {L"locked.7z", L"locked.zip"}) {
        Scratch scratch;
        const fs::path sources[]{makeTree(scratch.root)};
        CreateOptions create;
        create.sevenZip = tool;
        const std::string_view password = fs::path(name).extension() == L".zip" ? "Password 1" : "пароль 1";
        create.password = password;
        const auto made = ok(createArchive(sources, scratch.root / name, create));
        const auto target = scratch.root / L"dest";
        fs::create_directories(target);
        Options plain;
        plain.sevenZip = tool;
        const auto missing = failure(extractArchive(made.paths.front(), target, plain));
        MT_CHECK(missing == "error.archive.password" || missing == "error.archive.password_or_invalid");
        Options wrong = plain;
        wrong.password = "wrong";
        MT_CHECK(!extractArchive(made.paths.front(), target, wrong));
        MT_EQ(countChildren(target), std::size_t{0});
        Options right = plain;
        right.password = password;
        okStatus(testArchive(made.paths.front(), right));
        const auto output = ok(extractArchive(made.paths.front(), target, right));
        MT_EQ(output.paths.front().filename(), fs::path(L"src"));
        checkTree(target / L"src");
    }
}

MT_TEST(seven_zip_volumes_round_trip) {
    const auto tool = sevenZip();
    if (tool.empty()) return;
    Scratch scratch;
    std::string noise(300000, '\0');
    std::uint32_t state = 12345;
    for (auto& ch : noise) {
        state = state * 1103515245u + 12345u;
        ch = static_cast<char>(state >> 24);
    }
    writeFile(scratch.root / L"data" / L"noise.bin", noise);
    const fs::path sources[]{scratch.root / L"data"};
    CreateOptions create;
    create.sevenZip = tool;
    create.volumeBytes = 100000;
    const auto made = ok(createArchive(sources, scratch.root / L"parts.7z", create));
    MT_CHECK(made.paths.size() >= 3);
    MT_EQ(made.paths.front().filename(), fs::path(L"parts.7z.001"));
    Options read;
    read.sevenZip = tool;
    const auto target = scratch.root / L"dest";
    fs::create_directories(target);
    const auto output = ok(extractArchive(made.paths.front(), target, read));
    MT_EQ(readFile(output.paths.front() / L"noise.bin"), noise);
}

MT_TEST(tar_keeps_names_outside_the_system_code_page) {
    Scratch scratch;
    writeFile(scratch.root / L"src" / L"\u65e5\u672c.txt", "one");
    writeFile(scratch.root / L"src" / (std::wstring(120, L'x') + L".txt"), "two");
    writeFile(scratch.root / L"other" / L"three.txt", "three");
    const fs::path sources[]{scratch.root / L"src", scratch.root / L"other" / L"three.txt"};
    for (const auto* name : {L"a.tar", L"a.tar.gz", L"a.zip"}) {
        const auto made = ok(createArchive(sources, scratch.root / name));
        const auto listing = ok(listArchive(made.paths.front()));
        MT_EQ(listing.entries.size(), std::size_t{4});
        const auto target = scratch.root / L"to" / name;
        fs::create_directories(target);
        const auto output = ok(extractArchive(made.paths.front(), target));
        const auto folder = output.paths.front();
        MT_EQ(readFile(folder / L"src" / L"\u65e5\u672c.txt"), std::string("one"));
        MT_EQ(readFile(folder / L"src" / (std::wstring(120, L'x') + L".txt")), std::string("two"));
        MT_EQ(readFile(folder / L"three.txt"), std::string("three"));
    }
}

MT_TEST(seven_zip_reads_packed_tar_and_keeps_all_names) {
    const auto tool = sevenZip();
    if (tool.empty()) return;
    Scratch scratch;
    writeFile(scratch.root / L"src" / L"\u65e5\u672c.txt", "one");
    writeFile(scratch.root / L"src" / L"b.txt", "two");
    const fs::path sources[]{scratch.root / L"src"};
    CreateOptions create;
    create.sevenZip = tool;
    for (const auto* name : {L"a.tar.xz", L"a.tar.bz2", L"a.tar.zst", L"a.7z"}) {
        const auto made = ok(createArchive(sources, scratch.root / name, create));
        const auto target = scratch.root / L"to" / name;
        fs::create_directories(target);
        const auto output = ok(extractArchive(made.paths.front(), target, create));
        MT_EQ(readFile(output.paths.front() / L"\u65e5\u672c.txt"), std::string("one"));
        MT_EQ(countChildren(output.paths.front()), std::size_t{2});
    }
}

MT_TEST(zip_refuses_passwords_that_other_programs_cannot_read) {
    const auto tool = sevenZip();
    if (tool.empty()) return;
    Scratch scratch;
    const fs::path sources[]{makeTree(scratch.root)};
    CreateOptions create;
    create.sevenZip = tool;
    create.password = "пароль";
    MT_EQ(failure(createArchive(sources, scratch.root / L"a.zip", create)), std::string("error.archive.zip_password"));
}
