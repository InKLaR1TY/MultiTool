#include "digest.h"

#include "formats/io.h"

#include <windows.h>
#include <bcrypt.h>

#include <array>
#include <vector>

namespace mt::setup {

struct Digest::State {
    BCRYPT_HASH_HANDLE hash = nullptr;
    ~State() { if (hash) BCryptDestroyHash(hash); }
};

Digest::Digest() : state_(std::make_unique<State>()) {
    if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &state_->hash, nullptr, 0, nullptr, 0, 0) < 0) state_->hash = nullptr;
}

Digest::~Digest() = default;

bool Digest::add(std::span<const std::uint8_t> bytes) {
    return state_->hash && BCryptHashData(state_->hash, const_cast<PUCHAR>(bytes.data()), static_cast<ULONG>(bytes.size()), 0) >= 0;
}

std::string Digest::finish() {
    std::array<unsigned char, 32> value{};
    if (!state_->hash || BCryptFinishHash(state_->hash, value.data(), static_cast<ULONG>(value.size()), 0) < 0) return {};
    std::string text;
    for (const auto byte : value) {
        text += "0123456789abcdef"[byte >> 4];
        text += "0123456789abcdef"[byte & 15];
    }
    return text;
}

std::string fileDigest(const std::filesystem::path& file) {
    auto input = formats::InputFile::open(file);
    if (!input) return {};
    Digest digest;
    std::vector<std::uint8_t> buffer(1 << 20);
    for (;;) {
        const auto count = (*input)->read(buffer);
        if (!count) return {};
        if (!*count) return digest.finish();
        if (!digest.add({buffer.data(), *count})) return {};
    }
}

}
