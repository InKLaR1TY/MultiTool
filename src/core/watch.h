#pragma once

#include <windows.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

namespace mt::core {

struct FolderSpec {
    std::string id;
    std::filesystem::path path;
    bool subfolders;
    bool operator==(const FolderSpec&) const = default;
};

enum class FolderChange { Added, Removed, Unavailable, Available };

struct FolderEvent {
    std::string id;
    std::filesystem::path path;
    FolderChange change;
};

class FolderWatch {
public:
    FolderWatch(std::vector<FolderSpec> folders, std::function<void()> wake, HWND window = nullptr);
    ~FolderWatch();
    bool matches(const std::vector<FolderSpec>& folders) const;
    void retry();
    void release(HDEVNOTIFY ejection);
    std::vector<FolderEvent> take();

private:
    struct State;
    std::unique_ptr<State> state_;
};

void listTriggerFolder(const FolderSpec& folder, const std::function<void(const WIN32_FIND_DATAW&, const std::filesystem::path&)>& visit);

}
