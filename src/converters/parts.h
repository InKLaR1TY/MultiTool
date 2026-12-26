#pragma once

#include "shared/temp_marker.h"
#include "converters.h"
#include "ocr/ocr.h"

#include <string>
#include <string_view>
#include <vector>

namespace mt::converters {

struct Warning {
    std::string key, detail;
};

void warn(ConvertResult& result, const std::vector<Warning>& warnings);
ConvertResult failed(std::string_view key, std::string detail = {});
ConvertResult saveBytes(const std::filesystem::path& output, std::string_view bytes);
ConvertResult convertData(const FileJob& job);
ConvertResult convertTable(const FileJob& job);
ConvertResult convertModel(const FileJob& job);
ConvertResult convertWords(const FileJob& job);
ConvertResult convertFont(const FileJob& job);
ConvertResult convertArchive(const FileJob& job);
ConvertResult convertFromPdf(const FileJob& job);
ConvertResult convertPicture(const FileJob& job);
ConvertResult convertDrawing(const FileJob& job);
ActionResult runImageTool(std::string_view id, const ActionContext& context, const Json& params);
ActionResult runMediaTool(std::string_view id, const ActionContext& context, const Json& params);
ActionResult runArchiveTool(std::string_view id, const ActionContext& context, const Json& params);
ActionResult runPdfTool(std::string_view id, const ActionContext& context, const Json& params);

class WorkFolder {
public:
    explicit WorkFolder(const std::filesystem::path& parent);
    ~WorkFolder();
    WorkFolder(const WorkFolder&) = delete;
    WorkFolder& operator=(const WorkFolder&) = delete;
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
    TempMarker marker_;
};

ocr::Options readingOptions(std::stop_token stop);
std::wstring suffix(std::string_view key);
std::filesystem::path temporaryFolder();
std::filesystem::path freePath(const std::filesystem::path& wanted);
std::filesystem::path moveTo(const std::filesystem::path& file, const std::filesystem::path& wanted);
std::filesystem::path engine(std::string_view id);
std::filesystem::path outputFolder(const ActionContext& context);
std::filesystem::path beside(const ActionContext& context, std::wstring_view suffix, std::wstring_view extension);
ActionResult toolFailed(std::string_view key, std::string detail = {});
ActionResult toolDone(std::vector<std::filesystem::path> outputs);

}
