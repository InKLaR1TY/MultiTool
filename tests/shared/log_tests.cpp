#include "log.h"
#include "paths.h"
#include "test.h"

#include <windows.h>

#include <algorithm>

using namespace mt;

MT_TEST(log_lines_have_time_and_the_file_is_rotated) {
    const auto directory = executableDir() / (L"test-log-" + std::to_wstring(GetCurrentProcessId()));
    MT_CHECK(SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", directory.c_str()));
    const auto file = directory / L"logs" / L"multitool.log";
    const auto older = directory / L"logs" / L"multitool.1.log";
    const bool written = logEvent("core.test", 5);
    const auto line = readFile(file).value_or("");
    writeFileAtomic(older, "oldest");
    const std::string filler(1024 * 1024 - 10, 'x');
    writeFileAtomic(file, filler);
    const bool rotated = logEvent("core.next", 6);
    const auto current = readFile(file).value_or("");
    const auto kept = readFile(older).value_or("");
    const auto files = std::distance(std::filesystem::directory_iterator(directory / L"logs"), {});
    SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", nullptr);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    MT_CHECK(written && rotated);
    MT_EQ(line.size(), std::string_view("2026-12-24 18:00:00.000 core.test 5\n").size());
    MT_CHECK(line.starts_with("20") && line[10] == ' ' && line[19] == '.' && line.ends_with(" core.test 5\n"));
    MT_CHECK(current.ends_with(" core.next 6\n") && current.size() < 64);
    MT_EQ(kept, filler);
    MT_EQ(files, 2);
}
