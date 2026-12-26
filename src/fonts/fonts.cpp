#include "detail.h"

#include "formats/xml.h"

#include <array>

namespace mt::fonts {
namespace {
using namespace detail;

std::string_view errorKey(Error error) noexcept {
    switch (error) {
    case Error::invalid: return "error.fonts.invalid";
    case Error::checksum: return "error.fonts.checksum";
    case Error::unsupported: return "error.fonts.unsupported";
    case Error::woff2: return "error.fonts.woff2";
    case Error::face: return "error.fonts.face";
    case Error::limit: return "error.fonts.limit";
    case Error::io: return "error.fonts.io";
    case Error::cancelled: return "error.fonts.cancelled";
    }
    return "error.fonts.invalid";
}

template<class Operation>
Status run(const Options& options, Operation operation) noexcept {
    try {
        Work work{options, {}, 0};
        work.stop();
        operation(work);
        return {{}, std::move(work.notices)};
    } catch (Error error) {
        return {errorKey(error), {}};
    } catch (const std::bad_alloc&) {
        return {errorKey(Error::limit), {}};
    } catch (...) {
        return {errorKey(Error::io), {}};
    }
}

Face read(const std::filesystem::path& path, Work& work) {
    auto input = take(formats::InputFile::open(path));
    std::array<std::uint8_t, 4> signature{};
    require(input->size() >= signature.size());
    check(input->readAt(0, signature));
    require(u32(signature, 0) != tag("wOF2"), Error::woff2);
    require(input->size() <= maxBytes, Error::limit);
    Bytes bytes(static_cast<std::size_t>(input->size()));
    for (std::size_t i = 0; i < bytes.size();) {
        const auto length = (std::min)(std::size_t{1} << 20, bytes.size() - i);
        check(input->readAt(i, std::span(bytes).subspan(i, length)));
        i += length;
        work.progress(i, bytes.size());
    }
    ++work.stage;
    auto face = unpack(bytes, work);
    ++work.stage;
    embedding(face, work);
    return face;
}

void prepare(Face& face, Work& work) {
    if (face.tables.erase(tag("DSIG"))) work.notices.push_back({"notice.fonts.signature_removed"});
}

void put(formats::OutputFile& output, std::string_view text) {
    check(output.write(formats::asBytes(text)));
}

void base64(formats::OutputFile& output, ByteView bytes, Work& work) {
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::array<char, 16384> buffer{};
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        std::size_t length = 0;
        while (length < buffer.size() && offset < bytes.size()) {
            const auto remaining = bytes.size() - offset;
            const auto a = bytes[offset++];
            const auto b = remaining >= 2 ? bytes[offset++] : 0;
            const auto c = remaining >= 3 ? bytes[offset++] : 0;
            buffer[length++] = alphabet[a >> 2];
            buffer[length++] = alphabet[((a & 3) << 4) | (b >> 4)];
            buffer[length++] = remaining >= 2 ? alphabet[((b & 15) << 2) | (c >> 6)] : '=';
            buffer[length++] = remaining >= 3 ? alphabet[c & 63] : '=';
        }
        work.stop();
        put(output, {buffer.data(), length});
    }
}

void page(formats::OutputFile& output, Face& face, const Info& info, bool ru, Work& work) {
    const bool embed = info.embeddingBits && (*info.embeddingBits & 0x0202) == 0;
    put(output, ru ? "<!doctype html><html lang=\"ru\">" : "<!doctype html><html lang=\"en\">");
    put(output, "<head><meta charset=\"utf-8\"><meta http-equiv=\"Content-Security-Policy\" "
        "content=\"default-src 'none'; style-src 'unsafe-inline'; font-src data:\">");
    put(output, ru ? "<title>Образец шрифта</title>" : "<title>Font specimen</title>");
    put(output, "<style>@page{margin:16mm}body{color:#111;background:#fff;font:14pt system-ui}"
        "p{overflow-wrap:anywhere}.sample{font:24pt Specimen,serif}.large{font-size:38pt}");
    if (embed) {
        prepare(face, work);
        const auto data = woff(face, work);
        put(output, "@font-face{font-family:Specimen;src:url(data:font/woff;base64,");
        base64(output, data, work);
        put(output, ") format('woff')}");
    } else {
        work.notices.push_back({"notice.fonts.preview_no_embedding"});
    }
    put(output, "</style></head><body><h1>");
    const auto& primary = ru ? info.ru : info.en;
    const auto& secondary = ru ? info.en : info.ru;
    const auto& name = primary.full.empty() ? (primary.family.empty() ? secondary.family : primary.family) : primary.full;
    put(output, name.empty() ? (ru ? "Образец шрифта" : "Font specimen") : formats::escapeXml(name));
    put(output, "</h1>");
    put(output, ru ? "<p>Глифы: " : "<p>Glyphs: ");
    put(output, std::to_string(info.glyphCount));
    put(output, ru ? ". Русские буквы: " : ". Russian letters: ");
    put(output, std::to_string(info.russianLetters));
    put(output, "/66.</p>");
    if (embed) {
        put(output, "<p class=\"sample large\">Aa Бб 0123</p>"
            "<p class=\"sample\" lang=\"en\">The quick brown fox jumps over the lazy dog. 0123456789</p>"
            "<p class=\"sample\" lang=\"ru\">Съешь ещё этих мягких французских булок, да выпей чаю. 0123456789</p>");
    } else {
        put(output, ru ? "<p>Шрифт не встроен из-за ограничений или отсутствия сведений о встраивании.</p>"
            : "<p>The font was not embedded because its embedding permissions are limited or unknown.</p>");
    }
    put(output, "</body></html>");
}

}

Inspection inspect(const std::filesystem::path& input, const Options& options) noexcept {
    Inspection result;
    result.status = run(options, [&](Work& work) {
        const auto face = read(input, work);
        result.info = describe(face, work);
        work.progress(1, 1);
    });
    if (!result.status) result.info = {};
    return result;
}

Output convert(const std::filesystem::path& input, const std::filesystem::path& output, Format target,
               const Options& options) noexcept {
    Output result;
    result.status = run(options, [&](Work& work) {
        auto face = read(input, work);
        require(target == Format::woff || target == face.format(), Error::unsupported);
        prepare(face, work);
        const auto data = target == Format::woff ? woff(face, work) : sfnt(face, work);
        auto file = take(formats::OutputFile::create(output));
        for (std::size_t offset = 0; offset < data.size();) {
            const auto count = (std::min)(std::size_t{1} << 20, data.size() - offset);
            work.stop();
            check(file->write(ByteView(data).subspan(offset, count)));
            offset += count;
        }
        work.stop();
        result.path = take(file->commit());
    });
    return result;
}

Output preview(const std::filesystem::path& input, const std::filesystem::path& output,
               std::string_view language, const Options& options) noexcept {
    Output result;
    result.status = run(options, [&](Work& work) {
        auto face = read(input, work);
        const auto info = describe(face, work);
        auto file = take(formats::OutputFile::create(output));
        page(*file, face, info, language == "ru", work);
        work.progress(1, 1);
        result.path = take(file->commit());
    });
    return result;
}

}
