#include "ocr/ocr.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <iostream>
#include <thread>

namespace {

using namespace mt::ocr;
using namespace std::chrono_literals;

struct Caption {
    int x;
    int y;
    std::wstring_view text;
};

class Canvas {
public:
    Canvas(int width, int height, int fontSize) {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        dc_ = CreateCompatibleDC(nullptr);
        if (!dc_) return;
        bitmap_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &pixels_, nullptr, 0);
        font_ = CreateFontW(-fontSize, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        if (!bitmap_ || !font_) return;
        oldBitmap_ = SelectObject(dc_, bitmap_);
        oldFont_ = SelectObject(dc_, font_);
        if (!oldBitmap_ || !oldFont_) return;
        ready_ = PatBlt(dc_, 0, 0, width, height, WHITENESS) &&
            SetTextColor(dc_, RGB(0, 0, 0)) != CLR_INVALID && SetBkMode(dc_, TRANSPARENT);
        stride_ = static_cast<std::size_t>(width) * 4;
        header_ = info.bmiHeader;
    }

    ~Canvas() {
        if (oldFont_) SelectObject(dc_, oldFont_);
        if (oldBitmap_) SelectObject(dc_, oldBitmap_);
        if (font_) DeleteObject(font_);
        if (bitmap_) DeleteObject(bitmap_);
        if (dc_) DeleteDC(dc_);
    }

    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    std::vector<std::byte> draw(std::span<const Caption> captions) {
        if (!ready_) return {};
        for (const auto& caption : captions) {
            if (!TextOutW(dc_, caption.x, caption.y, caption.text.data(), static_cast<int>(caption.text.size())))
                return {};
        }
        if (!GdiFlush()) return {};
        const auto bytes = stride_ * static_cast<std::size_t>(-header_.biHeight);
        BITMAPFILEHEADER file{};
        file.bfType = 0x4d42;
        file.bfOffBits = sizeof(file) + sizeof(header_);
        file.bfSize = file.bfOffBits + static_cast<DWORD>(bytes);
        std::vector<std::byte> bmp(file.bfSize);
        std::memcpy(bmp.data(), &file, sizeof(file));
        std::memcpy(bmp.data() + sizeof(file), &header_, sizeof(header_));
        std::memcpy(bmp.data() + file.bfOffBits, pixels_, bytes);
        return bmp;
    }

private:
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HFONT font_ = nullptr;
    HGDIOBJ oldBitmap_ = nullptr;
    HGDIOBJ oldFont_ = nullptr;
    void* pixels_ = nullptr;
    BITMAPINFOHEADER header_{};
    std::size_t stride_ = 0;
    bool ready_ = false;
};

bool contains(const Languages& languages, std::string_view tag) {
    return std::ranges::any_of(languages.tags, [&](std::string_view value) {
        return value == tag || (value.starts_with(tag) && value[tag.size()] == '-');
    });
}

Options options(Language language) {
    Options result;
    result.language = language;
    result.control.deadline = std::chrono::steady_clock::now() + 12s;
    return result;
}

bool expectWords(const Result& result, std::string_view scenario, std::span<const std::string_view> expected) {
    if (!result.errorKey.empty()) {
        std::cerr << "FAIL " << scenario << ": " << result.errorKey << '\n';
        return false;
    }
    for (const auto text : expected) {
        if (std::ranges::count(result.words, text, &Word::text) != 1) {
            std::cerr << "FAIL " << scenario << ": expected one occurrence of " << text << ", got "
                << result.text << '\n';
            for (const auto& word : result.words)
                std::cerr << word.text << " (" << word.box.x << ", " << word.box.y << ", " << word.box.width
                    << ", " << word.box.height << ")\n";
            return false;
        }
    }
    std::cout << "PASS " << scenario << '\n';
    return true;
}

bool english() {
    const Caption small[] = {{14, 16, L"Small text"}};
    constexpr std::string_view words[] = {"Small", "text"};
    const auto image = Canvas(220, 65, 14).draw(small);
    if (!expectWords(recognize(image, options(Language::English)), "ocr_engine_en_small", words)) return false;

    const Caption tiled[] = {{20, 20, L"LEFT"}, {1870, 20, L"SEAM"}, {3560, 20, L"RIGHT"}};
    constexpr std::string_view tiledWords[] = {"LEFT", "SEAM", "RIGHT"};
    const auto wide = Canvas(3800, 180, 38).draw(tiled);
    const auto result = recognize(wide, options(Language::English));
    if (!expectWords(result, "ocr_engine_en_tiled", tiledWords)) return false;
    const auto rightWord = std::ranges::find(result.words, "RIGHT", &Word::text);
    if (rightWord == result.words.end() || rightWord->box.x < 3555 || rightWord->box.x > 3580 ||
        rightWord->box.y < 15 || rightWord->box.y > 60) {
        std::cerr << "FAIL ocr_engine_en_box: expected source image coordinates\n";
        return false;
    }
    std::cout << "PASS ocr_engine_en_box\n";
    return true;
}

bool russian() {
    const Caption captions[] = {{14, 20, L"Привет мир"}};
    constexpr std::string_view words[] = {"Привет", "мир"};
    const auto image = Canvas(300, 82, 30).draw(captions);
    return expectWords(recognize(image, options(Language::Russian)), "ocr_engine_ru", words);
}

bool mixed() {
    const Caption captions[] = {{18, 18, L"Hello Привет 123"}};
    constexpr std::string_view words[] = {"Hello", "Привет", "123"};
    const auto image = Canvas(400, 100, 35).draw(captions);
    return expectWords(recognize(image, options(Language::Mixed)), "ocr_engine_mixed", words);
}

bool interrupted() {
    const Caption captions[] = {{18, 18, L"Text recognition"}};
    const auto image = Canvas(3000, 2200, 30).draw(captions);
    auto expiry = options(Language::English);
    expiry.scale = 2;
    expiry.control.deadline = std::chrono::steady_clock::now() + 2ms;
    const auto timedOut = recognize(image, expiry);
    if (timedOut.errorKey != "error.ocr.deadline" || !timedOut.words.empty()) {
        std::cerr << "FAIL ocr_engine_deadline: " << timedOut.errorKey << '\n';
        return false;
    }
    std::cout << "PASS ocr_engine_deadline\n";
    std::stop_source stop;
    const std::jthread cancel([&] {
        std::this_thread::sleep_for(2ms);
        stop.request_stop();
    });
    auto cancelled = options(Language::English);
    cancelled.scale = 2;
    cancelled.control.stop = stop.get_token();
    const auto stopped = recognize(image, cancelled);
    if (stopped.errorKey != "error.ocr.cancelled" || !stopped.words.empty()) {
        std::cerr << "FAIL ocr_engine_cancel: " << stopped.errorKey << '\n';
        return false;
    }
    std::cout << "PASS ocr_engine_cancel\n";
    return true;
}

int run(std::string_view language, const Languages& installed) {
    const bool missingEnglish = language != "ru" && !contains(installed, "en");
    const bool missingRussian = (language == "ru" || language == "mixed") && !contains(installed, "ru");
    if (missingEnglish || missingRussian) {
        const auto mode = language == "mixed" ? Language::Mixed :
            language == "ru" ? Language::Russian : Language::English;
        const auto image = Canvas(60, 60, 24).draw({});
        const auto result = recognize(image, options(mode));
        const auto expected = missingEnglish ? "error.ocr.language_en" : "error.ocr.language_ru";
        if (result.errorKey != expected) {
            std::cerr << "FAIL missing OCR language: expected " << expected << ", got " << result.errorKey << '\n';
            return 1;
        }
        std::cout << "skipped: Windows.Media.Ocr " << language << " (" << expected << ")\n";
        return 77;
    }
    const bool passed = language == "control" ? interrupted() :
        language == "en" ? english() : language == "ru" ? russian() : mixed();
    return passed ? 0 : 1;
}

}

int main(int argc, char** argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    const auto installed = installedLanguages();
    if (!installed.errorKey.empty()) {
        std::cerr << "FAIL ocr_engine_languages: " << installed.errorKey << '\n';
        return 1;
    }
    if (argc == 2) {
        const std::string_view language = argv[1];
        if (language == "en" || language == "ru" || language == "mixed" || language == "control")
            return run(language, installed);
        return 1;
    }
    bool passed = true;
    bool skipped = true;
    for (const auto language : {"en", "ru", "mixed", "control"}) {
        const int result = run(language, installed);
        passed = passed && (result == 0 || result == 77);
        skipped = skipped && result == 77;
    }
    return passed ? (skipped ? 77 : 0) : 1;
}
