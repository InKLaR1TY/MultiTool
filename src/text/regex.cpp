#include "transforms.h"
#include "shared/strings.h"

#include <windows.h>
#include <icu.h>

#include <chrono>
#include <memory>

namespace mt::text_detail {
namespace {

using Clock = std::chrono::steady_clock;

struct Engine {
    HMODULE module = LoadLibraryExW(L"icu.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    decltype(&uregex_open) open = load<decltype(&uregex_open)>("uregex_open");
    decltype(&uregex_close) close = load<decltype(&uregex_close)>("uregex_close");
    decltype(&uregex_setText) setText = load<decltype(&uregex_setText)>("uregex_setText");
    decltype(&uregex_findNext) findNext = load<decltype(&uregex_findNext)>("uregex_findNext");
    decltype(&uregex_start) start = load<decltype(&uregex_start)>("uregex_start");
    decltype(&uregex_end) end = load<decltype(&uregex_end)>("uregex_end");
    decltype(&uregex_setMatchCallback) onMatch = load<decltype(&uregex_setMatchCallback)>("uregex_setMatchCallback");
    decltype(&uregex_setFindProgressCallback) onProgress =
        load<decltype(&uregex_setFindProgressCallback)>("uregex_setFindProgressCallback");

    bool ready() const {
        return open && close && setText && findNext && start && end && onMatch && onProgress;
    }

private:
    template<class Function>
    Function load(const char* name) const {
        return module ? reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(module, name))) : nullptr;
    }
};

std::wstring adapted(std::wstring_view pattern) {
    std::wstring result;
    bool set = false;
    for (std::size_t index = 0; index < pattern.size(); ++index) {
        const auto ch = pattern[index];
        const auto next = index + 1 < pattern.size() ? pattern[index + 1] : L'\0';
        if (ch == L'\\') {
            result += ch;
            if (next) result += pattern[++index];
            continue;
        }
        if (set && ((ch == L'[' && next != L':') || ch == L'&')) result += L'\\';
        else if (set && ch == L'[') {
            const auto end = pattern.find(L":]", index + 2);
            if (end != pattern.npos) {
                result += pattern.substr(index, end + 2 - index);
                index = end + 1;
                continue;
            }
        }
        if (!set && ch == L'[') set = true;
        else if (set && ch == L']') set = false;
        result += ch;
    }
    return result;
}

UBool U_CALLCONV withinMatchTime(const void* deadline, int32_t) {
    return Clock::now() < *static_cast<const Clock::time_point*>(deadline);
}

UBool U_CALLCONV withinSearchTime(const void* deadline, int64_t) {
    return Clock::now() < *static_cast<const Clock::time_point*>(deadline);
}

}

ActionResult findMatches(std::wstring_view input, std::wstring_view pattern) {
    const auto deadline = Clock::now() + std::chrono::milliseconds(900);
    static const Engine engine;
    if (!engine.ready()) return failure("error.text.regex_engine");
    const auto source = adapted(pattern);
    const auto text = [](std::wstring_view value) { return reinterpret_cast<const UChar*>(value.data()); };
    auto status = U_ZERO_ERROR;
    const std::unique_ptr<URegularExpression, decltype(engine.close)> expression(
        engine.open(text(source), static_cast<int32_t>(source.size()), UREGEX_MULTILINE, nullptr, &status), engine.close);
    if (U_FAILURE(status)) return failure("error.text.regex");
    engine.setText(expression.get(), text(input), static_cast<int32_t>(input.size()), &status);
    engine.onMatch(expression.get(), withinMatchTime, &deadline, &status);
    engine.onProgress(expression.get(), withinSearchTime, &deadline, &status);
    std::wstring result;
    bool first = true;
    while (U_SUCCESS(status) && engine.findNext(expression.get(), &status)) {
        const auto start = engine.start(expression.get(), 0, &status);
        const auto end = engine.end(expression.get(), 0, &status);
        if (U_FAILURE(status)) break;
        if (Clock::now() >= deadline) return failure("error.text.regex_limit");
        if (!first) result += L"\r\n";
        first = false;
        if (start == end) result += L"\"\"";
        else result += input.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start));
    }
    if (U_FAILURE(status)) return failure("error.text.regex_limit");
    const auto encoded = wideToUtf8(result);
    return encoded ? success(*encoded) : failure("error.text.encoding");
}

}
