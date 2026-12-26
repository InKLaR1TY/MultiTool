#pragma once

#include "json.h"
#include "win_handle.h"

#include <functional>

namespace mt {

inline constexpr std::size_t documentLimit = 16 * 1024 * 1024;
using JsonChange = std::function<void(Json&)>;
using JsonCheck = std::function<bool(const Json&)>;

struct Document {
    std::optional<Json> value;
    bool missing = false;
    bool recovered = false;
    std::string error;
    std::string revision;
};

Document loadDocument(std::wstring_view name, const JsonCheck& usable = {});
std::string documentRevision(std::wstring_view name);

class DocumentLock {
public:
    explicit DocumentLock(std::wstring_view name);
    bool write(const Json& value, std::string* error, const JsonCheck& usable = {}) const;

private:
    std::wstring name_;
    WinHandle file_;
    std::string error_;
};

bool isLocalPath(std::wstring_view path);
bool isEnginePath(std::wstring_view path);

struct Theme {
    uint32_t background, surface, surfaceHover, accent, accentText, text, textMuted, border, danger;
    float radius, fontSize, density;
    bool animations;
    uint32_t surfaceSelected, field, borderControl, textDisabled;
    uint32_t accentFill, accentFillHover, accentFillPressed, onAccent, accentFg;
    uint32_t dangerFill, success, warning;
};

class Settings {
public:
    static Settings load();
    bool save(std::string* error) const;
    bool update(const JsonChange& change, std::string* error);
    Json root;
    Theme theme() const;

    std::string loadErrorKey;
    std::string loadErrorDetail;
    bool replacedValues = false;
    std::string revision;
    std::string replacedRevision;
};

}
