#include "detail.h"

#include <windows.h>
#include <objbase.h>
#include <MemoryBuffer.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <new>
#include <numbers>
#include <optional>
#include <thread>

namespace mt::ocr {
namespace {

using namespace detail;
using namespace std::chrono_literals;
using winrt::Windows::Foundation::AsyncStatus;
using winrt::Windows::Globalization::Language;
using winrt::Windows::Graphics::Imaging::BitmapBufferAccessMode;
using winrt::Windows::Graphics::Imaging::BitmapPixelFormat;
using winrt::Windows::Graphics::Imaging::SoftwareBitmap;
using winrt::Windows::Media::Ocr::OcrEngine;
using winrt::Windows::Media::Ocr::OcrResult;
using Mode = mt::ocr::Language;

class MtaLifetime {
public:
    MtaLifetime() { winrt::check_hresult(CoIncrementMTAUsage(&cookie_)); }
    ~MtaLifetime() { CoDecrementMTAUsage(cookie_); }
    MtaLifetime(const MtaLifetime&) = delete;
    MtaLifetime& operator=(const MtaLifetime&) = delete;

private:
    CO_MTA_USAGE_COOKIE cookie_ = nullptr;
};

class Apartment {
public:
    Apartment() { winrt::init_apartment(winrt::apartment_type::multi_threaded); }
    ~Apartment() { winrt::uninit_apartment(); }
    Apartment(const Apartment&) = delete;
    Apartment& operator=(const Apartment&) = delete;
};

void keepMtaAlive() {
    static const MtaLifetime lifetime;
}

std::atomic<unsigned> activeJobs = 0;

class JobSlot {
public:
    JobSlot() {
        if (activeJobs.fetch_add(1, std::memory_order_relaxed) >= 2) {
            activeJobs.fetch_sub(1, std::memory_order_relaxed);
            throw Issue{"error.ocr.busy"};
        }
    }

    ~JobSlot() { activeJobs.fetch_sub(1, std::memory_order_relaxed); }
    JobSlot(const JobSlot&) = delete;
    JobSlot& operator=(const JobSlot&) = delete;
};

template<typename Value, typename Function>
class Job {
public:
    Job(std::span<const std::byte> bytes, const Control& control, Function function)
        : slot_(std::in_place), bytes_(bytes.begin(), bytes.end()), control_(control), function_(function) {}

    static void CALLBACK invoke(PTP_CALLBACK_INSTANCE, void* context) noexcept {
        const std::unique_ptr<std::shared_ptr<Job>> owner(static_cast<std::shared_ptr<Job>*>(context));
        auto& job = **owner;
        auto result = job.execute();
        std::vector<std::byte>().swap(job.bytes_);
        job.slot_.reset();
        {
            const std::lock_guard lock(job.mutex_);
            job.result_.emplace(std::move(result));
        }
        job.ready_.notify_all();
    }

    Value wait() {
        std::unique_lock lock(mutex_);
        ready_.wait_until(lock, control_.stop, control_.deadline, [&] { return result_.has_value(); });
        check(control_);
        return std::move(*result_);
    }

private:
    Value execute() noexcept {
        try {
            check(control_);
            const Apartment apartment;
            keepMtaAlive();
            check(control_);
            return function_(bytes_, control_);
        } catch (const Issue& issue) {
            return failure<Value>(issue.key);
        } catch (const std::bad_alloc&) {
            return failure<Value>("error.ocr.memory");
        } catch (const winrt::hresult_error& error) {
            return failure<Value>(error.code().value == E_OUTOFMEMORY ?
                "error.ocr.memory" : "error.ocr.engine_unavailable");
        } catch (...) {
            return failure<Value>("error.ocr.engine_unavailable");
        }
    }

    std::optional<JobSlot> slot_;
    std::vector<std::byte> bytes_;
    Control control_;
    Function function_;
    std::mutex mutex_;
    std::condition_variable_any ready_;
    std::optional<Value> result_;
};

template<typename Value, typename Function>
Value run(std::span<const std::byte> bytes, const Control& control, Function function) noexcept {
    try {
        check(control);
        using Work = Job<Value, Function>;
        const auto work = std::make_shared<Work>(bytes, control, function);
        check(control);
        auto* context = new std::shared_ptr<Work>(work);
        if (!TrySubmitThreadpoolCallback(Work::invoke, context, nullptr)) {
            delete context;
            return failure<Value>("error.ocr.engine_unavailable");
        }
        return work->wait();
    } catch (const Issue& issue) {
        return failure<Value>(issue.key);
    } catch (const std::bad_alloc&) {
        return failure<Value>("error.ocr.memory");
    } catch (...) {
        return failure<Value>("error.ocr.engine_unavailable");
    }
}

bool matches(std::string_view tag, std::string_view primary) {
    return tag == primary || (tag.starts_with(primary) && tag[primary.size()] == '-');
}

Languages readLanguages(const Control& control) {
    Languages languages;
    for (const auto& language : OcrEngine::AvailableRecognizerLanguages()) {
        check(control);
        languages.tags.push_back(winrt::to_string(language.LanguageTag()));
    }
    std::sort(languages.tags.begin(), languages.tags.end());
    check(control);
    return languages;
}

OcrEngine selectEngine(const Languages& languages, Mode mode) {
    const auto primary = mode == Mode::Russian ? "ru" : "en";
    const auto preferred = mode == Mode::Russian ? "ru-RU" : "en-US";
    bool installed = false;
    for (const auto& tag : languages.tags) {
        if (tag == preferred) {
            installed = true;
            const auto engine = OcrEngine::TryCreateFromLanguage(Language(winrt::to_hstring(tag)));
            if (engine) return engine;
        }
    }
    for (const auto& tag : languages.tags) {
        if (tag != preferred && matches(tag, primary)) {
            installed = true;
            const auto engine = OcrEngine::TryCreateFromLanguage(Language(winrt::to_hstring(tag)));
            if (engine) return engine;
        }
    }
    if (installed) throw Issue{"error.ocr.engine_unavailable"};
    throw Issue{mode == Mode::Russian ? "error.ocr.language_ru" : "error.ocr.language_en"};
}

OcrResult recognizeTile(const OcrEngine& engine, const SoftwareBitmap& bitmap, const Control& control) {
    check(control);
    try {
        const auto pending = engine.RecognizeAsync(bitmap);
        while (pending.Status() == AsyncStatus::Started) {
            try {
                check(control);
            } catch (const Issue&) {
                try { pending.Cancel(); } catch (const winrt::hresult_error&) {}
                throw;
            }
            std::this_thread::sleep_until(std::min(control.deadline, std::chrono::steady_clock::now() + 5ms));
        }
        check(control);
        return pending.GetResults();
    } catch (const winrt::hresult_error&) {
        check(control);
        throw Issue{"error.ocr.recognition_failed"};
    }
}

SoftwareBitmap tileBitmap(const Image& image, const Tile& tile, int scale, const Control& control) {
    const SoftwareBitmap bitmap(BitmapPixelFormat::Gray8, tile.width, tile.height);
    const auto buffer = bitmap.LockBuffer(BitmapBufferAccessMode::Write);
    const auto reference = buffer.CreateReference();
    const auto plane = buffer.GetPlaneDescription(0);
    std::uint8_t* pixels = nullptr;
    std::uint32_t capacity = 0;
    winrt::check_hresult(reference.as<::Windows::Foundation::IMemoryBufferByteAccess>()->GetBuffer(&pixels, &capacity));
    if (!pixels || plane.StartIndex < 0 || plane.Stride < tile.width ||
        plane.Width < tile.width || plane.Height < tile.height)
        throw Issue{"error.ocr.recognition_failed"};
    const auto size = static_cast<std::size_t>(tile.height - 1) * plane.Stride + tile.width;
    if (size + plane.StartIndex > capacity) throw Issue{"error.ocr.recognition_failed"};
    sample(image, tile, scale, {pixels + plane.StartIndex, size}, plane.Stride, control);
    return bitmap;
}

Box imageBox(const winrt::Windows::Foundation::Rect& rect, const Tile& tile, int scale, double sine, double cosine) {
    if (!std::isfinite(rect.X) || !std::isfinite(rect.Y) || !std::isfinite(rect.Width) || !std::isfinite(rect.Height))
        throw Issue{"error.ocr.recognition_failed"};
    if (rect.Width <= 0 || rect.Height <= 0) return {};
    return projectBox({rect.X, rect.Y, rect.Width, rect.Height}, tile, scale, sine, cosine);
}

bool isClipped(const Box& box, const Tile& tile, int scale, const Image& image) {
    return (tile.x > 0 && box.x * scale <= tile.x + 2) ||
        (tile.y > 0 && box.y * scale <= tile.y + 2) ||
        (tile.x + tile.width < image.width * scale && right(box) * scale >= tile.x + tile.width - 2) ||
        (tile.y + tile.height < image.height * scale && bottom(box) * scale >= tile.y + tile.height - 2);
}

bool ownsCenter(const Box& box, const Tile& tile, int scale) {
    const auto x = (box.x + box.width / 2) * scale;
    const auto y = (box.y + box.height / 2) * scale;
    return x >= tile.core.x && x < right(tile.core) && y >= tile.core.y && y < bottom(tile.core);
}

class Detections {
public:
    explicit Detections(const Image& image, int scale, const Control& control)
        : image_(image), scale_(scale), control_(control) {}

    void add(const OcrResult& result, const Tile& tile, Mode mode) {
        const auto angle = result.TextAngle();
        const double degrees = angle ? angle.Value() : 0;
        if (!std::isfinite(degrees)) throw Issue{"error.ocr.recognition_failed"};
        const double radians = degrees * (std::numbers::pi / 180);
        const double sine = std::sin(radians);
        const double cosine = std::cos(radians);
        for (const auto& line : result.Lines()) {
            check(control_);
            for (const auto& word : line.Words()) {
                check(control_);
                const auto box = imageBox(word.BoundingRect(), tile, scale_, sine, cosine);
                const auto text = word.Text();
                if (text.empty() || box.width <= 0 || box.height <= 0) continue;
                if (text.size() > maxWordBytes) throw Issue{"error.ocr.result_limit"};
                auto utf8 = winrt::to_string(text);
                bytes_ += utf8.size();
                if (utf8.size() > maxWordBytes || bytes_ > 2 * maxTextBytes || detections_.size() >= 2 * maxWords)
                    throw Issue{"error.ocr.result_limit"};
                detections_.push_back({{std::move(utf8), box}, pass_, mode,
                    isClipped(box, tile, scale_, image_), ownsCenter(box, tile, scale_)});
            }
        }
        ++pass_;
    }

    std::vector<Word> merge() {
        return mergeDetections(std::move(detections_), image_.width, image_.height, scale_, control_);
    }

private:
    const Image& image_;
    int scale_;
    const Control& control_;
    std::size_t bytes_ = 0;
    std::size_t pass_ = 0;
    std::vector<Detection> detections_;
};

Result recognizeImage(std::span<std::byte> encoded, const Options& options) {
    const auto& control = options.control;
    const auto image = decode(encoded, control);
    const int scale = options.scale ? static_cast<int>(options.scale) :
        (std::max(image.width, image.height) <= 1600 ? 2 : 1);
    const auto width = image.width * scale;
    const auto height = image.height * scale;
    if (static_cast<std::size_t>(width) * height > maxScaledPixels) throw Issue{"error.ocr.image_limit"};
    const auto languages = readLanguages(control);
    const auto primaryMode = options.language == Mode::Russian ? Mode::Russian : Mode::English;
    const auto primary = selectEngine(languages, primaryMode);
    const auto secondary = options.language == Mode::Mixed ? selectEngine(languages, Mode::Russian) : OcrEngine{nullptr};
    const int limit = static_cast<int>(std::min(2048u, OcrEngine::MaxImageDimension()));
    const auto tiles = planTiles(width, height, limit);
    Detections detections(image, scale, control);
    for (const auto& tile : tiles) {
        check(control);
        const auto bitmap = tileBitmap(image, tile, scale, control);
        detections.add(recognizeTile(primary, bitmap, control), tile, primaryMode);
        if (secondary) detections.add(recognizeTile(secondary, bitmap, control), tile, Mode::Russian);
    }
    return arrange(detections.merge(), control);
}

}

Languages installedLanguages(const Control& control) noexcept {
    return run<Languages>({}, control, [](auto, const Control& owned) { return readLanguages(owned); });
}

mt::ocr::Language readableLanguage() noexcept {
    const auto ready = installedLanguages();
    const auto has = [&](std::string_view prefix) {
        return std::ranges::any_of(ready.tags, [&](const std::string& tag) { return tag.starts_with(prefix); });
    };
    return has("ru") && has("en") ? mt::ocr::Language::Mixed : has("ru") ? mt::ocr::Language::Russian : mt::ocr::Language::English;
}

Result recognize(std::span<const std::byte> encodedImage, const Options& options) noexcept {
    try {
        check(options.control);
        if (options.scale > 3 || (options.language != Mode::English && options.language != Mode::Russian &&
            options.language != Mode::Mixed)) throw Issue{"error.ocr.invalid_options"};
        if (encodedImage.empty()) throw Issue{"error.ocr.empty_image"};
        if (encodedImage.size() > maxEncoded) throw Issue{"error.ocr.image_limit"};
    } catch (const Issue& issue) {
        return failure<Result>(issue.key);
    }
    return run<Result>(encodedImage, options.control, [mode = options.language, scale = options.scale](
        std::span<std::byte> bytes, const Control& control) {
        return recognizeImage(bytes, {mode, scale, control});
    });
}

}
