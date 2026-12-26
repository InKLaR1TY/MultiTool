#include "core/mouse_hook.h"
#include "test.h"

#include <windowsx.h>

MT_TEST(release_message_carries_point_and_time) {
    using namespace mt::core;
    for (const POINT point : {POINT{0, 0}, POINT{1919, 1079}, POINT{-1920, -5}, POINT{3839, -1}}) {
        for (const ULONGLONG time : {ULONGLONG{1}, ULONGLONG{0x7FFFFFFF}, ULONGLONG{0xFFFFFFFF}, ULONGLONG{0x1'2345'6789}}) {
            const auto message = releaseMessage(packRelease(point, time));
            MT_EQ(static_cast<std::uint32_t>(message.command), 1U);
            MT_EQ(static_cast<std::uint32_t>(message.command >> 32), static_cast<std::uint32_t>(time));
            MT_CHECK(GET_X_LPARAM(message.point) == point.x && GET_Y_LPARAM(message.point) == point.y);
        }
    }
}
