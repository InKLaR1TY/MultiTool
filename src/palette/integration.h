#pragma once

#include "shared/actions.h"

#include <chrono>
#include <memory>
#include <mutex>

namespace mt::palette {

struct TextOutcome {
    bool ok = false;
    std::string text, errorKey;
};

using TextTransform = std::function<std::optional<std::string>(std::string)>;

enum class ReplaceMode { Selection, LayoutFix, Insert };

class PlatformSession {
public:
    PlatformSession(HWND window, POINT cursor, Json excluded);
    ~PlatformSession();

    ActionContext read(std::chrono::milliseconds budget) const;
    bool hasTarget() const;
    std::wstring process() const;
    std::string contextError() const;
    void restoreFocus() const;
    TextOutcome replace(const TextTransform& transform, ReplaceMode mode);
    void finish();

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
