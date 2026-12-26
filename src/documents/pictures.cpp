#include "write.h"

#include <windows.h>
#include <objidl.h>
#include <shlwapi.h>
#include <wrl/client.h>
namespace Gdiplus { using std::max; using std::min; }
#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace mt::documents {
namespace {

using Microsoft::WRL::ComPtr;

class Session {
public:
    Session() {
        const Gdiplus::GdiplusStartupInput input;
        ready_ = Gdiplus::GdiplusStartup(&token_, &input, nullptr) == Gdiplus::Ok;
    }
    ~Session() { if (ready_) Gdiplus::GdiplusShutdown(token_); }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    bool ready() const { return ready_; }

private:
    ULONG_PTR token_ = 0;
    bool ready_ = false;
};

}

Result<Picture> browserPicture(const Picture& picture) {
    if (picture.type != "image/emf" && picture.type != "image/wmf" && picture.type != "image/tiff") return picture;
    const Error broken{"error.documents.picture", picture.name};
    const Session session;
    if (!session.ready() || picture.bytes.size() > UINT_MAX) return broken;
    ComPtr<IStream> input, output;
    input.Attach(SHCreateMemStream(picture.bytes.data(), static_cast<UINT>(picture.bytes.size())));
    if (!input || FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &output))) return broken;
    const std::unique_ptr<Gdiplus::Image> image(Gdiplus::Image::FromStream(input.Get()));
    if (!image || image->GetLastStatus() != Gdiplus::Ok) return broken;
    const double width = image->GetWidth(), height = image->GetHeight();
    if (width < 1 || height < 1) return broken;
    const double grow = picture.type == "image/tiff" ? 1 : 3;
    const double scale = std::min({grow, 6000 / width, 6000 / height});
    const int pixelsWide = std::max(1, static_cast<int>(std::lround(width * scale))), pixelsHigh = std::max(1, static_cast<int>(std::lround(height * scale)));
    Gdiplus::Bitmap bitmap(pixelsWide, pixelsHigh, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics canvas(&bitmap);
        canvas.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        canvas.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        if (canvas.DrawImage(image.get(), 0, 0, pixelsWide, pixelsHigh) != Gdiplus::Ok) return broken;
    }
    constexpr CLSID png{0x557CF406, 0x1A04, 0x11D3, {0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E}};
    if (bitmap.Save(output.Get(), &png, nullptr) != Gdiplus::Ok) return broken;
    STATSTG state{};
    HGLOBAL memory = nullptr;
    if (FAILED(output->Stat(&state, STATFLAG_NONAME)) || FAILED(GetHGlobalFromStream(output.Get(), &memory))) return broken;
    const auto* bytes = static_cast<const std::uint8_t*>(GlobalLock(memory));
    if (!bytes) return broken;
    Picture result{picture.name, "image/png", formats::Bytes(bytes, bytes + state.cbSize.QuadPart)};
    GlobalUnlock(memory);
    return result;
}

}
