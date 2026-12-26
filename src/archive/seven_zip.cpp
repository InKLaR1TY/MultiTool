#include "internal.h"

#include <algorithm>
#include <array>
#include <charconv>

namespace mt::archive::detail {
namespace {

std::string passwordInput(const Options& options, bool twice) {
    if (!options.password) return {};
    const auto password = *options.password;
    if (password.empty() || password.size() > 1024 || password.find_first_of(std::string_view("\r\n\0", 3)) != password.npos)
        fail("password_format");
    std::string text(password);
    if (twice) {
        text += '\n';
        text += password;
    }
    return text;
}

std::uint64_t decimal(std::string_view text) {
    if (text.empty()) return 0;
    std::uint64_t value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) fail("invalid");
    return value;
}

struct Block {
    std::string path;
    std::uint64_t size = 0;
    bool directory = false;
    bool encrypted = false;
    bool link = false;
    bool used = false;
};

void attributesOf(std::string_view value, Block& block) {
    const auto space = value.find(' ');
    const auto windows = value.substr(0, space);
    if (windows.find('D') != windows.npos) block.directory = true;
    if (space == value.npos) return;
    auto posix = value.substr(space + 1);
    posix.remove_prefix(std::min<std::size_t>(posix.size(), posix.find_first_not_of(' ')));
    if (posix.starts_with('l')) block.link = true;
    if (posix.starts_with('d')) block.directory = true;
}

std::vector<Entry> parseListing(std::string_view text, const Options& options) {
    constexpr std::string_view separator = "\n----------";
    const auto start = text.find(separator);
    if (start == text.npos) fail("invalid");
    text.remove_prefix(start + separator.size());
    std::vector<Entry> entries;
    Block block;
    const auto flush = [&] {
        if (!block.used) return;
        if (block.path.empty()) fail("invalid");
        if (block.link) fail("link");
        if (entries.size() >= options.limits.maxEntries) fail("limit");
        std::replace(block.path.begin(), block.path.end(), '\\', '/');
        entries.push_back({std::move(block.path), block.directory ? std::uint64_t{0} : block.size, block.directory, block.encrypted});
        block = {};
    };
    while (!text.empty()) {
        checkStop(options);
        const auto end = text.find('\n');
        auto line = text.substr(0, end);
        text.remove_prefix(end == text.npos ? text.size() : end + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty()) {
            flush();
            continue;
        }
        const auto equals = line.find(" =");
        if (equals == line.npos) continue;
        const auto key = line.substr(0, equals);
        auto value = line.substr(equals + 2);
        if (value.starts_with(' ')) value.remove_prefix(1);
        if (key == "Path") {
            flush();
            if (value.size() > pathLimit) fail("limit");
            block.path = value;
        } else if (key == "Size") {
            block.size = decimal(value);
        } else if (key == "Folder") {
            block.directory = block.directory || value == "+";
        } else if (key == "Encrypted") {
            block.encrypted = value == "+";
        } else if (key == "Attributes") {
            attributesOf(value, block);
        } else if (key == "Symbolic Link" || key == "Hard Link" || key == "Link") {
            block.link = block.link || !value.empty();
        } else {
            continue;
        }
        block.used = true;
    }
    flush();
    return entries;
}

std::vector<std::wstring> quiet(std::initializer_list<std::wstring> command) {
    std::vector<std::wstring> arguments(command);
    arguments.insert(arguments.end(), {L"-y", L"-bd", L"-bso0", L"-bsp0", L"-sccUTF-8"});
    return arguments;
}

}

fs::path sevenZipTool(const Options& options) {
    if (options.sevenZip.empty()) fail("engine_missing", "7-Zip");
    auto tool = fullPath(options.sevenZip);
    if (!isRegularFile(tool)) fail("engine_missing", "7-Zip");
    return tool;
}

std::vector<Entry> listSevenZip(const LockedInput& input, const Options& options) {
    const auto tool = sevenZipTool(options);
    std::string text;
    try {
        Process process(tool, {L"l", L"-slt", L"-bd", L"-sccUTF-8", L"--", input.path.native()}, {},
            passwordInput(options, false), options);
        std::array<std::uint8_t, 8192> buffer{};
        while (const auto count = readSome(process, buffer)) {
            text.append(formats::asText(ByteView(buffer).first(count)));
            if (text.size() > metadataLimit) fail("limit");
        }
    } catch (const Failure& failure) {
        if (!options.password && failure.error.key == "error.archive.engine_failed") fail("password_or_invalid");
        throw;
    }
    return parseListing(text, options);
}

void testSevenZip(const LockedInput& input, const Options& options) {
    auto arguments = quiet({L"t"});
    arguments.insert(arguments.end(), {L"--", input.path.native()});
    Process process(sevenZipTool(options), arguments, {}, passwordInput(options, false), options);
    process.finish();
}

void extractSevenZip(const LockedInput& input, const Options& options, const fs::path& directory, const Manifest& manifest) {
    auto arguments = quiet({L"x"});
    arguments.insert(arguments.end(), {L"-o" + directory.native(), L"--", input.path.native()});
    Process process(sevenZipTool(options), arguments, directory, passwordInput(options, false), options,
        watchTree(directory, manifest.bytes(), manifest.nodes().size() + 1, options));
    process.finish();
}

void createSevenZip(Format format, const fs::path& directory, const std::vector<fs::path>& names, const fs::path& output,
    const CreateOptions& options) {
    if (format != Format::Zip && format != Format::SevenZip) fail("unsupported");
    auto arguments = quiet({L"a", format == Format::Zip ? L"-tzip" : L"-t7z", L"-mx5", L"-mmt4"});
    if (options.password) {
        if (format == Format::Zip && std::any_of(options.password->begin(), options.password->end(), [](unsigned char c) { return c < 0x20 || c > 0x7E; }))
            fail("zip_password");
        arguments.push_back(L"-p");
        arguments.push_back(format == Format::Zip ? L"-mem=AES256" : L"-mhe=on");
    }
    if (options.volumeBytes) {
        if (*options.volumeBytes < 65536) fail("invalid");
        arguments.push_back(L"-v" + std::to_wstring(*options.volumeBytes) + L"b");
    }
    arguments.push_back(L"--");
    arguments.push_back(output.native());
    for (const auto& name : names) arguments.push_back(name.native());
    Process process(sevenZipTool(options), arguments, directory, passwordInput(options, true), options,
        watchOutput(output.parent_path(), output.filename(), options.volumeBytes.has_value(), options));
    process.finish();
}

}
