#include "pdfium.h"

#include <array>
#include <cstring>
#include <unordered_set>

namespace mt::pdf::detail {
namespace {

std::timed_mutex pdfiumMutex;
thread_local bool pdfiumActive = false;

template<class Pointer>
void bindFunction(HMODULE library, Pointer& function, const char* name) {
    const auto address = GetProcAddress(library, name);
    require(address != nullptr, "error.pdf.pdfium_version");
    static_assert(sizeof(address) == sizeof(function));
    std::memcpy(&function, &address, sizeof(function));
}

template<class Reader>
std::string metadata(Reader&& read) {
    const auto size = read(nullptr, 0);
    if (!size) return {};
    require(size <= (1u << 20) && size % sizeof(wchar_t) == 0, "error.pdf.limit");
    std::wstring value(size / sizeof(wchar_t), L'\0');
    require(read(value.data(), size) == size, "error.pdf.read");
    const auto end = value.find(L'\0');
    require(end != std::wstring::npos, "error.pdf.read");
    value.resize(end);
    return utf8(value);
}

struct Password {
    std::string bytes;
    ~Password() { SecureZeroMemory(bytes.data(), bytes.size()); }
};

int readBlock(void* opaque, unsigned long offset, unsigned char* buffer, unsigned long size) noexcept {
    auto& input = *static_cast<PdfInput*>(opaque);
    if (interrupted(input.control) || offset > input.length || size > input.length - offset) return 0;
    LARGE_INTEGER position{};
    position.QuadPart = offset;
    DWORD read = 0;
    if (!SetFilePointerEx(input.file.get(), position, nullptr, FILE_BEGIN) ||
        !ReadFile(input.file.get(), buffer, size, &read, nullptr) || read != size) {
        input.failed = true;
        return 0;
    }
    return 1;
}

void* load(const Pdfium& api, PdfInput& input, std::string_view password) {
    require(password.size() <= 4096 && password.find('\0') == std::string_view::npos, "error.pdf.password_format");
    Password copy{std::string(password)};
    auto* document = api.FPDF_LoadCustomDocument(&input, copy.bytes.c_str());
    if (document) return document;
    const auto code = api.FPDF_GetLastError();
    check(input.control);
    if (input.failed || code == 2) fail("error.pdf.read");
    if (code == 4) fail("error.pdf.password");
    if (code == 5) fail("error.pdf.security");
    fail("error.pdf.invalid");
}

struct Writer : FileWrite {
    HANDLE file;
    const Control& control;
    std::uint64_t written = 0;
    bool limited = false;
};

int writeBlock(FileWrite* self, const void* data, unsigned long size) noexcept {
    auto& writer = *static_cast<Writer*>(self);
    if (interrupted(writer.control)) return 0;
    if (size > maxOutput - writer.written) {
        writer.limited = true;
        return 0;
    }
    DWORD written = 0;
    if (!WriteFile(writer.file, data, size, &written, nullptr) || written != size) return 0;
    writer.written += size;
    return 1;
}

}

Pdfium::Pdfium(const Path& library, const Control& control) : lock_(pdfiumMutex, std::defer_lock) {
    require(!pdfiumActive, "error.pdf.busy");
    require(library.is_absolute(), "error.pdf.pdfium_missing");
    const auto path = fullPath(library);
    while (!lock_.try_lock_for(std::chrono::milliseconds(30))) check(control);
    check(control);
    library_ = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    require(library_ != nullptr, "error.pdf.pdfium_missing");
    try {
#define MT_PDFIUM_BIND(result, name, parameters) bindFunction(library_, name, #name);
        MT_PDFIUM_FUNCTIONS(MT_PDFIUM_BIND)
#undef MT_PDFIUM_BIND
        FPDF_InitLibrary();
        FPDF_SetSandBoxPolicy(0, 0);
        pdfiumActive = true;
    } catch (...) {
        FreeLibrary(library_);
        throw;
    }
}

Pdfium::~Pdfium() {
    FPDF_DestroyLibrary();
    FreeLibrary(library_);
    pdfiumActive = false;
}

PdfInput::PdfInput(const Path& path, const Control& operation, std::uint64_t limit)
    : FileAccess{0, readBlock, this}, file(openInput(path, limit)), control(operation) {
    length = static_cast<unsigned long>(fileSize(file.get()));
}

Document::Document(const Pdfium& api, const Source& source, const Control& control)
    : input_(source.path, control), document_(load(api, input_, source.password), api.FPDF_CloseDocument),
      count_(api.FPDF_GetPageCount(document_.get())) {
    check(control);
    require(count_ > 0, "error.pdf.invalid");
    require(count_ <= maxPages, "error.pdf.limit");
}

PdfHandle newDocument(const Pdfium& api) {
    PdfHandle document(api.FPDF_CreateNewDocument(), api.FPDF_CloseDocument);
    require(static_cast<bool>(document), "error.pdf.edit");
    return document;
}

PdfHandle loadPage(const Pdfium& api, void* doc, int index) {
    PdfHandle page(api.FPDF_LoadPage(doc, index), api.FPDF_ClosePage);
    require(static_cast<bool>(page), "error.pdf.page");
    return page;
}

PageSize pageSize(const Pdfium& api, void* page) {
    const PageSize size{api.FPDF_GetPageWidthF(page), api.FPDF_GetPageHeightF(page)};
    validateSize(size);
    return size;
}

bool encrypted(const Pdfium& api, void* doc) {
    return api.FPDF_GetSecurityHandlerRevision(doc) >= 0;
}

void plain(const Pdfium& api, void* doc) {
    require(!encrypted(api, doc), "error.pdf.encrypted");
}

void save(const Pdfium& api, void* doc, const Path& output, const Control& control) {
    check(control);
    WinHandle file(CreateFileW(output.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    require(static_cast<bool>(file), "error.pdf.write");
    Writer writer{{1, writeBlock}, file.get(), control};
    const auto saved = api.FPDF_SaveAsCopy(doc, &writer, 2);
    check(control);
    require(!writer.limited, "error.pdf.limit");
    require(saved && writer.written > 5, "error.pdf.write");
}

namespace {

int destination(const Pdfium& api, void* document, void* bookmark, int count) {
    auto* dest = api.FPDFBookmark_GetDest(document, bookmark);
    if (!dest) {
        auto* action = api.FPDFBookmark_GetAction(bookmark);
        if (action && api.FPDFAction_GetType(action) == 1) dest = api.FPDFAction_GetDest(document, action);
    }
    if (!dest) return 0;
    const int index = api.FPDFDest_GetDestPageIndex(document, dest);
    return index >= 0 && index < count ? index + 1 : 0;
}

}

std::vector<Bookmark> readBookmarks(const Pdfium& api, const Document& doc, const Control& control) {
    std::vector<Bookmark> bookmarks;
    std::vector<std::pair<void*, unsigned>> pending{{api.FPDFBookmark_GetFirstChild(doc.get(), nullptr), 0}};
    std::unordered_set<void*> visited;
    std::size_t titleBytes = 0;
    while (!pending.empty()) {
        const auto [handle, depth] = pending.back();
        pending.pop_back();
        if (!handle) continue;
        check(control);
        require(depth < 64 && visited.size() < 50000, "error.pdf.limit");
        require(visited.insert(handle).second, "error.pdf.invalid");
        auto title = metadata([&](void* buffer, unsigned long size) { return api.FPDFBookmark_GetTitle(handle, buffer, size); });
        titleBytes += title.size();
        require(titleBytes <= (16u << 20), "error.pdf.limit");
        bookmarks.push_back({destination(api, doc.get(), handle, doc.count()), depth, std::move(title)});
        pending.emplace_back(api.FPDFBookmark_GetNextSibling(doc.get(), handle), depth);
        pending.emplace_back(api.FPDFBookmark_GetFirstChild(doc.get(), handle), depth + 1);
    }
    return bookmarks;
}

}

namespace mt::pdf {
using namespace detail;

Result<Info> info(const Engines& engines, const Source& source, const Control& control) noexcept {
    return guarded<Info>(control, [&](auto& result) {
        Pdfium api(engines.pdfium, control);
        const Document doc(api, source, control);
        result.value.encrypted = encrypted(api, doc.get());
        result.value.title = metadata([&](void* buffer, unsigned long size) {
            return api.FPDF_GetMetaText(doc.get(), "Title", buffer, size);
        });
        result.value.pages.reserve(static_cast<std::size_t>(doc.count()));
        for (int index = 0; index < doc.count(); ++index) {
            report(control, "notice.pdf.reading", static_cast<std::size_t>(index), static_cast<std::size_t>(doc.count()));
            FloatSize size{};
            require(api.FPDF_GetPageSizeByIndexF(doc.get(), index, &size), "error.pdf.page");
            const PageSize points{size.width, size.height};
            validateSize(points);
            result.value.pages.push_back(points);
        }
        report(control, "notice.pdf.reading", static_cast<std::size_t>(doc.count()), static_cast<std::size_t>(doc.count()));
    });
}

Result<std::vector<Bookmark>> bookmarks(const Engines& engines, const Source& source, const Control& control) noexcept {
    return guarded<std::vector<Bookmark>>(control, [&](auto& result) {
        Pdfium api(engines.pdfium, control);
        const Document doc(api, source, control);
        result.value = readBookmarks(api, doc, control);
        report(control, "notice.pdf.reading", 1, 1);
    });
}

}
