#include "web/module.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>

namespace mt::dev {
namespace {

constexpr std::int64_t maxCount = 10000;
using Bytes = std::array<std::uint8_t, 16>;

void fill(std::uint8_t* target, std::size_t size) {
    if (BCryptGenRandom(nullptr, target, static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) throw web::ToolError("tools.error.failed", "BCryptGenRandom");
}

std::uint64_t milliseconds() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
}

struct Ordered {
    std::uint64_t time = milliseconds();
    std::uint16_t counter = start();

    static std::uint16_t start() {
        std::uint16_t value = 0;
        fill(reinterpret_cast<std::uint8_t*>(&value), sizeof(value));
        return value & 0x07FF;
    }

    void advance() {
        if (const auto now = milliseconds(); now > time) {
            time = now;
            counter = start();
        } else if (++counter > 0x0FFF) {
            ++time;
            counter = 0;
        }
    }

    void write(Bytes& bytes) const {
        for (int i = 0; i < 6; ++i) bytes[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(time >> (40 - 8 * i));
        bytes[6] = static_cast<std::uint8_t>(counter >> 8);
        bytes[7] = static_cast<std::uint8_t>(counter);
    }
};

std::string written(const Bytes& bytes, bool upper) {
    const std::string_view digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    std::string text;
    text.reserve(36);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) text += '-';
        text += digits[bytes[i] >> 4];
        text += digits[bytes[i] & 15];
    }
    return text;
}

Json make(const Json& input, web::Call& call) {
    const auto count = input["count"].asInt(1), version = input["version"].asInt(4);
    if (count < 1 || count > maxCount || (version != 4 && version != 7)) throw web::ToolError("tools.error.input");
    const bool upper = input["upper"].asBool();
    Ordered order;
    Json::Array items;
    items.reserve(static_cast<std::size_t>(count));
    for (std::int64_t i = 0; i < count; ++i) {
        web::stopIfAsked(call);
        Bytes bytes{};
        fill(bytes.data(), bytes.size());
        if (version == 7) {
            if (i) order.advance();
            order.write(bytes);
        }
        bytes[6] = static_cast<std::uint8_t>((bytes[6] & 0x0F) | (version << 4));
        bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3F) | 0x80);
        items.emplace_back(written(bytes, upper));
    }
    return Json::Object{{"items", std::move(items)}};
}

}

void addUuid(web::Module& module) { module.operations["dev.uuid.make"] = make; }

}
