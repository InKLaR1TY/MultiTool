#include "undo.h"
#include "shared/strings.h"

#include <algorithm>

namespace mt {
namespace {

using namespace platform;

constexpr std::size_t undoTextLimit = 16384;
constexpr ULONGLONG undoTime = 1400;

struct UndoRecord {
    volatile LONG available;
    ULONGLONG expires;
    HKL layout;
    int caret;
    unsigned left;
    std::size_t idSize, beforeSize, afterSize;
    std::array<int, 64> element;
    std::array<char, undoTextLimit> before, after;
};

struct Unmap {
    void operator()(UndoRecord* view) const { UnmapViewOfFile(view); }
};

using Mapping = std::unique_ptr<UndoRecord, Unmap>;

std::wstring mappingName(FocusTarget target) {
    return L"Local\\MultiTool.LayoutUndo.v1." + std::to_wstring(target.process) + L"." +
        std::to_wstring(target.thread) + L"." + std::to_wstring(reinterpret_cast<UINT_PTR>(target.focus));
}

Mapping mapUndo(HANDLE handle, DWORD access) {
    return Mapping(static_cast<UndoRecord*>(MapViewOfFile(handle, access, 0, 0, sizeof(UndoRecord))));
}

bool sameWindow(FocusTarget target) {
    DWORD process = 0;
    return GetWindowThreadProcessId(target.focus, &process) == target.thread && process == target.process &&
        GetAncestor(target.focus, GA_ROOT) == target.window;
}

}

void waitForLayoutUndo(const ReplaceOutcome& outcome) {
    if (!outcome.undoLease) return;
    const auto view = mapUndo(outcome.undoLease.get(), FILE_MAP_READ);
    if (!view) return;
    while (view->available == 1 && GetTickCount64() < view->expires) Sleep(20);
}

namespace platform {

WinHandle recordLayoutUndo(FocusTarget target, const LayoutUndo& entry) {
    if (entry.before.empty() || entry.after.empty() || entry.before.size() > undoTextLimit ||
        entry.after.size() > undoTextLimit || entry.element.size() > 64 || !entry.left || entry.left > 4096) return {};
    const auto name = mappingName(target);
    WinHandle handle(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(UndoRecord),
        name.c_str()));
    if (!handle) return {};
    const auto view = mapUndo(handle.get(), FILE_MAP_WRITE);
    if (!view) return {};
    InterlockedExchange(&view->available, 0);
    view->expires = GetTickCount64() + undoTime;
    view->layout = entry.layout;
    view->caret = entry.caret;
    view->left = entry.left;
    view->idSize = entry.element.size();
    view->beforeSize = entry.before.size();
    view->afterSize = entry.after.size();
    std::ranges::copy(entry.element, view->element.begin());
    std::ranges::copy(entry.before, view->before.begin());
    std::ranges::copy(entry.after, view->after.begin());
    InterlockedExchange(&view->available, 1);
    return handle;
}

std::optional<LayoutUndo> takeLayoutUndo(FocusTarget target) {
    const auto name = mappingName(target);
    const WinHandle handle(OpenFileMappingW(FILE_MAP_WRITE, FALSE, name.c_str()));
    const auto view = mapUndo(handle.get(), FILE_MAP_WRITE);
    if (!view || InterlockedCompareExchange(&view->available, 2, 1) != 1 ||
        GetTickCount64() >= view->expires || view->idSize > view->element.size() ||
        view->beforeSize > view->before.size() || view->afterSize > view->after.size() ||
        !view->left || view->left > 4096) return {};
    return LayoutUndo{
        std::string(view->before.data(), view->beforeSize),
        std::string(view->after.data(), view->afterSize),
        std::vector<int>(view->element.data(), view->element.data() + view->idSize),
        view->caret, view->left, view->layout
    };
}

void requestLayout(FocusTarget target, HKL layout) {
    if (layout && sameWindow(target)) {
        PostMessageW(target.focus, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(layout));
    }
}

HKL layoutForText(std::wstring_view text, HKL current) {
    unsigned latin = 0, cyrillic = 0;
    for (const auto character : text) {
        if ((character >= L'А' && character <= L'я') || character == L'Ё' || character == L'ё') ++cyrillic;
        if ((character >= L'a' && character <= L'z') || (character >= L'A' && character <= L'Z')) ++latin;
    }
    if (!latin && !cyrillic) return nullptr;
    const auto primary = cyrillic > latin ? LANG_RUSSIAN : LANG_ENGLISH;
    for (const auto layout : {current, GetKeyboardLayout(0)}) {
        if (PRIMARYLANGID(LOWORD(reinterpret_cast<UINT_PTR>(layout))) == primary) return layout;
    }
    const int count = GetKeyboardLayoutList(0, nullptr);
    if (count <= 0) return nullptr;
    std::vector<HKL> layouts(static_cast<std::size_t>(count));
    const auto end = layouts.begin() + GetKeyboardLayoutList(count, layouts.data());
    const auto found = std::find_if(layouts.begin(), end, [=](HKL layout) {
        return PRIMARYLANGID(LOWORD(reinterpret_cast<UINT_PTR>(layout))) == primary;
    });
    return found == end ? nullptr : *found;
}

}
}
