#include "parts.h"

#include "fonts/fonts.h"
#include "formats/io.h"
#include "print/print.h"
#include "shared/i18n.h"
#include "shared/settings.h"

namespace mt::converters {

ConvertResult convertFont(const FileJob& job) {
    fonts::Options options;
    options.stop = job.stop;
    if (job.progress) options.progress = [&](std::uint64_t done, std::uint64_t total) {
        if (total) job.progress({static_cast<double>(done) / static_cast<double>(total), std::nullopt});
    };
    const WorkFolder work(job.output.parent_path());
    if (work.path().empty()) return failed("error.convert.output");
    const auto made = work.path() / job.output.filename();
    fonts::Output written;
    if (job.to == "html" || job.to == "pdf") {
        const auto page = work.path() / L"page.html";
        const auto language = uiLanguage(Settings::load().root["language"].asString());
        written = fonts::preview(job.input, page, language == "en" ? "en" : "ru", options);
        if (!written.status) return failed(written.status.errorKey);
        if (job.to == "html") {
            written.path = page;
        } else {
            const auto printed = printToPdf(work.path(), L"page.html", made, {}, std::chrono::minutes(2), job.stop);
            if (!printed.ok()) return failed(printed.errorKey, printed.detail);
            written.path = made;
        }
    } else {
        const auto target = job.to == "woff" ? fonts::Format::woff : job.to == "otf" ? fonts::Format::otf : fonts::Format::ttf;
        written = fonts::convert(job.input, made, target, options);
        if (!written.status) return failed(written.status.errorKey);
    }
    ConvertResult result;
    result.output = moveTo(written.path, job.output);
    if (result.output.empty()) return failed("error.convert.output");
    if (!written.status.notices.empty()) result.warningKey = written.status.notices.front().key;
    return result;
}

}
