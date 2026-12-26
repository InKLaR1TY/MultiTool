#pragma once

#include "common.h"

namespace mt::files {

std::vector<std::string> refusalsOf(const std::wstring& path);
std::optional<std::string> neverDelete(const std::wstring& path);
DWORD deletable(const std::wstring& path);
bool busy(const std::wstring& path);
std::function<bool(const std::wstring&)>& recycleBinFor();

}
