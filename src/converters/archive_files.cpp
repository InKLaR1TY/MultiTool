#include "parts.h"

#include "archive/archive.h"
#include "convert/formats.h"
#include "shared/strings.h"

#include <algorithm>
#include <optional>

namespace mt::converters {
namespace {

using Path = std::filesystem::path;

template<class Options>
Options archiveOptions(std::stop_token stop) {
    Options options;
    options.stop = stop;
    options.sevenZip = engine("7zip-extra");
    return options;
}

std::function<void(const archive::Progress&)> share(std::function<void(double)> report) {
    return [report = std::move(report)](const archive::Progress& now) {
        if (now.total && *now.total) report(std::min(1.0, static_cast<double>(now.bytes) / static_cast<double>(*now.total)));
    };
}

std::vector<Path> entries(const Path& folder) {
    std::vector<Path> found;
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) found.push_back(it->path());
    std::ranges::sort(found);
    return found;
}

ActionResult extract(const ActionContext& context, const Json& params) {
    const auto input = extendedPath(std::filesystem::absolute(context.files.front()));
    auto options = archiveOptions<archive::Options>(context.stop);
    const auto& password = params["password"].asString();
    if (!password.empty()) options.password = password;
    if (context.progress) options.progress = share([&](double part) { context.progress({part, {}, {}}); });
    auto done = archive::extractArchive(input, outputFolder(context), options);
    if (!done) return toolFailed(done.error().key, done.error().detail);
    auto result = toolDone(std::move(done->paths));
    for (auto& notice : done->notices) result.notices.push_back({std::move(notice.key), {}});
    return result;
}

ActionResult create(const ActionContext& context, const Json& params, bool lock) {
    std::vector<Path> sources;
    for (const auto& file : context.files) sources.push_back(extendedPath(std::filesystem::absolute(file)));
    const auto& format = params["format"].asString();
    const auto type = utf8ToWide(format).value_or(L"");
    if (!convert::findFormat(format) || convert::findFormat(format)->media != convert::Media::Archive) return toolFailed("error.action.params");
    const auto& first = sources.front();
    std::error_code error;
    auto name = sources.size() > 1 ? first.parent_path().filename() : std::filesystem::is_directory(first, error) ? first.filename() : first.stem();
    if (name.empty()) name = L"archive";
    const auto target = freePath(outputFolder(context) / (name.native() + L"." + type));
    auto options = archiveOptions<archive::CreateOptions>(context.stop);
    const auto& password = params["password"].asString();
    if (lock) {
        if (password.empty()) return toolFailed("error.archive.password");
        options.password = password;
    }
    if (context.progress) options.progress = share([&](double part) { context.progress({part, {}, {}}); });
    auto done = archive::createArchive(sources, target, options);
    if (!done) return toolFailed(done.error().key, done.error().detail);
    auto result = toolDone(std::move(done->paths));
    for (auto& notice : done->notices) result.notices.push_back({std::move(notice.key), {}});
    return result;
}

}

ConvertResult convertArchive(const FileJob& job) {
    const WorkFolder work(job.output.parent_path());
    if (work.path().empty()) return failed("error.convert.output");
    auto reading = archiveOptions<archive::Options>(job.stop);
    if (job.progress) reading.progress = share([&](double part) { job.progress({part / 2, std::nullopt}); });
    const auto unpacked = work.path() / L"files";
    std::error_code error;
    if (!std::filesystem::create_directory(unpacked, error)) return failed("error.convert.output", std::to_string(error.value()));
    const auto read = archive::extractArchive(job.input, unpacked, reading);
    if (!read) return failed(read.error().key, read.error().detail);
    const auto inside = read->wrapped ? entries(read->paths.front()) : read->paths;
    if (inside.empty()) return failed("error.archive.empty");
    auto writing = archiveOptions<archive::CreateOptions>(job.stop);
    if (job.progress) writing.progress = share([&](double part) { job.progress({0.5 + part / 2, std::nullopt}); });
    auto made = archive::createArchive(inside, work.path() / job.output.filename(), writing);
    if (!made) return failed(made.error().key, made.error().detail);
    ConvertResult result;
    result.output = moveTo(made->paths.front(), job.output);
    if (result.output.empty()) return failed("error.convert.output");
    if (!read->notices.empty()) result.warningKey = read->notices.front().key;
    else if (!made->notices.empty()) result.warningKey = made->notices.front().key;
    return result;
}

ActionResult runArchiveTool(std::string_view id, const ActionContext& context, const Json& params) {
    if (id == "archive.extract") return extract(context, params);
    if (id == "archive.create") return create(context, params, false);
    if (id == "archive.lock") return create(context, params, true);
    if (id == "archive.test") {
        auto options = archiveOptions<archive::Options>(context.stop);
        const auto& password = params["password"].asString();
        if (!password.empty()) options.password = password;
        if (context.progress) options.progress = share([&](double part) { context.progress({part, {}, {}}); });
        const auto done = archive::testArchive(extendedPath(std::filesystem::absolute(context.files.front())), options);
        if (!done) return toolFailed(done.error().key, done.error().detail);
        return toolDone({});
    }
    return toolFailed("error.action.unknown");
}

}
