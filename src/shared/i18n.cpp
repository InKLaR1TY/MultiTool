#include "i18n.h"
#include "json.h"
#include "paths.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <windows.h>

namespace mt {

std::optional<Json> loadCatalog(const std::filesystem::path& directory, std::string_view language,
    std::string* error) {
    if (error) error->clear();
    const auto fail = [error](std::string detail) -> std::optional<Json> {
        if (error) *error = std::move(detail);
        return std::nullopt;
    };
    if (language != "ru" && language != "en") return fail("i18n.unsupported_language");
    try {
        const std::wstring base = language == "en" ? L"en.json" : L"ru.json";
        const auto suffix = L"." + base;
        std::vector<std::filesystem::path> files{directory / base};
        for (const auto& entry : std::filesystem::directory_iterator(directory)) {
            const auto filename = entry.path().filename().native();
            if (filename.size() > suffix.size() && filename.ends_with(suffix) && entry.is_regular_file()) {
                files.push_back(entry.path());
            }
        }
        std::sort(files.begin() + 1, files.end());

        Json titles = Json::Object{};
        for (const auto& file : files) {
            std::string detail;
            const auto source = readFile(file, &detail);
            if (!source) return fail(std::move(detail));
            std::string_view bytes = *source;
            if (bytes.starts_with("\xEF\xBB\xBF")) bytes.remove_prefix(3);
            const auto parsed = parseJson(bytes, &detail);
            if (!parsed) return fail(std::move(detail));
            if (!parsed->isObject()) return fail("i18n.expected_object");
            for (const auto& [key, value] : parsed->asObject()) {
                if (!value.isString() || value.asString().empty()) return fail("i18n.invalid_title: " + key);
                if (titles.find(key)) return fail("i18n.duplicate_key: " + key);
                titles[key] = value;
            }
        }
        return titles;
    } catch (const std::runtime_error& failure) {
        return fail(failure.what());
    }
}

namespace {

struct Catalog {
    Json titles;
    std::string error;

    explicit Catalog(std::string_view language) {
        try {
            if (auto loaded = loadCatalog(assetsDir() / L"i18n", language, &error)) {
                titles = std::move(*loaded);
            }
        } catch (const std::runtime_error& failure) {
            error = failure.what();
        }
    }
};

const Catalog& catalog(bool english) {
    if (english) {
        static const Catalog en("en");
        return en;
    }
    static const Catalog ru("ru");
    return ru;
}

std::atomic<bool> useEnglish = false;

}

std::string systemLanguage() { return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN ? "ru" : "en"; }

std::string uiLanguage(std::string_view setting) { return setting == "system" ? systemLanguage() : std::string(setting); }

bool setLanguage(std::string_view setting, std::string* error) {
    if (error) error->clear();
    const auto language = uiLanguage(setting);
    if (language != "ru" && language != "en") {
        if (error) *error = "i18n.unsupported_language";
        return false;
    }
    const bool english = language == "en";
    const auto& selected = catalog(english);
    if (!selected.error.empty()) {
        if (error) *error = selected.error;
        return false;
    }
    useEnglish = english;
    return true;
}

namespace {

std::mutex titlesMutex;
std::map<std::string, std::string, std::less<>> ownTitles;

}

void setTitle(std::string_view key, std::string_view title) {
    const std::lock_guard lock(titlesMutex);
    if (title.empty()) {
        if (const auto found = ownTitles.find(key); found != ownTitles.end()) ownTitles.erase(found);
    } else ownTitles.insert_or_assign(std::string(key), std::string(title));
}

std::string tr(std::string_view key) {
    return tr(key, useEnglish.load() ? "en" : "ru");
}

std::string tr(std::string_view key, std::string_view language) {
    const bool english = uiLanguage(language) == "en";
    const auto title = catalog(english).titles.find(key);
    if (title) return title->asString();
    if (!english) {
        const auto fallback = catalog(true).titles.find(key);
        if (fallback) return fallback->asString();
    }
    const std::lock_guard lock(titlesMutex);
    const auto own = ownTitles.find(key);
    return own == ownTitles.end() ? std::string(key) : own->second;
}

}
