#pragma once

#include "detail.h"

namespace mt::text_detail {

enum class LetterCase { Upper, Lower, Title, Sentence, Invert };
enum class LineOperation { Sort, Unique, Reverse, Number };

std::wstring changeCase(std::wstring_view input, LetterCase mode);
std::wstring identifier(std::wstring_view input, wchar_t separator);
std::wstring transliterate(std::wstring_view input, bool links);
std::wstring slug(std::wstring_view input);
std::wstring cleanSpaces(std::wstring_view input);
std::wstring joinLines(std::wstring_view input);
std::wstring typography(std::wstring_view input);
std::wstring transformLines(std::wstring_view input, LineOperation operation);
ActionResult findMatches(std::wstring_view input, std::wstring_view pattern);
ActionResult countText(std::wstring_view input);
ActionResult diffText(std::wstring_view input, std::wstring_view other);

}

