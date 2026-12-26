#pragma once

#include "store.h"

namespace mt::clip {

struct Rules {
    std::vector<std::wstring> exclude;
    bool images = true, files = true;
};

struct Origin {
    std::wstring owner, front;
    DWORD sequence = 0;
};

struct Taken {
    enum class State { Ok, Empty, Private, Own, Excluded, Busy, Changed } state = State::Empty;
    Content content;
    std::string source;
    std::string thumbnail;
};

Rules rulesFrom(const Json& settings);
Taken take(HWND owner, const Rules& rules, const Origin& origin = {});
bool put(HWND owner, const Content& content, bool plain, bool keepOut, bool own = true);
std::string plainText(const Content& content);

}
