#pragma once

#include "input.h"

namespace mt::core {

struct CaptureWork {
    bool prewarm = false;
    bool show = false;
    bool release = false;
    bool cancel = false;
    bool replayDown = false;
    bool replayUp = false;
    unsigned replayNext = 0;
    bool nextIsUp = false;
};

class Capture {
public:
    bool active() const noexcept { return active_; }
    bool held() const noexcept { return held_; }
    bool recovering() const noexcept { return recovering_; }
    bool visible() const noexcept { return visible_; }
    bool buttonSentDown() const noexcept { return released_ && !upReplayed_ ? downReplayed_ : nextIsUp_; }

    void begin() noexcept {
        *this = {};
        active_ = held_ = true;
        work_.prewarm = true;
    }

    void show() noexcept { work_.show = true; }

    void press() noexcept {
        if (!active_ || held_) return;
        held_ = true;
        ++next_;
    }

    void release() noexcept {
        if (!held_) return;
        held_ = false;
        if (released_) {
            ++next_;
            return;
        }
        released_ = true;
        handOver();
    }

    void confirmMenu() noexcept {
        if (!active_ || recovering_) return;
        visible_ = true;
        if (released_) handOver();
    }

    void cancel() noexcept {
        if (!active_ || recovering_) return;
        work_ = {};
        work_.cancel = true;
        recovering_ = !visible_;
        if (!recovering_) active_ = held_;
    }

    void loseRelease() noexcept {
        if (!visible_ || recovering_) {
            release();
            cancel();
            return;
        }
        work_ = {};
        work_.cancel = true;
        held_ = active_ = false;
    }

    void releaseCancelledMenu() noexcept {
        held_ = active_ = false;
    }

    CaptureWork takeWork() noexcept {
        auto work = work_;
        work_ = {};
        if (recovering_) {
            work.replayDown = !downReplayed_;
            work.replayUp = released_ && !upReplayed_;
            work.replayNext = next_;
            work.nextIsUp = nextIsUp_;
        }
        return work;
    }

    void recordReplay(bool down, bool up, unsigned next = 0) noexcept {
        downReplayed_ = downReplayed_ || down;
        upReplayed_ = upReplayed_ || up;
        next_ -= next;
        nextIsUp_ = nextIsUp_ != (next % 2 != 0);
        if (downReplayed_ && (!released_ || upReplayed_) && !next_) active_ = recovering_ = false;
    }

    void dropClick() noexcept {
        if (released_) recordReplay(true, true);
        else abandon();
    }

    void abandon() noexcept {
        const bool held = held_;
        *this = {};
        active_ = held_ = held;
    }

private:
    void handOver() noexcept {
        if (!visible_ || recovering_) return;
        work_.release = true;
        active_ = false;
    }

    CaptureWork work_;
    bool active_ = false;
    bool held_ = false;
    bool visible_ = false;
    bool recovering_ = false;
    bool released_ = false;
    bool downReplayed_ = false;
    bool upReplayed_ = false;
    unsigned next_ = 0;
    bool nextIsUp_ = false;
};

}
