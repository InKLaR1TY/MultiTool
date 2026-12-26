#include "internal.h"

#include "shared/strings.h"

namespace mt::archive {
namespace {

using namespace detail;

enum class Engine { Zip, Gzip, Tar, SevenZip };

Engine engineFor(const LockedInput& input, Format format, const Options& options) {
    if (input.split) return Engine::SevenZip;
    switch (format) {
    case Format::Zip: return Engine::Zip;
    case Format::Gzip: return gzipHoldsTar(input, options) ? Engine::Tar : Engine::Gzip;
    case Format::Tar:
    case Format::Bzip2:
    case Format::Xz:
    case Format::Zstd: return Engine::Tar;
    case Format::Rar:
    case Format::Iso: return mt::equalsIgnoreCase(options.sevenZip.filename().native(), L"7z.exe") ? Engine::SevenZip : Engine::Tar;
    default: return options.sevenZip.empty() ? Engine::Tar : Engine::SevenZip;
    }
}

bool scan(const LockedInput& input, Format format, const Options& options, const ConsumeEntry& consume, bool payload,
    Listing& extras) {
    auto engine = engineFor(input, format, options);
    if (engine == Engine::Zip) {
        const auto outcome = readZip(input, options, consume, payload, extras);
        if (outcome == ZipRead::Done) return true;
        if (outcome == ZipRead::NeedsPassword && !options.password) fail("password");
        if (outcome == ZipRead::NeedsPassword || !options.sevenZip.empty()) return false;
        engine = Engine::Tar;
    }
    if (engine == Engine::SevenZip) return false;
    if (engine == Engine::Gzip) readGzip(input, options, consume);
    else readTar(input, format, options, consume, extras);
    return true;
}

void addSevenZipEntries(const LockedInput& input, const Options& options, Manifest& manifest, bool needKey) {
    for (auto& entry : listSevenZip(input, options)) {
        if (needKey && entry.encrypted && !options.password) fail("password");
        manifest.add(std::move(entry));
    }
}

struct Collected {
    std::vector<Source> sources;
    std::vector<fs::path> names;
    fs::path directory;
    bool links = false;
    bool sameFolder = true;
};

bool inside(const fs::path& path, const fs::path& folder) {
    const std::wstring_view text = path.native();
    const std::wstring_view prefix = folder.native();
    return text.size() > prefix.size() && text[prefix.size()] == L'\\' && mt::equalsIgnoreCase(text.substr(0, prefix.size()), prefix);
}

void collect(const fs::path& root, Manifest& manifest, Collected& collected, const Options& options) {
    const auto flags = attributes(root);
    if (flags == INVALID_FILE_ATTRIBUTES) fail("io");
    if (flags & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) fail("link");
    const auto base = root.filename();
    const auto add = [&](const fs::path& name, const fs::path& path, bool directory, std::uint64_t size) {
        manifest.add({utf8(name.generic_wstring()), size, directory, false});
        collected.sources.push_back({manifest.entries().back(), path});
    };
    if (!(flags & FILE_ATTRIBUTE_DIRECTORY)) {
        add(base, root, false, fs::file_size(formats::longPath(root)));
        return;
    }
    add(base, root, true, 0);
    const auto longRoot = formats::longPath(root);
    for (fs::recursive_directory_iterator walk(longRoot), end; walk != end; ++walk) {
        checkStop(options);
        const auto path = walk->path();
        const auto entryFlags = attributes(path);
        if (entryFlags == INVALID_FILE_ATTRIBUTES) fail("io");
        const bool directory = (entryFlags & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (entryFlags & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) {
            collected.links = true;
            if (directory) walk.disable_recursion_pending();
            continue;
        }
        add(base / path.lexically_relative(longRoot), path, directory, directory ? 0 : walk->file_size());
    }
}

void verifyCreated(const fs::path& first, Format format, const Manifest& manifest, const Options& options) {
    report(options, Stage::Verify, 0);
    Options check = options;
    check.format = format;
    check.limits.maxRatio = ~std::uint64_t{0};
    check.progress = {};
    std::uint64_t files = 0;
    std::uint64_t bytes = 0;
    {
        const LockedInput locked(first, check);
        Listing extras;
        const ConsumeEntry tally = [&](const Entry& entry, ByteSource& content, std::optional<std::int64_t>) {
            if (!entry.directory) {
                ++files;
                bytes += entry.size;
            }
            drain(content);
        };
        if (!scan(locked, format, check, tally, true, extras)) {
            for (const auto& entry : listSevenZip(locked, check)) {
                if (entry.directory) continue;
                ++files;
                bytes += entry.size;
            }
            testSevenZip(locked, check);
        }
    }
    std::uint64_t expectedFiles = 0;
    std::uint64_t expectedBytes = 0;
    for (const auto& entry : manifest.entries()) {
        if (entry.directory) continue;
        ++expectedFiles;
        expectedBytes += entry.size;
    }
    if (files != expectedFiles || bytes != expectedBytes) fail("verify");
}

std::vector<fs::path> publishVolumes(const std::vector<fs::path>& parts, const fs::path& output) {
    for (unsigned number = 1; number <= 10000; ++number) {
        auto base = output;
        if (number > 1)
            base = output.parent_path() / (output.stem().native() + L" (" + std::to_wstring(number) + L")" + output.extension().native());
        std::vector<fs::path> names;
        bool available = true;
        for (std::size_t index = 0; index <= parts.size() && available; ++index) {
            auto digits = std::to_wstring(index + 1);
            if (digits.size() < 3) digits.insert(0, 3 - digits.size(), L'0');
            auto name = base;
            name += L"." + digits;
            if (attributes(name) != INVALID_FILE_ATTRIBUTES) available = false;
            else if (index < parts.size()) names.push_back(std::move(name));
        }
        if (!available) continue;
        for (std::size_t index = 0; index < parts.size(); ++index) {
            if (!MoveFileExW(formats::longPath(parts[index]).c_str(), formats::longPath(names[index]).c_str(), 0))
                fail("destination", std::to_string(GetLastError()));
        }
        return names;
    }
    fail("destination");
}

}

Result<Listing> listArchive(const std::filesystem::path& input, const Options& options) noexcept {
    return guard([&] {
        const LockedInput locked(input, options);
        const auto format = inferFormat(locked.path, options.format);
        Manifest manifest(options, 0);
        Listing extras;
        const ConsumeEntry add = [&](const Entry& entry, ByteSource& content, std::optional<std::int64_t>) {
            manifest.add(entry);
            drain(content);
        };
        if (!scan(locked, format, options, add, false, extras)) addSevenZipEntries(locked, options, manifest, false);
        auto listing = manifest.listing();
        listing.notices = std::move(extras.notices);
        return listing;
    });
}

Status testArchive(const std::filesystem::path& input, const Options& options) noexcept {
    return guard([&] {
        const LockedInput locked(input, options);
        const auto format = inferFormat(locked.path, options.format);
        Manifest manifest(options, locked.size);
        Listing extras;
        std::uint64_t done = 0;
        std::vector<std::uint8_t> buffer(1u << 16);
        const ConsumeEntry check = [&](const Entry& entry, ByteSource& content, std::optional<std::int64_t>) {
            manifest.add(entry);
            std::uint64_t size = 0;
            while (const auto count = readSome(content, buffer)) {
                size += count;
                done += count;
                report(options, Stage::Verify, done);
            }
            if (size != entry.size) fail("invalid");
        };
        if (!scan(locked, format, options, check, true, extras)) {
            addSevenZipEntries(locked, options, manifest, true);
            testSevenZip(locked, options);
        }
    });
}

Result<Output> extractArchive(const std::filesystem::path& input, const std::filesystem::path& targetDirectory,
    const Options& options) noexcept {
    return guard([&] {
        const auto target = fullPath(targetDirectory);
        checkAncestors(target);
        const LockedInput locked(input, options);
        const auto format = inferFormat(locked.path, options.format);
        Manifest manifest(options, locked.size);
        Listing extras;
        const TempDirectory temp(target);
        const auto payload = temp.path() / L"payload";
        {
            auto folder = need(formats::SafeFolder::open(payload));
            std::uint64_t written = 0;
            const ConsumeEntry store = [&](const Entry& entry, ByteSource& content, std::optional<std::int64_t> modified) {
                manifest.add(entry);
                const auto name = manifest.entries().back().name;
                if (entry.directory) {
                    need(folder->addDirectory(name, options.stop));
                    drain(content);
                    return;
                }
                const auto start = written;
                need(folder->addFile(name, content, modified, options.stop, [&](std::uint64_t bytes) {
                    if (options.progress) options.progress({Stage::Write, start + bytes, {}});
                }));
                written += entry.size;
            };
            if (!scan(locked, format, options, store, true, extras)) {
                addSevenZipEntries(locked, options, manifest, true);
                extractSevenZip(locked, options, payload, manifest);
            }
            folder->keep();
        }
        report(options, Stage::Verify, manifest.bytes(), manifest.bytes());
        verifyTree(payload, manifest, options);
        Output output;
        output.paths = publishTree(payload, target, locked.path, manifest, options);
        output.notices = std::move(extras.notices);
        output.wrapped = topLevelCount(manifest) > 1;
        return output;
    });
}

Result<Output> createArchive(std::span<const std::filesystem::path> sources, const std::filesystem::path& target,
    const CreateOptions& options) noexcept {
    return guard([&] {
        if (sources.empty()) fail("empty");
        const auto output = fullPath(target);
        const auto format = inferFormat(output, options.format);
        if (format == Format::Rar || format == Format::Iso) fail("unsupported");
        const bool external = options.password.has_value() || options.volumeBytes.has_value();
        if (external && format != Format::Zip && format != Format::SevenZip) fail("unsupported");
        checkAncestors(output.parent_path());
        report(options, Stage::Scan, 0);

        Manifest manifest(options, 0);
        Collected collected;
        for (const auto& source : sources) {
            const auto root = fullPath(source);
            if (root == root.parent_path() || !root.has_filename()) fail("unsafe_path");
            if (inside(output, root)) fail("destination");
            if (collected.names.empty()) collected.directory = root.parent_path();
            else if (!mt::equalsIgnoreCase(collected.directory.native(), root.parent_path().native())) collected.sameFolder = false;
            collected.names.push_back(root.filename());
            collect(root, manifest, collected, options);
        }
        std::vector<Notice> notices;
        if (format == Format::SevenZip || external) {
            if (!collected.sameFolder) fail("unsupported", "folders");
            if (collected.links) fail("link");
        } else if (collected.links) {
            notices.push_back({"archive.notice.links_skipped"});
        }

        const TempDirectory temp(output.parent_path());
        const auto staged = temp.path() / output.filename();
        if (external || (format == Format::SevenZip && !options.sevenZip.empty())) createSevenZip(format, collected.directory, collected.names, staged, options);
        else if (format == Format::Zip) createZip(collected.sources, staged, options);
        else if (format == Format::SevenZip) createSystemSevenZip(collected.directory, collected.names, staged, options);
        else createTar(format, collected.sources, staged, options);

        auto first = staged;
        if (options.volumeBytes) first += L".001";
        const auto made = options.volumeBytes ? volumes(first) : std::vector<fs::path>{staged};
        verifyCreated(first, format, manifest, options);

        Output result;
        if (options.volumeBytes) result.paths = publishVolumes(made, output);
        else result.paths.push_back(publish(staged, output, false));
        result.notices = std::move(notices);
        return result;
    });
}

}
