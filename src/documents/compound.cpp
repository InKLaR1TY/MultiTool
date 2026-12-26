#include "compound.h"
#include "legacy_binary.h"

#include <algorithm>
#include <map>

namespace mt::documents {
namespace {

using namespace legacy;

constexpr std::string_view invalid = "error.documents.compound_invalid";
constexpr std::string_view notCompound = "error.documents.compound_signature";
constexpr std::string_view limit = "error.documents.legacy_limit";
constexpr std::uint32_t freeSector = 0xFFFFFFFF, endSector = 0xFFFFFFFE, fatSector = 0xFFFFFFFD, difatSector = 0xFFFFFFFC;
constexpr std::size_t miniSize = 64, miniCutoff = 4096, entrySize = 128;
constexpr std::array<std::uint8_t, 8> signature{0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};

std::u16string folded(std::u16string_view name) {
    std::u16string result(name);
    for (auto& letter : result) {
        if (letter >= u'a' && letter <= u'z') letter = static_cast<char16_t>(letter - u'a' + u'A');
    }
    return result;
}

std::size_t sectorsFor(std::uint64_t size, std::size_t sectorSize) {
    return static_cast<std::size_t>((size + sectorSize - 1) / sectorSize);
}

struct Entry {
    std::uint8_t type;
    std::uint32_t left, right, child, first;
    std::uint64_t size;
};

Entry entry(ByteView bytes) {
    return {bytes[66], u32(bytes, 68), u32(bytes, 72), u32(bytes, 76), u32(bytes, 116), u64(bytes, 120)};
}

std::u16string entryName(ByteView bytes) {
    const auto length = u16(bytes, 64);
    if (length < 4 || length > 64 || length % 2 || u16(bytes, length - 2)) fail(invalid);
    std::u16string name;
    for (std::size_t at = 0; at < static_cast<std::size_t>(length) - 2; at += 2) {
        const auto letter = u16(bytes, at);
        if (!letter || letter == '/' || letter == '\\' || letter == ':' || letter == '!') fail(invalid);
        name.push_back(static_cast<char16_t>(letter));
    }
    return folded(name);
}

}

struct CompoundFile::Storage {
    Bytes bytes;
    std::vector<std::uint32_t> fat, miniFat, rootChain;
    std::map<std::u16string, Entry, std::less<>> streams;
    std::size_t sectorSize = 0, sectorCount = 0;

    ByteView sector(std::uint32_t id) const {
        if (id >= sectorCount) fail(invalid);
        return ByteView(bytes).subspan((std::size_t{id} + 1) * sectorSize, sectorSize);
    }

    static void claim(std::vector<bool>& used, std::uint32_t id) {
        if (id >= used.size() || used[id]) fail(invalid);
        used[id] = true;
    }

    template<class Visit>
    static std::size_t chain(const std::vector<std::uint32_t>& links, std::vector<bool>& used,
        std::uint32_t next, std::size_t maximum, std::stop_token stop, Visit visit) {
        std::size_t count = 0;
        if (!maximum && next == freeSector) return 0;
        for (; next != endSector; ++count) {
            checkStop(stop);
            if (count >= maximum || next >= links.size()) fail(invalid);
            claim(used, next);
            visit(next);
            next = links[next];
        }
        return count;
    }

    void allocation(ByteView header, std::vector<bool>& used, std::stop_token stop) {
        const auto fatCount = u32(header, 44);
        const auto difatCount = u32(header, 72);
        const auto perSector = sectorSize / 4;
        const auto requiredDifat = fatCount <= 109 ? 0 : sectorsFor(fatCount - 109, perSector - 1);
        if (!fatCount || fatCount > sectorCount || std::uint64_t{fatCount} * perSector < sectorCount ||
            difatCount != requiredDifat || std::uint64_t{fatCount} + difatCount > sectorCount) fail(invalid);

        std::vector<std::uint32_t> fatIds, difatIds;
        const auto addFat = [&](std::uint32_t id) {
            if (fatIds.size() == fatCount) {
                if (id != freeSector) fail(invalid);
                return;
            }
            claim(used, id);
            fatIds.push_back(id);
        };
        for (std::size_t at = 76; at < 512; at += 4) addFat(u32(header, at));

        auto next = u32(header, 68);
        for (std::size_t index = 0; index < difatCount; ++index) {
            checkStop(stop);
            claim(used, next);
            difatIds.push_back(next);
            const auto data = sector(next);
            for (std::size_t at = 0; at < sectorSize - 4; at += 4) addFat(u32(data, at));
            next = u32(data, sectorSize - 4);
        }
        if (fatIds.size() != fatCount || next != endSector) fail(invalid);

        fat.reserve(sectorCount);
        for (const auto id : fatIds) {
            checkStop(stop);
            const auto data = sector(id);
            for (std::size_t at = 0; at < sectorSize && fat.size() < sectorCount; at += 4) fat.push_back(u32(data, at));
        }
        for (const auto id : fatIds) if (fat[id] != fatSector) fail(invalid);
        for (const auto id : difatIds) if (fat[id] != difatSector) fail(invalid);
    }

    void directory(ByteView header, std::vector<bool>& used, std::stop_token stop) {
        const auto directoryCount = u32(header, 40);
        const auto entriesPerSector = sectorSize / entrySize;
        const auto maximum = std::min(sectorCount, countLimit / entriesPerSector);
        if ((sectorSize == 512 && directoryCount) || (sectorSize == 4096 && !directoryCount)) fail(invalid);
        if (directoryCount > maximum) fail(limit);
        std::vector<std::uint32_t> directoryChain;
        const auto actual = chain(fat, used, u32(header, 48), maximum, stop,
            [&](std::uint32_t id) { directoryChain.push_back(id); });
        if (!actual || (directoryCount && directoryCount != actual)) fail(invalid);

        const auto entries = actual * entriesPerSector;
        const auto dataAt = [&](std::uint32_t id) {
            return sector(directoryChain[id / entriesPerSector]).subspan(id % entriesPerSector * entrySize, entrySize);
        };
        const auto root = entry(dataAt(0));
        if (root.type != 5 || root.left != freeSector || root.right != freeSector ||
            root.size > bytes.size() || (sectorSize == 512 && root.size > UINT32_MAX)) fail(invalid);
        const auto rootCount = sectorsFor(root.size, sectorSize);
        if (chain(fat, used, root.first, rootCount, stop,
            [&](std::uint32_t id) { rootChain.push_back(id); }) != rootCount) fail(invalid);

        miniAllocation(header, root.size, used, stop);
        std::vector<bool> usedMini(sectorsFor(root.size, miniSize)), visited(entries);
        visited[0] = true;
        struct Pending { std::uint32_t id; std::size_t depth; };
        std::vector<Pending> pending;
        const auto add = [&](std::uint32_t id, std::size_t depth) {
            if (id == freeSector) return;
            if (depth > depthLimit) fail(limit);
            claim(visited, id);
            pending.push_back({id, depth});
        };
        add(root.child, 1);
        while (!pending.empty()) {
            checkStop(stop);
            const auto [id, depth] = pending.back();
            pending.pop_back();
            const auto data = dataAt(id);
            const auto item = entry(data);
            const auto name = entryName(data);
            add(item.left, depth);
            add(item.right, depth);
            if (item.type == 1) {
                add(item.child, depth + 1);
            } else if (item.type == 2 && item.child == freeSector) {
                validateStream(item, root.size, used, usedMini, stop);
                if (depth == 1 && !streams.emplace(name, item).second) fail(invalid);
            } else fail(invalid);
        }
    }

    void miniAllocation(ByteView header, std::uint64_t rootSize, std::vector<bool>& used, std::stop_token stop) {
        const auto count = u32(header, 64);
        const auto miniCount = sectorsFor(rootSize, miniSize);
        if (count > sectorCount || std::uint64_t{count} * (sectorSize / 4) < miniCount) fail(invalid);
        miniFat.reserve(miniCount);
        if (chain(fat, used, u32(header, 60), count, stop, [&](std::uint32_t id) {
            const auto data = sector(id);
            for (std::size_t at = 0; at < sectorSize && miniFat.size() < miniCount; at += 4) miniFat.push_back(u32(data, at));
        }) != count) fail(invalid);
    }

    void validateStream(const Entry& item, std::uint64_t rootSize, std::vector<bool>& used,
        std::vector<bool>& usedMini, std::stop_token stop) const {
        const bool small = item.size < miniCutoff;
        if (item.size > bytes.size()) fail(invalid);
        const auto size = small ? miniSize : sectorSize;
        const auto count = sectorsFor(item.size, size);
        std::uint64_t remaining = item.size;
        const auto actual = chain(small ? miniFat : fat, small ? usedMini : used, item.first, count, stop,
            [&](std::uint32_t id) {
                const auto amount = std::min<std::uint64_t>(remaining, size);
                if (small && std::uint64_t{id} * miniSize + amount > rootSize) fail(invalid);
                remaining -= amount;
            });
        if (actual != count) fail(invalid);
    }

    void parse(std::stop_token stop) {
        const ByteView data(bytes);
        const auto header = slice(data, 0, 512, invalid);
        const auto major = u16(header, 26);
        const auto shift = u16(header, 30);
        if (!((major == 3 && shift == 9) || (major == 4 && shift == 12)) ||
            u16(header, 28) != 0xFFFE || u16(header, 32) != 6 || u32(header, 56) != miniCutoff) fail(invalid);
        sectorSize = std::size_t{1} << shift;
        if (data.size() % sectorSize || data.size() / sectorSize < 3) fail(invalid);
        sectorCount = data.size() / sectorSize - 1;
        std::vector<bool> used(sectorCount);
        allocation(header, used, stop);
        directory(header, used, stop);
    }

    Bytes extract(const Entry& item, std::size_t length, std::stop_token stop) const {
        checkStop(stop);
        const bool small = item.size < miniCutoff;
        const auto size = small ? miniSize : sectorSize;
        const auto& links = small ? miniFat : fat;
        Bytes result(length);
        auto id = item.first;
        for (std::size_t at = 0; at < length; at += size) {
            checkStop(stop);
            const auto offset = std::size_t{id} * miniSize;
            const auto data = small ? sector(rootChain[offset / sectorSize]).subspan(offset % sectorSize, miniSize) : sector(id);
            std::ranges::copy(data.first(std::min(size, length - at)), result.data() + at);
            id = links[id];
        }
        return result;
    }
};

Result<CompoundFile> CompoundFile::open(const std::filesystem::path& path, std::stop_token stop) {
    try {
        checkStop(stop);
        auto file = formats::InputFile::open(path);
        if (!file) return file.error();
        const auto length = (*file)->size();
        if (length < signature.size()) fail(notCompound);
        std::array<std::uint8_t, signature.size()> head{};
        auto status = (*file)->readAt(0, head);
        if (!status) return status.error();
        if (head != signature) fail(notCompound);
        if (length > fileLimit) fail(limit);

        auto storage = std::make_shared<Storage>();
        storage->bytes.resize(static_cast<std::size_t>(length));
        constexpr std::size_t chunk = 1u << 20;
        for (std::size_t at = 0; at < storage->bytes.size(); at += chunk) {
            checkStop(stop);
            status = (*file)->readAt(at, std::span(storage->bytes).subspan(at, std::min(chunk, storage->bytes.size() - at)));
            if (!status) return status.error();
        }
        if (!std::ranges::equal(ByteView(storage->bytes).first(signature.size()), signature)) fail(invalid);
        storage->parse(stop);
        return CompoundFile(std::move(storage));
    } catch (const Failure& failure) {
        return failure.error;
    } catch (const std::bad_alloc&) {
        return Error{std::string(limit), {}};
    }
}

bool CompoundFile::hasStream(std::u16string_view name) const {
    return name.size() <= 31 && storage_->streams.contains(folded(name));
}

Result<Bytes> CompoundFile::read(std::u16string_view name, std::uint64_t maxBytes, std::stop_token stop) const {
    try {
        checkStop(stop);
        const auto found = name.size() <= 31 ? storage_->streams.find(folded(name)) : storage_->streams.end();
        if (found == storage_->streams.end()) fail("error.documents.compound_stream");
        if (found->second.size > std::min<std::uint64_t>(maxBytes, streamLimit)) fail(limit);
        return storage_->extract(found->second, static_cast<std::size_t>(found->second.size), stop);
    } catch (const Failure& failure) {
        return failure.error;
    } catch (const std::bad_alloc&) {
        return Error{std::string(limit), {}};
    }
}

Result<Bytes> CompoundFile::prefix(std::u16string_view name, std::size_t length, std::stop_token stop) const {
    try {
        checkStop(stop);
        const auto found = name.size() <= 31 ? storage_->streams.find(folded(name)) : storage_->streams.end();
        if (found == storage_->streams.end()) fail("error.documents.compound_stream");
        if (length > streamLimit) fail(limit);
        return storage_->extract(found->second, std::min(length, static_cast<std::size_t>(found->second.size)), stop);
    } catch (const Failure& failure) {
        return failure.error;
    } catch (const std::bad_alloc&) {
        return Error{std::string(limit), {}};
    }
}

Result<CompoundKind> CompoundFile::kind(std::stop_token stop) const {
    try {
        checkStop(stop);
        if (hasStream(u"EncryptedPackage") && hasStream(u"EncryptionInfo")) return CompoundKind::EncryptedPackage;
        if (hasStream(u"WordDocument")) {
            const auto head = take(prefix(u"WordDocument", 12, stop));
            if (head.size() >= 12 && u16(head, 0) == 0xA5EC) {
                if (u16(head, 10) & 0x0100) fail("error.documents.legacy_password");
                return CompoundKind::OldWord;
            }
        }
        if (hasStream(u"PowerPoint Document")) {
            if (hasStream(u"Current User")) {
                const auto head = take(prefix(u"Current User", 16, stop));
                if (head.size() >= 16 && u16(head, 2) == 0x0FF6 && u32(head, 12) == 0xF3D1C4DF) {
                    fail("error.documents.legacy_password");
                }
            }
            if (hasStream(u"EncryptedSummary")) fail("error.documents.legacy_password");
            return CompoundKind::OldPowerPoint;
        }
        if (hasStream(u"Workbook") || hasStream(u"Book")) return CompoundKind::OldExcel;
        return CompoundKind::Other;
    } catch (const Failure& failure) {
        return failure.error;
    }
}

Result<CompoundKind> compoundKind(const std::filesystem::path& path, std::stop_token stop) {
    const auto file = CompoundFile::open(path, stop);
    if (file) return file->kind(stop);
    if (file.error().key == notCompound) return CompoundKind::Other;
    return file.error();
}

}
