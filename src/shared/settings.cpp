#include "settings.h"
#include "paths.h"
#include "strings.h"
#include "win_error.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace mt {
namespace {

constexpr std::size_t maxCorruptCopies = 3;
constexpr std::wstring_view settingsName = L"settings.json";

std::filesystem::path sibling(std::wstring_view name, std::wstring_view suffix) {
    return dataDir() / (std::wstring(name) + std::wstring(suffix));
}

std::optional<Json> parseObject(std::string_view bytes, std::string& error) {
    if (bytes.starts_with("\xEF\xBB\xBF")) bytes.remove_prefix(3);
    auto json = parseJson(bytes, &error);
    if (json && !json->isObject()) {
        error = "json.expected_object";
        return std::nullopt;
    }
    return json;
}

std::optional<Json> loadObject(const std::filesystem::path& path, std::string& error, FileReadStatus* status = nullptr) {
    const auto bytes = readFile(path, &error, status);
    return bytes ? parseObject(*bytes, error) : std::nullopt;
}

std::string fingerprint(const std::optional<std::string>& bytes, FileReadStatus status) {
    if (!bytes) return status == FileReadStatus::Missing ? "missing" : "unreadable";
    std::uint64_t hash = 0xCBF29CE484222325;
    for (const unsigned char byte : *bytes) hash = (hash ^ byte) * 0x100000001B3;
    char text[17]{};
    const auto end = std::to_chars(text, text + 16, hash, 16).ptr;
    return std::string(text, end) + "-" + std::to_string(bytes->size());
}

bool sameKind(const Json& a, const Json& b) {
    return (a.isObject() && b.isObject()) || (a.isArray() && b.isArray()) || (a.isString() && b.isString()) ||
        (a.isBool() && b.isBool()) || (a.isNumber() && b.isNumber());
}

bool mergeDefaults(Json& data, const Json& defaults) {
    bool sound = true;
    for (const auto& [key, value] : defaults.asObject()) {
        const auto existing = data.find(key);
        if (!existing) data[key] = value;
        else if (!sameKind(*existing, value)) {
            *existing = value;
            sound = false;
        } else if (value.isObject()) sound = mergeDefaults(*existing, value) && sound;
    }
    return sound;
}

void keepOwnHotkeys(Json& data, const Json& defaults) {
    auto* own = data.find("hotkeys");
    if (!own || !own->isObject()) return;
    const auto before = own->asObject();
    for (const auto& [action, key] : defaults["hotkeys"].asObject()) {
        if (own->find(action) || key.asString().empty()) continue;
        const auto same = std::ranges::any_of(before, [&](const auto& entry) { return asciiLower(entry.second.asString()) == asciiLower(key.asString()); });
        if (same) (*own)[action] = "";
    }
}

bool keepCorrupt(std::wstring_view name, std::string* error) {
    SYSTEMTIME time{};
    GetLocalTime(&time);
    wchar_t stamp[32]{};
    swprintf_s(stamp, L"%04u%02u%02u-%02u%02u%02u-%03u", time.wYear, time.wMonth, time.wDay,
        time.wHour, time.wMinute, time.wSecond, time.wMilliseconds);
    const auto prefix = std::wstring(name) + L".corrupt-";
    const auto directory = dataDir();
    if (!CopyFileW((directory / name).c_str(), (directory / (prefix + stamp)).c_str(), FALSE)) {
        reportWinError(error, "file.keep_corrupt");
        return false;
    }
    std::vector<std::filesystem::path> copies;
    std::error_code ignored;
    for (const auto& entry : std::filesystem::directory_iterator(directory, ignored)) {
        if (entry.path().filename().native().starts_with(prefix)) copies.push_back(entry.path());
    }
    std::ranges::sort(copies);
    for (std::size_t i = 0; i + maxCorruptCopies < copies.size(); ++i) std::filesystem::remove(copies[i], ignored);
    return true;
}

void migrateTheme(Json& settings) {
    auto* theme = settings.find("theme");
    if (!theme || !theme->isObject()) return;

    for (const auto key : {"background", "surface", "text"}) {
        const auto* legacy = theme->find(key);
        if (!legacy) continue;
        auto value = *legacy;
        auto& dark = (*theme)["dark"];
        if (!dark.isObject()) dark = Json::Object{};
        if (!dark.find(key)) dark[key] = std::move(value);
    }
    std::erase_if(theme->asObject(), [](const auto& entry) {
        const auto& key = entry.first;
        return key == "background" || key == "surface" || key == "text" ||
            key == "surfaceHover" || key == "accentText" || key == "textMuted" ||
            key == "border" || key == "danger";
    });
}

uint32_t color(const Json& value, uint32_t fallback) {
    const auto& text = value.asString();
    if (text.size() != 7 || text.front() != '#') return fallback;
    uint32_t result = 0;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data() + 1, end, result, 16);
    return parsed.ec == std::errc{} && parsed.ptr == end ? result : fallback;
}

float metric(const Json& value, float fallback, double min, double max) {
    const double number = value.asDouble(fallback);
    return std::isfinite(number) && number >= min && number <= max ? static_cast<float>(number) : fallback;
}

bool systemUsesLightMode() {
    DWORD light = 0;
    DWORD size = sizeof(light);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size) == ERROR_SUCCESS && light != 0;
}

uint32_t mix(uint32_t from, uint32_t to, uint32_t percent) {
    uint32_t result = 0;
    for (const int shift : {16, 8, 0}) {
        const auto a = (from >> shift) & 0xFF;
        const auto b = (to >> shift) & 0xFF;
        result |= ((a * (100 - percent) + b * percent + 50) / 100) << shift;
    }
    return result;
}

double luminance(uint32_t rgb) {
    const auto linear = [rgb](int shift) {
        const double channel = ((rgb >> shift) & 0xFF) / 255.0;
        return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(16) + 0.7152 * linear(8) + 0.0722 * linear(0);
}

double contrast(uint32_t a, uint32_t b) {
    const double first = luminance(a) + 0.05;
    const double second = luminance(b) + 0.05;
    return std::max(first, second) / std::min(first, second);
}

}

Document loadDocument(std::wstring_view name, const JsonCheck& usable) {
    Document result;
    FileReadStatus status{};
    const auto bytes = readFile(dataDir() / name, &result.error, &status);
    result.revision = fingerprint(bytes, status);
    result.missing = status == FileReadStatus::Missing;
    const auto accept = [&](std::optional<Json> value, std::string& error) {
        if (value && usable && !usable(*value)) {
            error = "json.unusable";
            value.reset();
        }
        return value;
    };
    if (bytes) result.value = accept(parseObject(*bytes, result.error), result.error);
    if (result.value) return result;

    std::string backupError;
    FileReadStatus backupStatus{};
    result.value = accept(loadObject(sibling(name, L".bak"), backupError, &backupStatus), backupError);
    result.recovered = result.value.has_value();
    if (result.missing && backupStatus == FileReadStatus::Missing) {
        result.error.clear();
        return result;
    }
    const auto file = wideToUtf8(name).value_or("");
    result.error = file + ": " + result.error;
    if (!result.value) result.error += "; " + file + ".bak: " + backupError;
    return result;
}

std::string documentRevision(std::wstring_view name) {
    FileReadStatus status{};
    const auto bytes = readFile(dataDir() / name, nullptr, &status);
    return fingerprint(bytes, status);
}

DocumentLock::DocumentLock(std::wstring_view name) : name_(name) {
    std::error_code failure;
    std::filesystem::create_directories(dataDir(), failure);
    if (failure) {
        error_ = "file.create_directory (" + std::to_string(failure.value()) + ")";
        return;
    }
    const auto path = dataDir() / std::filesystem::path(name_).replace_extension(L".lock");
    file_.reset(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    OVERLAPPED range{};
    if (!file_ || !LockFileEx(file_.get(), LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &range)) {
        reportWinError(&error_, "file.lock");
        file_.reset();
    }
}

bool DocumentLock::write(const Json& value, std::string* error, const JsonCheck& usable) const {
    if (error) *error = error_;
    if (!file_) return false;
    const auto contents = dumpJson(value, 2) + '\n';
    if (contents.size() > documentLimit) {
        reportWinError(error, "file.size", ERROR_FILE_TOO_LARGE);
        return false;
    }
    const auto primary = dataDir() / name_;
    std::string readError;
    FileReadStatus status{};
    const auto previous = readFile(primary, &readError, &status);
    if (!previous && status == FileReadStatus::Failed) {
        if (error) *error = readError;
        return false;
    }
    if (previous) {
        const auto parsed = parseObject(*previous, readError);
        const bool kept = parsed && (!usable || usable(*parsed)) ?
            writeFileAtomic(sibling(name_, L".bak"), *previous, error) : keepCorrupt(name_, error);
        if (!kept) return false;
    } else if (status == FileReadStatus::TooLarge && !keepCorrupt(name_, error)) {
        return false;
    }
    return writeFileAtomic(primary, contents, error);
}

bool isLocalPath(std::wstring_view path) {
    if (path.size() < 3 || path[1] != L':' || (path[2] != L'\\' && path[2] != L'/') ||
        !((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) ||
        path.find(L'\0') != std::wstring_view::npos) return false;
    const std::wstring device(path.substr(0, 2));
    wchar_t target[1024]{};
    if (!QueryDosDeviceW(device.c_str(), target, static_cast<DWORD>(std::size(target)))) return false;
    const std::wstring_view mapped(target);
    if (mapped.starts_with(L"\\??\\") && !(mapped.size() > 5 && mapped[5] == L':')) return false;
    const auto type = GetDriveTypeW((device + L'\\').c_str());
    return type == DRIVE_FIXED || type == DRIVE_REMOVABLE;
}

bool isEnginePath(std::wstring_view path) {
    const auto name = path.substr(path.find_last_of(L"\\/") + 1);
    return equalsIgnoreCase(std::wstring(name), L"ffmpeg.exe") && isLocalPath(path);
}

Settings Settings::load() {
    Settings settings;
    try {
        std::string defaultsError;
        const auto defaults = loadObject(assetsDir() / L"defaults" / settingsName, defaultsError);
        if (!defaults) {
            settings.loadErrorKey = "error.settings.defaults";
            settings.loadErrorDetail = defaultsError;
        }
        settings.root = defaults.value_or(Json::Object{});

        auto user = loadDocument(settingsName);
        settings.revision = user.revision;
        if (settings.loadErrorKey.empty() && !user.error.empty()) {
            settings.loadErrorKey = user.value ? "error.settings.recovered" : "error.settings.unreadable";
            settings.loadErrorDetail = user.error;
        }
        if (user.value) {
            migrateTheme(*user.value);
            keepOwnHotkeys(*user.value, settings.root);
            settings.replacedValues = !mergeDefaults(*user.value, settings.root);
            settings.root = std::move(*user.value);
        }
    } catch (const std::runtime_error& failure) {
        settings.loadErrorKey = "error.settings.unreadable";
        settings.loadErrorDetail = failure.what();
    }
    return settings;
}

bool Settings::save(std::string* error) const {
    if (error) error->clear();
    if (!root.isObject()) {
        if (error) *error = "json.expected_object";
        return false;
    }
    try {
        auto persisted = root;
        migrateTheme(persisted);
        return DocumentLock(settingsName).write(persisted, error);
    } catch (const std::exception& failure) {
        if (error) *error = failure.what();
        return false;
    }
}

bool Settings::update(const JsonChange& change, std::string* error) {
    if (error) error->clear();
    try {
        const DocumentLock lock(settingsName);
        auto next = load();
        change(next.root);
        migrateTheme(next.root);
        if (!lock.write(next.root, error)) return false;
        next.loadErrorKey.clear();
        next.loadErrorDetail.clear();
        next.replacedValues = false;
        next.replacedRevision = std::exchange(next.revision, documentRevision(settingsName));
        *this = std::move(next);
        return true;
    } catch (const std::exception& failure) {
        if (error) *error = failure.what();
        return false;
    }
}

Theme Settings::theme() const {
    const auto& config = root["theme"];
    const auto& mode = config["mode"].asString();
    const bool light = mode == "purple-light" || (mode == "system" && systemUsesLightMode());
    const auto& overrides = config[light ? "light" : "dark"];
    constexpr uint32_t white = 0xFFFFFF;
    constexpr uint32_t darkBackground = 0x15121C;
    const auto accent = color(config["accent"], 0x7C4DFF);

    Theme result{};
    result.background = color(overrides["background"], light ? 0xF5F3F9 : darkBackground);
    result.surface = color(overrides["surface"], light ? white : 0x1F1A2B);
    result.text = color(overrides["text"], light ? 0x1C1724 : 0xECE8F5);
    result.surfaceHover = mix(result.surface, accent, light ? 10 : 16);
    result.surfaceSelected = mix(result.surface, accent, light ? 18 : 28);
    result.field = light ? result.surface : result.background;
    result.border = mix(result.surface, result.text, 14);

    for (uint32_t amount = 40; amount <= 100; ++amount) {
        result.borderControl = mix(result.surface, result.text, amount);
        if (contrast(result.borderControl, result.surface) >= 3.0 &&
            contrast(result.borderControl, result.field) >= 3.0) break;
    }
    const std::array backgrounds{result.background, result.surface, result.surfaceHover, result.surfaceSelected};
    const auto readable = [&](uint32_t foreground) {
        return std::ranges::all_of(backgrounds, [&](uint32_t background) {
            return contrast(foreground, background) >= 4.5;
        });
    };
    for (int amount = 50; amount >= 0; --amount) {
        result.textMuted = mix(result.text, result.surface, static_cast<uint32_t>(amount));
        if (readable(result.textMuted)) break;
    }
    result.textDisabled = mix(result.text, result.surface, 62);

    result.accentFill = accent;
    if (contrast(white, accent) < 4.5 && contrast(darkBackground, accent) < 4.5) {
        for (uint32_t amount = 2; amount <= 100; amount += 2) {
            result.accentFill = mix(accent, 0x000000, amount);
            if (contrast(white, result.accentFill) >= 4.5) break;
        }
    }
    result.onAccent = contrast(white, result.accentFill) >= 4.5 ? white : darkBackground;
    const uint32_t accentShade = result.onAccent == white ? 0x000000 : white;
    result.accentFillHover = mix(result.accentFill, accentShade, 10);
    result.accentFillPressed = mix(result.accentFill, accentShade, 20);
    for (uint32_t amount = 0; amount <= 100; amount += 2) {
        result.accentFg = mix(accent, light ? result.text : white, amount);
        if (readable(result.accentFg)) break;
    }
    result.accent = result.accentFill;
    result.accentText = result.onAccent;
    result.danger = light ? 0xB42030 : 0xFF7A85;
    result.dangerFill = 0xC93545;
    result.success = light ? 0x1D7A4C : 0x5CD49A;
    result.warning = light ? 0x8A5800 : 0xF0B64E;
    result.radius = metric(config["radius"], 10.0F, 0.0, 16.0);
    result.fontSize = metric(config["fontSize"], 14.0F, 12.0, 16.0);
    result.density = metric(config["density"], 1.0F, 0.85, 1.15);
    result.animations = config["animations"].asBool(true);
    return result;
}

}
