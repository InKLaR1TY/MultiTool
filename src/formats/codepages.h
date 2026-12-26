#pragma once

#include "encoding.h"

#include <array>

namespace mt::formats::detail {

const std::array<char16_t, 128>* codepageOf(Encoding encoding);
double scoreEncoding(ByteView sample, Encoding encoding);

}
