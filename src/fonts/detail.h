#pragma once

#include "fonts.h"
#include "formats/deflate.h"

#include <algorithm>
#include <map>

namespace mt::fonts::detail {

using formats::Bytes;
using formats::ByteView;

constexpr std::size_t maxBytes = std::size_t{256} << 20;
constexpr std::size_t maxTables = 4095;
constexpr std::size_t maxFaces = 4096;

enum class Error { invalid, checksum, unsupported, woff2, face, limit, io, cancelled };

inline void require(bool condition, Error error = Error::invalid) {
    if (!condition) throw error;
}

template<class T>
T take(formats::Result<T> value, Error error = Error::io) {
    if (!value) throw value.cancelled() ? Error::cancelled : error;
    return *std::move(value);
}

inline void check(formats::Status status) {
    if (!status) throw status.cancelled() ? Error::cancelled : Error::io;
}

struct Work {
    const Options& options;
    std::vector<Notice> notices;
    unsigned stage = 0;

    void stop() const { require(!options.stop.stop_requested(), Error::cancelled); }
    void progress(std::size_t done, std::size_t total) {
        stop();
        if (options.progress) {
            const auto fraction = total ? static_cast<std::uint64_t>(done) * 1000 / total : 1000;
            options.progress(stage * 1000 + fraction, 3000);
        }
        stop();
    }
};

constexpr std::uint32_t tag(std::string_view value) {
    std::uint32_t result = 0;
    for (const auto ch : value) result = (result << 8) | static_cast<unsigned char>(ch);
    return result;
}

inline std::size_t pad(std::size_t size) { return (size + 3) & ~std::size_t{3}; }
ByteView slice(ByteView data, std::size_t offset, std::size_t length);
std::uint16_t u16(ByteView data, std::size_t offset);
std::uint32_t u32(ByteView data, std::size_t offset);
void put16(Bytes& data, std::size_t offset, std::uint16_t value);
void put32(Bytes& data, std::size_t offset, std::uint32_t value);

struct Face {
    std::uint32_t flavor = 0;
    std::uint32_t count = 1;
    std::map<std::uint32_t, Bytes> tables;
    Format format() const { return flavor == tag("OTTO") ? Format::otf : Format::ttf; }
    ByteView table(std::string_view name) const {
        const auto found = tables.find(tag(name));
        return found == tables.end() ? ByteView{} : ByteView(found->second);
    }
};

Face unpack(ByteView data, Work& work);
Bytes sfnt(Face& face, Work& work);
Bytes woff(Face& face, Work& work);
Info describe(const Face& face, Work& work);
void embedding(const Face& face, Work& work);

}
