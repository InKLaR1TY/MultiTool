#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace mt {

std::filesystem::path executableDir();
std::filesystem::path assetsDir();
void useAssets(std::filesystem::path folder);
bool isPortable();
std::optional<std::filesystem::path> savedHome();
bool saveHome(const std::filesystem::path& home);
bool announceHome(const std::filesystem::path& home);
void forgetAnnouncedHome();
std::filesystem::path defaultHome();
std::filesystem::path homeDir();
std::filesystem::path mediaDir(bool video);
std::filesystem::path legacyDataDir(bool local);
std::filesystem::path dataDir();
std::filesystem::path localDataDir();
bool ownDataPlace();
std::wstring dataMark();
enum class FileReadStatus { Ok, Missing, TooLarge, Failed };
std::optional<std::string> readFile(const std::filesystem::path&, std::string* error = nullptr, FileReadStatus* status = nullptr);
bool writeFileAtomic(const std::filesystem::path&, std::string_view, std::string* error = nullptr);

}
