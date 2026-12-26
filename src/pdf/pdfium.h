#pragma once

#include "detail.h"

#include <memory>
#include <mutex>

namespace mt::pdf::detail {

struct FloatSize {
    float width;
    float height;
};

struct FileAccess {
    unsigned long length;
    int (*read)(void*, unsigned long, unsigned char*, unsigned long);
    void* data;
};

struct FileWrite {
    int version;
    int (*write)(FileWrite*, const void*, unsigned long);
};

struct Pause {
    int version;
    int (*pause)(Pause*);
    void* data;
};

#define MT_PDFIUM_FUNCTIONS(X) \
    X(void, FPDF_InitLibrary, ()) \
    X(void, FPDF_DestroyLibrary, ()) \
    X(void, FPDF_SetSandBoxPolicy, (unsigned long, int)) \
    X(void*, FPDF_LoadCustomDocument, (FileAccess*, const char*)) \
    X(unsigned long, FPDF_GetLastError, ()) \
    X(void*, FPDF_CreateNewDocument, ()) \
    X(void, FPDF_CloseDocument, (void*)) \
    X(int, FPDF_GetSecurityHandlerRevision, (void*)) \
    X(unsigned long, FPDF_GetMetaText, (void*, const char*, void*, unsigned long)) \
    X(int, FPDF_GetPageCount, (void*)) \
    X(int, FPDF_GetPageSizeByIndexF, (void*, int, FloatSize*)) \
    X(void*, FPDF_LoadPage, (void*, int)) \
    X(void*, FPDFPage_New, (void*, int, double, double)) \
    X(void, FPDF_ClosePage, (void*)) \
    X(float, FPDF_GetPageWidthF, (void*)) \
    X(float, FPDF_GetPageHeightF, (void*)) \
    X(int, FPDFPage_GetRotation, (void*)) \
    X(void, FPDFPage_SetRotation, (void*, int)) \
    X(int, FPDF_DeviceToPage, (void*, int, int, int, int, int, int, int, double*, double*)) \
    X(int, FPDF_PageToDevice, (void*, int, int, int, int, int, double, double, int*, int*)) \
    X(void*, FPDFBitmap_CreateEx, (int, int, int, void*, int)) \
    X(void, FPDFBitmap_Destroy, (void*)) \
    X(int, FPDFBitmap_FillRect, (void*, int, int, int, int, unsigned long)) \
    X(int, FPDFBitmap_GetFormat, (void*)) \
    X(void*, FPDFBitmap_GetBuffer, (void*)) \
    X(int, FPDFBitmap_GetWidth, (void*)) \
    X(int, FPDFBitmap_GetHeight, (void*)) \
    X(int, FPDFBitmap_GetStride, (void*)) \
    X(int, FPDF_RenderPageBitmap_Start, (void*, void*, int, int, int, int, int, int, Pause*)) \
    X(int, FPDF_RenderPage_Continue, (void*, Pause*)) \
    X(void, FPDF_RenderPage_Close, (void*)) \
    X(void*, FPDFText_LoadPage, (void*)) \
    X(void, FPDFText_ClosePage, (void*)) \
    X(int, FPDFText_CountChars, (void*)) \
    X(unsigned int, FPDFText_GetUnicode, (void*, int)) \
    X(int, FPDFText_IsHyphen, (void*, int)) \
    X(int, FPDFText_GetCharBox, (void*, int, double*, double*, double*, double*)) \
    X(void*, FPDFBookmark_GetFirstChild, (void*, void*)) \
    X(void*, FPDFBookmark_GetNextSibling, (void*, void*)) \
    X(unsigned long, FPDFBookmark_GetTitle, (void*, void*, unsigned long)) \
    X(void*, FPDFBookmark_GetDest, (void*, void*)) \
    X(void*, FPDFBookmark_GetAction, (void*)) \
    X(unsigned long, FPDFAction_GetType, (void*)) \
    X(void*, FPDFAction_GetDest, (void*, void*)) \
    X(int, FPDFDest_GetDestPageIndex, (void*, void*)) \
    X(int, FPDF_ImportPagesByIndex, (void*, void*, const int*, unsigned long, int)) \
    X(int, FPDF_SaveAsCopy, (void*, FileWrite*, unsigned long)) \
    X(int, FPDFPage_CountObjects, (void*)) \
    X(void*, FPDFPage_GetObject, (void*, int)) \
    X(int, FPDFFormObj_CountObjects, (void*)) \
    X(void*, FPDFFormObj_GetObject, (void*, unsigned long)) \
    X(int, FPDFPageObj_GetType, (void*)) \
    X(void, FPDFPageObj_Destroy, (void*)) \
    X(void, FPDFPageObj_Transform, (void*, double, double, double, double, double, double)) \
    X(int, FPDFPageObj_GetBounds, (void*, float*, float*, float*, float*)) \
    X(int, FPDFPageObj_SetFillColor, (void*, unsigned int, unsigned int, unsigned int, unsigned int)) \
    X(int, FPDFPage_GenerateContent, (void*)) \
    X(void, FPDFPage_InsertObject, (void*, void*)) \
    X(void*, FPDFImageObj_GetBitmap, (void*)) \
    X(void*, FPDFImageObj_GetRenderedBitmap, (void*, void*, void*)) \
    X(int, FPDFImageObj_GetImagePixelSize, (void*, unsigned int*, unsigned int*)) \
    X(void*, FPDFPageObj_NewImageObj, (void*)) \
    X(int, FPDFImageObj_SetBitmap, (void**, int, void*, void*)) \
    X(int, FPDFImageObj_LoadJpegFileInline, (void**, int, void*, FileAccess*)) \
    X(void*, FPDFText_LoadFont, (void*, const uint8_t*, uint32_t, int, int)) \
    X(void, FPDFFont_Close, (void*)) \
    X(void*, FPDFPageObj_CreateTextObj, (void*, void*, float)) \
    X(int, FPDFText_SetText, (void*, const unsigned short*)) \
    X(int, FPDFTextObj_SetTextRenderMode, (void*, int))

using PdfHandle = std::unique_ptr<void, void (*)(void*)>;

class Pdfium {
public:
    Pdfium(const Path& library, const Control& control);
    ~Pdfium();
    Pdfium(const Pdfium&) = delete;
    Pdfium& operator=(const Pdfium&) = delete;

#define MT_PDFIUM_DECLARE(result, name, parameters) result (*name) parameters = nullptr;
    MT_PDFIUM_FUNCTIONS(MT_PDFIUM_DECLARE)
#undef MT_PDFIUM_DECLARE

private:
    std::unique_lock<std::timed_mutex> lock_;
    HMODULE library_ = nullptr;
};

struct PdfInput : FileAccess {
    PdfInput(const Path& path, const Control& control, std::uint64_t limit = maxInput);
    WinHandle file;
    const Control& control;
    bool failed = false;
};

class Document {
public:
    Document(const Pdfium& api, const Source& source, const Control& control);
    void* get() const noexcept { return document_.get(); }
    int count() const noexcept { return count_; }

private:
    PdfInput input_;
    PdfHandle document_;
    int count_;
};

PdfHandle newDocument(const Pdfium& api);
PdfHandle loadPage(const Pdfium& api, void* doc, int index);
PageSize pageSize(const Pdfium& api, void* page);
bool encrypted(const Pdfium& api, void* doc);
void plain(const Pdfium& api, void* doc);
void save(const Pdfium& api, void* doc, const Path& output, const Control& control);
std::vector<Bookmark> readBookmarks(const Pdfium& api, const Document& doc, const Control& control);

}
