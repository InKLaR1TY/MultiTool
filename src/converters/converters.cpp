#include "parts.h"
#include "speech.h"

#include "convert/formats.h"
#include "convert/tools.h"
#include "documents/convert.h"
#include "formats/io.h"
#include "shared/i18n.h"

#include <algorithm>

namespace mt::converters {

ConvertResult failed(std::string_view key, std::string detail) {
    ConvertResult result;
    result.errorKey = key;
    result.errorDetail = std::move(detail);
    return result;
}

void warn(ConvertResult& result, const std::vector<Warning>& warnings) {
    if (warnings.empty()) return;
    result.warningKey = warnings.front().key;
    result.warningDetail = warnings.front().detail;
    if (warnings.size() == 1) return;
    std::string all;
    for (std::size_t index = 0; index < std::min<std::size_t>(warnings.size(), 4); ++index) {
        auto text = tr(warnings[index].key);
        if (const auto at = text.find("%1"); at != text.npos) text.replace(at, 2, warnings[index].detail);
        all += (index ? " " : "") + text;
    }
    result.warningKey = "notice.convert.several";
    result.warningDetail = std::move(all);
}

ConvertResult saveBytes(const std::filesystem::path& output, std::string_view bytes) {
    auto file = formats::OutputFile::create(output);
    if (!file) return failed(file.error().key, file.error().detail);
    if (auto written = (*file)->write(formats::asBytes(bytes)); !written) return failed(written.error().key, written.error().detail);
    auto saved = (*file)->commit();
    if (!saved) return failed(saved.error().key, saved.error().detail);
    ConvertResult result;
    result.output = std::move(*saved);
    return result;
}

ConvertResult convertWords(const FileJob& job) {
    documents::ConvertOptions options;
    options.stop = job.stop;
    auto converted = documents::convertDocument(job.input, job.output, options);
    if (!converted) return failed(converted.error().key, converted.error().detail);
    ConvertResult result;
    result.output = std::move(converted->output);
    std::vector<Warning> warnings;
    for (auto& notice : converted->notices) {
        if (notice.key != "notice.documents.layout" && notice.key != "notice.documents.slides_layout") warnings.push_back({std::move(notice.key), std::move(notice.detail)});
    }
    warn(result, warnings);
    return result;
}

ConvertResult convertByOwnCode(const FileJob& job) {
    const auto* from = convert::findFormat(job.from);
    const auto* to = convert::findFormat(job.to);
    if (!from || !to) return failed("error.convert.input");
    if (from->media == convert::Media::Picture || to->media == convert::Media::Picture) return convertDrawing(job);
    if (from->id == "pdf") return convertFromPdf(job);
    if (convert::isMedia(*from)) return convertPicture(job);
    if (from->media == convert::Media::Table || to->media == convert::Media::Table) return convertTable(job);
    switch (from->media) {
    case convert::Media::Document: return convertWords(job);
    case convert::Media::Model: return convertModel(job);
    case convert::Media::Font: return convertFont(job);
    case convert::Media::Archive: return convertArchive(job);
    case convert::Media::Data:
    case convert::Media::Subtitle: return convertData(job);
    default: return failed("error.convert.route");
    }
}

void install() {
    setFileConverter(convertByOwnCode);
    setToolHandler("archive", runArchiveTool);
    setToolHandler("pdf", runPdfTool);
    setToolHandler("image", runImageTool);
    setToolHandler("video", runMediaTool);
    setToolHandler("audio", runMediaTool);
    setToolHandler("media", runSpeech);
}

}
