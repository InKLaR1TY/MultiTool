#pragma once

#include "io.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mt::formats {

enum class Encoding { Utf8, Utf16Le, Utf16Be, Windows1251, Cp866, Koi8R, Windows1252, Cp437, Iso8859_5, Windows1250, Koi8U };

std::string_view encodingName(Encoding encoding);
std::optional<Encoding> encodingFromName(std::string_view name);

struct DetectedEncoding {
    Encoding encoding = Encoding::Utf8;
    bool bom = false;
    bool ascii = false;
    double confidence = 0;
};

DetectedEncoding detectEncoding(ByteView sample);

struct DecodedText {
    std::string utf8;
    std::uint64_t invalidSequences = 0;
};

class TextDecoder {
public:
    explicit TextDecoder(Encoding encoding) : encoding_(encoding) {}
    void append(ByteView bytes, std::string& utf8);
    void finish(std::string& utf8);
    std::uint64_t invalidSequences() const { return invalid_; }

private:
    void put(char32_t code, bool valid, std::string& utf8);
    void appendUtf16(std::uint8_t byte, std::string& utf8);

    Encoding encoding_;
    std::string pending_;
    char32_t surrogate_ = 0;
    std::uint64_t invalid_ = 0;
    bool started_ = false;
};

struct Unrepresentable {
    char32_t character = 0;
    std::uint64_t count = 0;
    std::uint64_t firstLine = 0;
    std::uint64_t firstColumn = 0;
    std::string replacement;
};

struct EncodeOptions {
    bool bom = false;
    bool similarCharacters = true;
    char replacement = '?';
};

class TextEncoder {
public:
    explicit TextEncoder(Encoding encoding, EncodeOptions options = {}) : encoding_(encoding), options_(options) {}
    void append(std::string_view utf8, Bytes& output);
    void finish(Bytes& output);
    const std::vector<Unrepresentable>& unrepresentable() const { return lost_; }
    std::uint64_t unrepresentableCount() const { return lostCount_; }

private:
    void put(char32_t code, Bytes& output);
    void lose(char32_t code, Bytes& output);

    Encoding encoding_;
    EncodeOptions options_;
    std::string pending_;
    std::vector<Unrepresentable> lost_;
    std::uint64_t lostCount_ = 0;
    std::uint64_t line_ = 1;
    std::uint64_t column_ = 1;
    bool started_ = false;
};

struct EncodedText {
    Bytes bytes;
    std::vector<Unrepresentable> unrepresentable;
    std::uint64_t unrepresentableCount = 0;
};

Result<DecodedText> decodeText(ByteView bytes, Encoding encoding);
Result<DecodedText> decodeText(ByteView bytes);
Result<EncodedText> encodeText(std::string_view utf8, Encoding encoding, const EncodeOptions& options = {});

class DecodingSource final : public ByteSource {
public:
    DecodingSource(ByteSource& input, Encoding encoding) : input_(input), decoder_(encoding) {}
    Result<std::size_t> read(std::span<std::uint8_t> buffer) override;
    std::uint64_t invalidSequences() const { return decoder_.invalidSequences(); }

private:
    ByteSource& input_;
    TextDecoder decoder_;
    std::string ready_;
    std::size_t position_ = 0;
    bool ended_ = false;
};

enum class LineEnding { None, Lf, CrLf, Cr };

struct LineEndings {
    std::uint64_t lf = 0;
    std::uint64_t crlf = 0;
    std::uint64_t cr = 0;
    LineEnding dominant() const;
    bool mixed() const { return (lf != 0) + (crlf != 0) + (cr != 0) > 1; }
};

LineEndings countLineEndings(std::string_view text);
std::string withLineEndings(std::string_view text, LineEnding ending);

}
