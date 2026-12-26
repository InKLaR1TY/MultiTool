#include "internal.h"

#include "formats/zip.h"

namespace mt::archive::detail {

ZipRead readZip(const LockedInput& input, const Options& options, const ConsumeEntry& consume, bool payload, Listing& extras) {
    formats::ZipOpenOptions settings;
    settings.nameEncoding = options.zipNameEncoding;
    settings.maxEntries = options.limits.maxEntries;
    settings.maxTotalBytes = options.limits.maxOutputBytes;
    const auto reader = need(formats::ZipReader::open(input.path, settings));
    if (reader.nameEncoding() != formats::Encoding::Utf8)
        extras.notices.push_back({"archive.notice.names." + std::string(formats::encodingName(reader.nameEncoding()))});

    bool locked = false;
    bool foreign = false;
    for (const auto& entry : reader.entries()) {
        checkStop(options);
        if (entry.link) fail("link");
        if (entry.encrypted) locked = true;
        else if (!entry.readable()) foreign = true;
    }
    if (locked) return ZipRead::NeedsPassword;
    if (foreign) return ZipRead::NeedsEngine;

    std::uint64_t done = 0;
    for (const auto& entry : reader.entries()) {
        checkStop(options);
        const Entry item{entry.name, entry.directory ? std::uint64_t{0} : entry.size, entry.directory, false};
        if (!payload || entry.directory) {
            formats::MemorySource empty{ByteView{}};
            consume(item, empty, entry.modifiedUnix);
            continue;
        }
        const auto content = need(reader.openEntry(entry, options.stop));
        SizedSource sized(*content, entry.size, true);
        consume(item, sized, entry.modifiedUnix);
        done += entry.size;
        report(options, Stage::Read, done);
    }
    return ZipRead::Done;
}

void createZip(const std::vector<Source>& sources, const fs::path& output, const Options& options) {
    auto file = need(formats::OutputFile::create(output));
    {
        formats::ZipWriter writer(*file);
        std::uint64_t done = 0;
        for (const auto& source : sources) {
            checkStop(options);
            formats::ZipAddOptions settings;
            settings.stop = options.stop;
            if (source.entry.directory) {
                need(writer.addDirectory(source.entry.name, settings));
                continue;
            }
            settings.expectedSize = source.entry.size;
            {
                const auto content = need(formats::InputFile::open(source.path));
                settings.modifiedUnix = need(content->modifiedUnix());
            }
            need(writer.addFile(source.entry.name, source.path, settings));
            done += source.entry.size;
            report(options, Stage::Write, done);
        }
        need(writer.finish());
    }
    need(file->commit());
}

}
