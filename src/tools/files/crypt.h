#pragma once

#include "common.h"

namespace mt::files {

inline constexpr std::size_t cryptChunk = 1 << 20;
inline constexpr std::wstring_view cryptExtension = L".mtenc";

class Secret {
public:
    explicit Secret(const Json& value);
    ~Secret();
    Secret(const Secret&) = delete;
    Secret& operator=(const Secret&) = delete;
    std::span<const std::uint8_t> bytes() const { return bytes_; }

private:
    std::vector<std::uint8_t> bytes_;
};

using Sink = std::function<void(std::span<const std::uint8_t>)>;
void encryptStream(HANDLE input, const std::wstring& path, const Secret& password, const Sink& sink, Meter& meter, const web::Call& call);
void decryptStream(HANDLE input, const std::wstring& path, const Secret& password, const Sink& sink, Meter& meter, const web::Call& call);

}
