#pragma once

#include "common.h"

namespace mt::system {

struct VariableChange {
    std::wstring name;
    Json before, value;
    DWORD kind = 0;
};

VariableChange checkedChange(const Json& input, bool machine);
Json readJournal(const std::filesystem::path& file);
void writeJournal(const std::filesystem::path& file, const Json& entries);
void remember(const std::filesystem::path& file, Json entry);
bool forgetLast(const std::filesystem::path& file);
std::string folderState(const std::wstring& path);

}
