#include "support.h"

namespace mt::test {
namespace {

std::filesystem::path place() {
    static const auto folder = [] {
        const auto path = std::filesystem::temp_directory_path() / (L"mt-helpers-" + std::to_wstring(GetCurrentProcessId()));
        SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", path.c_str());
        helpers::coreLink() = [](bool) { return true; };
        return path;
    }();
    return folder;
}

struct Cleanup {
    Cleanup() { place(); }
    ~Cleanup() {
        std::error_code ignored;
        std::filesystem::remove_all(place(), ignored);
    }
} cleanup;

}

void clean() {
    std::filesystem::remove_all(place());
    std::filesystem::create_directories(place());
}

}
