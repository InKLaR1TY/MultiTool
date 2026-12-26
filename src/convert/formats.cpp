#include "formats.h"

#include "shared/modules.h"
#include "shared/strings.h"

#include <algorithm>
#include <array>
#include <utility>

namespace mt::convert {
namespace {

const Format formats[] = {
    {"png", Media::Image, true, L"png_pipe", L"image2", {L"-c:v", L"png", L"-pix_fmt", L"rgba", L"-update", L"1"}},
    {"jpg", Media::Image, true, L"jpeg_pipe", L"image2", {L"-c:v", L"mjpeg", L"-q:v", L"2", L"-update", L"1"}},
    {"webp", Media::Image, false, L"webp_pipe", L"webp", {L"-c:v", L"libwebp", L"-quality", L"85", L"-compression_level", L"4"}},
    {"bmp", Media::Image, true, L"bmp_pipe", L"image2", {L"-c:v", L"bmp", L"-pix_fmt", L"bgr24", L"-update", L"1"}},
    {"tiff", Media::Image, true, L"tiff_pipe", L"image2", {L"-c:v", L"tiff", L"-pix_fmt", L"rgba", L"-compression_algo", L"lzw", L"-update", L"1"}},
    {"gif", Media::Image, true, L"gif", L"gif", {L"-loop", L"0"}},
    {"ico", Media::Image, true, L"ico", L"", {}},
    {"mp4", Media::Video, false, L"mov", L"mp4", {L"-c:v", L"libx264", L"-crf", L"20", L"-preset", L"medium", L"-movflags", L"+faststart"}},
    {"mov", Media::Video, false, L"mov", L"mov", {L"-c:v", L"libx264", L"-crf", L"20", L"-preset", L"medium"}},
    {"mkv", Media::Video, false, L"matroska", L"matroska", {L"-c:v", L"libx264", L"-crf", L"20", L"-preset", L"medium"}},
    {"webm", Media::Video, false, L"matroska", L"webm", {L"-c:v", L"libvpx-vp9", L"-crf", L"30", L"-b:v", L"0", L"-deadline", L"good", L"-cpu-used", L"4", L"-row-mt", L"1"}},
    {"avi", Media::Video, false, L"avi", L"avi", {L"-c:v", L"mpeg4", L"-q:v", L"3"}},
    {"mp3", Media::Audio, false, L"mp3", L"mp3", {L"-c:a", L"libmp3lame", L"-q:a", L"2"}},
    {"wav", Media::Audio, false, L"wav", L"wav", {L"-c:a", L"pcm_s24le"}},
    {"flac", Media::Audio, false, L"flac", L"flac", {L"-c:a", L"flac", L"-compression_level", L"5"}},
    {"ogg", Media::Audio, false, L"ogg", L"ogg", {L"-c:a", L"libvorbis", L"-q:a", L"5"}},
    {"m4a", Media::Audio, false, L"mov", L"ipod", {L"-c:a", L"aac", L"-b:a", L"192k", L"-movflags", L"+faststart"}},
    {"pdf", Media::Document, false, L"", L"", {}},
    {"html", Media::Document, false, L"", L"", {}},
    {"docx", Media::Document, false, L"", L"", {}},
    {"doc", Media::Document, false, L"", L"", {}},
    {"ppt", Media::Document, false, L"", L"", {}},
    {"pptx", Media::Document, false, L"", L"", {}},
    {"pptm", Media::Document, false, L"", L"", {}},
    {"odp", Media::Document, false, L"", L"", {}},
    {"docm", Media::Document, false, L"", L"", {}},
    {"dotx", Media::Document, false, L"", L"", {}},
    {"md", Media::Document, false, L"", L"", {}},
    {"txt", Media::Document, false, L"", L"", {}},
    {"epub", Media::Document, false, L"", L"", {}},
    {"fb2", Media::Document, false, L"", L"", {}},
    {"odt", Media::Document, false, L"", L"", {}},
    {"rtf", Media::Document, false, L"", L"", {}},
    {"xlsx", Media::Table, false, L"", L"", {}},
    {"ods", Media::Table, false, L"", L"", {}},
    {"csv", Media::Table, false, L"", L"", {}},
    {"tsv", Media::Table, false, L"", L"", {}},
    {"sqlite", Media::Table, false, L"", L"", {}},
    {"xlsm", Media::Table, false, L"", L"", {}},
    {"json", Media::Data, false, L"", L"", {}},
    {"yaml", Media::Data, false, L"", L"", {}},
    {"toml", Media::Data, false, L"", L"", {}},
    {"xml", Media::Data, false, L"", L"", {}},
    {"ini", Media::Data, false, L"", L"", {}},
    {"srt", Media::Subtitle, false, L"", L"", {}},
    {"vtt", Media::Subtitle, false, L"", L"", {}},
    {"ass", Media::Subtitle, false, L"", L"", {}},
    {"sbv", Media::Subtitle, false, L"", L"", {}},
    {"stl", Media::Model, false, L"", L"", {}},
    {"obj", Media::Model, false, L"", L"", {}},
    {"ply", Media::Model, false, L"", L"", {}},
    {"glb", Media::Model, false, L"", L"", {}},
    {"gltf", Media::Model, false, L"", L"", {}},
    {"3mf", Media::Model, false, L"", L"", {}},
    {"ttf", Media::Font, false, L"", L"", {}},
    {"otf", Media::Font, false, L"", L"", {}},
    {"woff", Media::Font, false, L"", L"", {}},
    {"zip", Media::Archive, false, L"", L"", {}},
    {"7z", Media::Archive, false, L"", L"", {}},
    {"tar", Media::Archive, false, L"", L"", {}},
    {"tgz", Media::Archive, false, L"", L"", {}},
    {"txz", Media::Archive, false, L"", L"", {}},
    {"tbz2", Media::Archive, false, L"", L"", {}},
    {"tzst", Media::Archive, false, L"", L"", {}},
    {"rar", Media::Archive, false, L"", L"", {}},
    {"iso", Media::Archive, false, L"", L"", {}},
    {"svg", Media::Picture, false, L"", L"", {}},
    {"heic", Media::Picture, false, L"", L"", {}},
    {"avif", Media::Picture, false, L"", L"", {}},
    {"jxl", Media::Picture, false, L"", L"", {}},
    {"psd", Media::Picture, false, L"", L"", {}},
    {"tga", Media::Picture, false, L"", L"", {}},
    {"jp2", Media::Picture, false, L"", L"", {}},
    {"exr", Media::Picture, false, L"", L"", {}},
    {"dds", Media::Picture, false, L"", L"", {}},
    {"cr2", Media::Picture, false, L"", L"", {}},
    {"nef", Media::Picture, false, L"", L"", {}},
    {"arw", Media::Picture, false, L"", L"", {}},
    {"dng", Media::Picture, false, L"", L"", {}},
};

constexpr std::pair<std::string_view, std::string_view> otherNames[] = {{"htm", "html"}, {"yml", "yaml"}, {"markdown", "md"}, {"ssa", "ass"},
    {"db", "sqlite"}, {"db3", "sqlite"}, {"sqlite3", "sqlite"},
    {"ott", "odt"}, {"fodt", "odt"}, {"tbz", "tbz2"}, {"heif", "heic"}, {"jpeg", "jpg"}, {"tif", "tiff"}};

constexpr std::pair<std::string_view, std::string_view> doubleNames[] = {{".fb2.zip", "fb2"}, {".tar.gz", "tgz"}, {".tar.xz", "txz"},
    {".tar.bz2", "tbz2"}, {".tar.zst", "tzst"}};

template<std::size_t size>
bool among(const std::array<std::string_view, size>& names, std::string_view id) {
    return std::ranges::find(names, id) != names.end();
}

bool fileRoute(const Format& from, const Format& to) {
    constexpr std::array<std::string_view, 15> readable{"docx", "docm", "dotx", "doc", "ppt", "pptx", "pptm", "odp",
        "html", "md", "txt", "epub", "fb2", "odt", "rtf"};
    constexpr std::array<std::string_view, 9> written{"pdf", "docx", "html", "md", "txt", "epub", "fb2", "odt", "rtf"};
    if (from.id == "pdf") return to.id != "pdf" && among(written, to.id);
    if (from.media == Media::Document) return among(readable, from.id) && among(written, to.id);
    if (from.media == Media::Font) {
        if (to.id == "html" || to.id == "pdf") return true;
        return to.media == Media::Font && (from.id == "woff" || to.id == "woff");
    }
    if (to.id == "xlsm" || to.id == "rar" || to.id == "iso") return false;
    if (from.media == Media::Table && (to.id == "json" || to.id == "pdf" || to.id == "html")) return true;
    if (from.id == "json" && to.media == Media::Table) return true;
    return from.media == to.media;
}

}

bool isMedia(const Format& format) {
    return format.media == Media::Image || format.media == Media::Video || format.media == Media::Audio;
}

std::string_view doubleExtension(const std::filesystem::path& file) {
    const auto name = wideToUtf8(file.filename().native());
    if (!name) return {};
    const auto lower = asciiLower(*name);
    for (const auto& known : doubleNames) if (lower.ends_with(known.first)) return known.first;
    return {};
}

std::string_view formatByExtension(const std::filesystem::path& file) {
    if (const auto name = doubleExtension(file); !name.empty()) return std::ranges::find(doubleNames, name, &std::pair<std::string_view, std::string_view>::first)->second;
    const auto name = wideToUtf8(file.extension().native());
    if (!name || name->size() < 2) return {};
    const auto extension = asciiLower(name->substr(1));
    const auto other = std::ranges::find(otherNames, std::string_view(extension), &std::pair<std::string_view, std::string_view>::first);
    const auto* format = findFormat(other == std::end(otherNames) ? std::string_view(extension) : other->second);
    return format ? format->id : std::string_view{};
}

std::span<const Format> allFormats() {
    return formats;
}

const Format* findFormat(std::string_view id) {
    const auto it = std::ranges::find(formats, id, &Format::id);
    return it == std::end(formats) ? nullptr : it;
}

std::string_view formatFamily(const Format& format) {
    switch (format.media) {
    case Media::Image: return format.wic ? "convert.images" : "convert.media";
    case Media::Picture: return "convert.pictures";
    case Media::Video:
    case Media::Audio: return "convert.media";
    case Media::Table: return "convert.tables";
    case Media::Data: return "convert.data";
    case Media::Subtitle: return "convert.subtitles";
    case Media::Model: return "convert.models";
    case Media::Font: return "convert.fonts";
    case Media::Archive: return "convert.archives";
    case Media::Document: break;
    }
    return format.id == "epub" || format.id == "fb2" ? "convert.books" : "convert.documents";
}

bool hasRoute(const Format& from, const Format& to) {
    if (from.id == to.id) return false;
    for (const auto* format : {&from, &to}) if (format->id != "pdf" && !moduleInstalled(formatFamily(*format))) return false;
    if ((from.id == "pdf" || (to.id == "pdf" && (isMedia(from) || from.media == Media::Picture))) && !moduleInstalled("convert.pdf")) return false;
    if (from.wic && to.id == "pdf") return true;
    constexpr std::array<std::string_view, 3> drawn{"avif", "jxl", "tga"};
    if (from.media == Media::Image && to.media == Media::Picture) return among(drawn, to.id);
    if (from.media == Media::Picture) return to.media == Media::Image || to.id == "pdf" || among(drawn, to.id);
    if (from.id == "pdf" && (to.id == "png" || to.id == "jpg")) return true;
    if (!isMedia(from) || !isMedia(to)) return !isMedia(from) && !isMedia(to) && fileRoute(from, to);
    if (to.muxer.empty()) return false;
    if (from.media == to.media) return true;
    if (from.media == Media::Video) return to.media == Media::Audio || to.id == "gif";
    return from.id == "gif" && to.media == Media::Video && to.id != "avi";
}

}
