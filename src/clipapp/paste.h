#pragma once

#include "clip/board.h"
#include "shared/settings.h"

namespace mt::clipapp {

enum class Pasted { Failed, Copied, Done };

class Paster {
public:
    explicit Paster(HWND target) : target_(target) {}
    HWND target() const { return target_; }
    Pasted paste(HWND owner, const std::vector<clip::Content>& contents, bool plain) const;

private:
    bool focus() const;
    bool press(DWORD sequence) const;
    HWND target_;
};

std::optional<clip::Content> joined(const std::vector<clip::Content>& contents);

}
