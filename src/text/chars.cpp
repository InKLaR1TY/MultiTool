#include "detail.h"

#include <windows.h>

namespace mt::text_detail {
namespace {

constexpr bool basicCyrillic(wchar_t ch) { return ch >= 0x400 && ch <= 0x45f; }

wchar_t mapped(wchar_t ch, DWORD flags) {
    if (ch < 0x80 || surrogate(ch)) return ch;
    wchar_t result = ch;
    return LCMapStringEx(LOCALE_NAME_INVARIANT, flags, &ch, 1, &result, 1, nullptr, nullptr, 0) == 1 ? result : ch;
}

WORD type(wchar_t ch, DWORD kind) {
    WORD result = 0;
    return GetStringTypeW(kind, &ch, 1, &result) ? result : WORD{};
}

}

wchar_t lower(wchar_t ch) {
    if ((ch >= L'A' && ch <= L'Z') || (ch >= L'А' && ch <= L'Я')) return static_cast<wchar_t>(ch + 32);
    if (ch >= 0x400 && ch <= 0x40f) return static_cast<wchar_t>(ch + 80);
    return ch < 0x80 || basicCyrillic(ch) ? ch : mapped(ch, LCMAP_LOWERCASE);
}

wchar_t upper(wchar_t ch) {
    if ((ch >= L'a' && ch <= L'z') || (ch >= L'а' && ch <= L'я')) return static_cast<wchar_t>(ch - 32);
    if (ch >= 0x450 && ch <= 0x45f) return static_cast<wchar_t>(ch - 80);
    return ch < 0x80 || basicCyrillic(ch) ? ch : mapped(ch, LCMAP_UPPERCASE);
}

bool letter(wchar_t ch) {
    if (latin(ch) || basicCyrillic(ch)) return true;
    return ch >= 0x80 && !surrogate(ch) && (type(ch, CT_CTYPE1) & C1_ALPHA) && !mark(ch);
}

bool mark(wchar_t ch) {
    if ((ch >= 0x300 && ch <= 0x36f) || (ch >= 0x483 && ch <= 0x487)) return true;
    return ch >= 0x591 && !surrogate(ch) && !(ch >= 0x2000 && ch <= 0x2fff) &&
        (type(ch, CT_CTYPE3) & (C3_NONSPACING | C3_VOWELMARK));
}

std::wstring lowered(std::wstring_view input) {
    std::wstring result(input);
    for (auto& ch : result) ch = lower(ch);
    return result;
}

}
