#include "integration.h"

#include "platform/platform.h"

#include <filesystem>
#include <thread>

namespace mt::palette {
namespace {

std::wstring processName(HWND window) {
    if (!window) return {};
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    const WinHandle handle(process ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process) : nullptr);
    std::wstring path(32768, L'\0');
    auto size = static_cast<DWORD>(path.size());
    if (!handle || !QueryFullProcessImageNameW(handle.get(), 0, path.data(), &size)) return {};
    path.resize(size);
    return std::filesystem::path(path).filename().native();
}

}

struct PlatformSession::State {
    HWND window;
    POINT cursor;
    Json excluded;
    FocusTarget focus;
    ReplaceOutcome outcome;
    std::string contextError;
    std::mutex contextMutex, replaceMutex;
};

PlatformSession::PlatformSession(HWND window, POINT cursor, Json excluded)
    : state_(new State{window, cursor, std::move(excluded), captureFocusTarget(window), {}, {}, {}, {}}) {}

PlatformSession::~PlatformSession() = default;

ActionContext PlatformSession::read(std::chrono::milliseconds budget) const {
    if (!state_->window || isExcludedProcess(process(), state_->excluded)) {
        return {ContextKind::None, {}, {}, state_->window};
    }
    std::string errorKey;
    auto context = readContext(state_->window, state_->cursor, budget, &errorKey);
    const std::lock_guard lock(state_->contextMutex);
    state_->contextError = std::move(errorKey);
    return context;
}

bool PlatformSession::hasTarget() const { return static_cast<bool>(state_->focus); }
std::wstring PlatformSession::process() const { return processName(state_->window); }

std::string PlatformSession::contextError() const {
    const std::lock_guard lock(state_->contextMutex);
    return state_->contextError;
}

void PlatformSession::restoreFocus() const {
    if (state_->focus) SetForegroundWindow(state_->focus.window);
}

TextOutcome PlatformSession::replace(const TextTransform& transform, ReplaceMode mode) {
    const std::lock_guard lock(state_->replaceMutex);
    using namespace std::chrono_literals;
    const auto deadline = std::chrono::steady_clock::now() + 400ms;
    while (state_->focus && std::chrono::steady_clock::now() < deadline &&
        (GetForegroundWindow() != state_->focus.window || captureFocusTarget(state_->window) != state_->focus)) {
        std::this_thread::sleep_for(5ms);
    }
    ReplaceOptions options;
    options.expectedFocus = state_->focus;
    options.layoutFix = mode == ReplaceMode::LayoutFix;
    options.insert = mode == ReplaceMode::Insert;
    options.excludedProcesses = state_->excluded;
    state_->outcome = replaceSelection(state_->window, transform, std::move(options));
    return {state_->outcome.ok, state_->outcome.text, state_->outcome.errorKey};
}

void PlatformSession::finish() {
    const std::lock_guard lock(state_->replaceMutex);
    waitForLayoutUndo(state_->outcome);
    waitForCleanup(state_->outcome);
}

}
