#include "compound.h"
#include "legacy_binary.h"
#include "legacy_read.h"

#include "formats/encoding.h"

#include <algorithm>
#include <map>
#include <set>

namespace mt::documents {
namespace {

using namespace legacy;

constexpr std::string_view invalid = "error.documents.ppt_invalid";
constexpr std::string_view limit = "error.documents.legacy_limit";

enum RecordType : std::uint16_t {
    documentRecord = 0x03E8, slideRecord = 0x03EE, slideAtom = 0x03EF, notesRecord = 0x03F0,
    notesAtom = 0x03F1, persistAtom = 0x03F3, drawingRecord = 0x040C, textRef = 0x0F9E,
    textHeader = 0x0F9F, textChars = 0x0FA0, textBytes = 0x0FA8, slideList = 0x0FF0, userEdit = 0x0FF5,
    currentUser = 0x0FF6, persistDirectory = 0x1772, clientTextbox = 0xF00D
};

struct Record {
    std::uint16_t type, flags;
    ByteView data;
    bool container() const { return (flags & 15) == 15; }
    unsigned instance() const { return flags >> 4; }
};

struct TextBody {
    std::uint32_t type;
    ByteView data;
    bool wide;
};

struct Slide {
    std::uint32_t persist, id;
    std::vector<TextBody> text;
};

class Presentation {
public:
    Presentation(ByteView bytes, std::stop_token stop) : bytes_(bytes), stop_(stop) {}

    Document read(ByteView current) {
        const auto user = record(current);
        if (user.type != currentUser || user.container() || user.data.size() < 20 || u32(user.data, 0) != 20) fail(invalid);
        const auto token = u32(user.data, 4);
        if (token == 0xF3D1C4DF) fail("error.documents.legacy_password");
        if (token != 0xE391C05F) fail(invalid);
        const auto id = directory(u32(user.data, 8));
        const auto root = object(id, documentRecord);
        std::vector<Slide> slides;
        std::map<std::uint32_t, std::uint32_t> notes;
        each(root.data, [&](Record item) {
            if (item.type != slideList) return;
            if (!item.container()) fail(invalid);
            if (item.instance() == 0) addSlides(item.data, slides);
            if (item.instance() == 2) addNotes(item.data, notes);
        });
        document_.notice("notice.documents.ppt_layout");
        std::set<std::uint32_t> seenIds, seenObjects;
        for (const auto& slide : slides) {
            if (!seenIds.insert(slide.id).second || !seenObjects.insert(slide.persist).second) fail(invalid);
            const auto source = object(slide.persist, slideRecord);
            const auto notesId = renderSlide(slide, source, !document_.blocks.empty());
            if (notesId) {
                const auto note = notes.find(notesId);
                if (note == notes.end() || !seenObjects.insert(note->second).second) fail(invalid);
                renderNotes(slide.id, object(note->second, notesRecord));
            }
        }
        return std::move(document_);
    }

private:
    ByteView bytes_;
    std::stop_token stop_;
    std::map<std::uint32_t, std::uint32_t> offsets_;
    std::set<std::uint32_t> opened_;
    std::size_t records_ = 0, nodes_ = 0, textBytes_ = 0, objectBytes_ = 0, directoryEntries_ = 0;
    Document document_;

    Record record(ByteView bytes) {
        checkStop(stop_);
        if (++records_ > countLimit) fail(limit);
        if (bytes.size() < 8) fail(invalid);
        return {u16(bytes, 2), u16(bytes, 0), slice(bytes, 8, u32(bytes, 4), invalid)};
    }

    template<class Visit>
    void each(ByteView bytes, Visit visit) {
        while (!bytes.empty()) {
            const auto item = record(bytes);
            visit(item);
            bytes = bytes.subspan(8 + item.data.size());
        }
    }

    Record at(std::uint32_t offset) {
        if (!fits(bytes_, offset, 8)) fail(invalid);
        return record(bytes_.subspan(offset));
    }

    Record object(std::uint32_t id, RecordType type) {
        const auto found = offsets_.find(id);
        if (found == offsets_.end() || !opened_.insert(found->second).second) fail(invalid);
        const auto item = at(found->second);
        if (item.type != type || !item.container()) fail(invalid);
        objectBytes_ += item.data.size();
        if (objectBytes_ > bytes_.size()) fail(limit);
        return item;
    }

    void directoryEntries(ByteView rest) {
        while (!rest.empty()) {
            checkStop(stop_);
            const auto packed = u32(slice(rest, 0, 4, invalid), 0);
            const auto first = packed & 0x000FFFFF;
            const auto count = packed >> 20;
            if (!first || !count || first + count > 0x00100000 || !fits(rest, 4, count * 4u)) fail(invalid);
            if (directoryEntries_ + count > countLimit) fail(limit);
            directoryEntries_ += count;
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto offset = u32(rest, (i + 1u) * 4u);
                if (!fits(bytes_, offset, 8)) fail(invalid);
                offsets_.try_emplace(first + i, offset);
            }
            rest = rest.subspan((count + 1u) * 4u);
        }
    }

    std::uint32_t directory(std::uint32_t offset) {
        std::uint32_t document = 0;
        for (;;) {
            const auto edit = at(offset);
            if (edit.type != userEdit || edit.container() || (edit.data.size() != 28 && edit.data.size() != 32)) fail(invalid);
            if (edit.data.size() == 32 && u32(edit.data, 28)) fail("error.documents.legacy_password");
            if (!document) {
                document = u32(edit.data, 16);
                if (!document) fail(invalid);
            }
            const auto pointer = u32(edit.data, 12);
            if (pointer >= offset) fail(invalid);
            const auto entries = at(pointer);
            if (entries.type != persistDirectory || entries.container() || entries.data.size() + 8 > offset - pointer) fail(invalid);
            directoryEntries(entries.data);
            const auto previous = u32(edit.data, 8);
            if (!previous) return document;
            if (previous >= pointer) fail(invalid);
            offset = previous;
        }
    }

    static void textRecord(Record item, std::vector<TextBody>& text) {
        if (item.type == textHeader) {
            if (item.data.size() != 4 || item.container()) fail(invalid);
            text.push_back({u32(item.data, 0), {}, false});
        } else if (item.type == textChars || item.type == textBytes) {
            if (item.container() || text.empty() || text.back().data.data()) fail(invalid);
            if (item.type == textChars && item.data.size() % 2) fail(invalid);
            text.back().data = item.data;
            text.back().wide = item.type == textChars;
        }
    }

    void addSlides(ByteView list, std::vector<Slide>& slides) {
        each(list, [&](Record item) {
            if (item.type == persistAtom) {
                if (item.data.size() != 20 || item.container()) fail(invalid);
                slides.push_back({u32(item.data, 0), u32(item.data, 12), {}});
            } else if (item.type == textHeader || item.type == textChars || item.type == textBytes) {
                if (slides.empty()) fail(invalid);
                textRecord(item, slides.back().text);
            }
        });
    }

    void addNotes(ByteView list, std::map<std::uint32_t, std::uint32_t>& notes) {
        each(list, [&](Record item) {
            if (item.type != persistAtom) return;
            if (item.data.size() != 20 || item.container() || !notes.emplace(u32(item.data, 12), u32(item.data, 0)).second) fail(invalid);
        });
    }

    void shapeText(ByteView records, const std::vector<TextBody>& outline, std::vector<bool>& used,
        std::vector<TextBody>& text, std::size_t depth) {
        if (depth > depthLimit) fail(limit);
        each(records, [&](Record item) {
            if (item.type == clientTextbox) {
                const auto first = text.size();
                each(item.data, [&](Record atom) {
                    if (atom.type == textRef) {
                        if (atom.data.size() != 4 || atom.container()) fail(invalid);
                        const auto index = u32(atom.data, 0);
                        if (index >= outline.size()) fail(invalid);
                        if (!used[index]) {
                            used[index] = true;
                            text.push_back(outline[index]);
                        }
                    } else if (atom.type == textHeader || text.size() > first) {
                        textRecord(atom, text);
                    } else if (atom.type == textChars || atom.type == textBytes) fail(invalid);
                });
            } else if (item.container()) {
                shapeText(item.data, outline, used, text, depth + 1);
            }
        });
    }

    void drawing(Record item, const std::vector<TextBody>& outline, std::vector<bool>& used, std::vector<TextBody>& text) {
        if (item.type != drawingRecord) return;
        if (!item.container()) fail(invalid);
        shapeText(item.data, outline, used, text, 0);
    }

    std::string decode(const TextBody& body) {
        if (textBytes_ + body.data.size() > textLimit) fail(limit);
        textBytes_ += body.data.size();
        std::string text;
        formats::TextDecoder decoder(formats::Encoding::Utf16Le);
        constexpr std::size_t chunk = 4096;
        for (std::size_t at = 0; at < body.data.size(); at += chunk) {
            checkStop(stop_);
            const auto part = body.data.subspan(at, std::min(chunk, body.data.size() - at));
            if (body.wide) decoder.append(part, text);
            else for (const auto code : part) appendUtf8(text, code);
        }
        if (body.wide) {
            decoder.finish(text);
            if (decoder.invalidSequences()) document_.notice("notice.documents.ppt_characters");
        }
        return text;
    }

    void node() {
        if (++nodes_ > countLimit) fail(limit);
    }

    void addBlock(std::vector<Block>& blocks, Block block) {
        node();
        blocks.push_back(std::move(block));
    }

    void addLine(Block& block, std::string_view line) {
        Inline run;
        for (std::size_t at = 0; at < line.size(); ++at) {
            if (at % 4096 == 0) checkStop(stop_);
            const auto letter = line[at];
            const auto byte = static_cast<unsigned char>(letter);
            if (byte == 11) {
                if (!run.text.empty()) {
                    node();
                    block.content.push_back(std::move(run));
                    run = {};
                }
                Inline br;
                br.kind = Inline::Kind::LineBreak;
                node();
                block.content.push_back(std::move(br));
            } else if (byte >= 32 || byte == 9) {
                run.text.push_back(letter);
            } else {
                document_.notice("notice.documents.ppt_characters");
            }
        }
        if (!run.text.empty()) {
            node();
            block.content.push_back(std::move(run));
        }
    }

    void addText(std::vector<Block>& blocks, std::string_view text, bool title) {
        for (std::size_t start = 0; start < text.size();) {
            checkStop(stop_);
            const auto end = text.find_first_of("\r\n", start);
            const auto line = text.substr(start, end == std::string_view::npos ? end : end - start);
            Block block;
            if (title) {
                block.kind = Block::Kind::Heading;
                block.level = 1;
            }
            addLine(block, line);
            addBlock(blocks, std::move(block));
            if (end == std::string_view::npos) break;
            start = end + 1;
            if (text[end] == '\r' && start < text.size() && text[start] == '\n') ++start;
        }
    }

    std::uint32_t renderSlide(const Slide& slide, Record source, bool pageBreak) {
        std::vector<bool> used(slide.text.size());
        std::vector<TextBody> text;
        std::uint32_t notesId = 0;
        bool foundAtom = false;
        each(source.data, [&](Record item) {
            if (item.type == slideAtom) {
                if (foundAtom || item.data.size() < 24 || item.container()) fail(invalid);
                foundAtom = true;
                notesId = u32(item.data, 16);
            }
            drawing(item, slide.text, used, text);
        });
        if (!foundAtom) fail(invalid);
        for (std::size_t i = 0; i < used.size(); ++i) if (!used[i]) text.push_back(slide.text[i]);

        const auto start = document_.blocks.size();
        const auto title = std::ranges::find_if(text, [](const TextBody& body) {
            return !body.data.empty() && (body.type == 0 || body.type == 6);
        });
        if (title != text.end()) addText(document_.blocks, decode(*title), true);
        if (start == document_.blocks.size()) {
            Block heading;
            heading.kind = Block::Kind::Heading;
            heading.level = 1;
            addBlock(document_.blocks, std::move(heading));
        }
        document_.blocks[start].pageBreakBefore = pageBreak;
        for (auto body = text.begin(); body != text.end(); ++body) {
            if (body != title) addText(document_.blocks, decode(*body), false);
        }
        return notesId;
    }

    void renderNotes(std::uint32_t slide, Record source) {
        std::vector<TextBody> text;
        std::vector<bool> used;
        bool matched = false;
        each(source.data, [&](Record item) {
            if (item.type == notesAtom) {
                if (matched || item.data.size() < 8 || u32(item.data, 0) != slide || item.container()) fail(invalid);
                matched = true;
            }
            drawing(item, {}, used, text);
        });
        if (!matched) fail(invalid);
        std::vector<Block> blocks;
        for (const auto& body : text) addText(blocks, decode(body), false);
        if (!blocks.empty()) {
            node();
            Inline note;
            note.kind = Inline::Kind::Note;
            note.index = document_.notes.size();
            document_.notes.push_back(std::move(blocks));
            document_.blocks.back().content.push_back(std::move(note));
        }
    }
};

}

Result<Document> readPpt(const std::filesystem::path& path, const ReadOptions& options) {
    try {
        const auto file = take(CompoundFile::open(path, options.stop));
        const auto kind = take(file.kind(options.stop));
        if (kind == CompoundKind::EncryptedPackage) fail("error.documents.legacy_password");
        if (kind != CompoundKind::OldPowerPoint) fail(invalid);
        const auto current = take(file.read(u"Current User", std::min<std::uint64_t>(4096, options.maxXmlBytes), options.stop));
        const auto records = take(file.read(u"PowerPoint Document", options.maxXmlBytes, options.stop));
        return Presentation(records, options.stop).read(current);
    } catch (const Failure& failure) {
        return failure.error;
    } catch (const std::bad_alloc&) {
        return Error{std::string(limit), {}};
    }
}

}
