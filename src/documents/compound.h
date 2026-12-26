#pragma once

#include "formats/io.h"

#include <string_view>

namespace mt::documents {

enum class CompoundKind { OldWord, OldPowerPoint, OldExcel, EncryptedPackage, Other };

class CompoundFile {
public:
    static formats::Result<CompoundFile> open(const std::filesystem::path& path, std::stop_token stop = {});
    bool hasStream(std::u16string_view name) const;
    formats::Result<formats::Bytes> read(std::u16string_view name, std::uint64_t maxBytes, std::stop_token stop = {}) const;
    formats::Result<formats::Bytes> prefix(std::u16string_view name, std::size_t length, std::stop_token stop = {}) const;
    formats::Result<CompoundKind> kind(std::stop_token stop = {}) const;

private:
    struct Storage;
    explicit CompoundFile(std::shared_ptr<const Storage> storage) : storage_(std::move(storage)) {}
    std::shared_ptr<const Storage> storage_;
};

formats::Result<CompoundKind> compoundKind(const std::filesystem::path& path, std::stop_token stop = {});

}
