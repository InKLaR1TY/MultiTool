#include "convert/convert.h"
#include "convert/engine.h"
#include "shared/paths.h"
#include "shared/process_launch.h"
#include "shared/strings.h"
#include "test.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <future>
#include <iostream>
#include <map>
#include <objbase.h>
#include <aclapi.h>
#include <sddl.h>
#include <wincodec.h>
#include <wrl/client.h>

using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {

struct Sandbox {
    fs::path dir;

    Sandbox() {
        GUID id{};
        MT_CHECK(SUCCEEDED(CoCreateGuid(&id)));
        wchar_t name[40]{};
        MT_CHECK(StringFromGUID2(id, name, 40) != 0);
        dir = fs::current_path() / (std::wstring(L"mt тест ") + name);
        MT_CHECK(fs::create_directory(dir));
    }

    ~Sandbox() {
        std::error_code ignored;
        fs::remove_all(mt::extendedPath(dir), ignored);
    }
};

void produce(const fs::path& engine, const fs::path& output, std::wstring_view kind) {
    std::vector<std::wstring> args{L"-v", L"error", L"-nostdin", L"-filter_threads", L"1"};
    if (kind == L"audio") args.insert(args.end(), {L"-f", L"lavfi", L"-i", L"anullsrc=r=48000:cl=stereo", L"-t", L"0.35"});
    else if (kind == L"video")
        args.insert(args.end(), {L"-f", L"lavfi", L"-i", L"testsrc=size=65x49:rate=10", L"-f", L"lavfi", L"-i",
            L"anullsrc=r=48000:cl=stereo", L"-t", L"0.4", L"-pix_fmt", L"yuv444p"});
    else args.insert(args.end(), {L"-f", L"lavfi", L"-i", L"testsrc=size=64x48:rate=1", L"-frames:v", L"1", L"-threads", L"1"});
    if (output.extension() == L".avi") args.insert(args.end(), {L"-c:v", L"ffv1", L"-c:a", L"pcm_s16le"});
    if (output.extension() == L".png") args.insert(args.end(), {L"-update", L"1"});
    if (output.extension() == L".ico") args.insert(args.end(), {L"-c:v", L"png", L"-pix_fmt", L"rgba"});
    const auto filename = output.native();
    args.push_back(filename);
    const auto result = mt::convert::runEngine(engine, args, {}, 15s, [](auto line) { std::cerr << line << '\n'; });
    MT_CHECK(result.error.empty());
    MT_EQ(result.exitCode, 0UL);
}

void probeAndDecode(const fs::path& engine, const fs::path& probe, const fs::path& output, std::string_view target,
    bool videoSource) {
    MT_EQ(mt::detectFormat(output), target);
    const bool audio = target == "mp3" || target == "wav" || target == "flac" || target == "ogg" || target == "m4a";
    const bool video = target == "mp4" || target == "mov" || target == "mkv" || target == "avi" || target == "webm";
    std::string metadata;
    const auto inspect = mt::convert::runEngine(probe, {L"-v", L"error", L"-count_frames", L"-show_entries",
        L"stream=codec_type,codec_name,width,height,nb_read_frames", L"-of", L"compact", output.native()},
        {}, 10s, [&](auto line) { metadata += std::string(line) + '\n'; });
    MT_CHECK(inspect.error.empty());
    MT_EQ(inspect.exitCode, 0UL);
    MT_CHECK(metadata.find(audio ? "codec_type=audio" : "codec_type=video") != std::string::npos);
    if (video) {
        MT_EQ(metadata.find("codec_type=audio") != std::string::npos, videoSource);
        MT_CHECK(metadata.find(videoSource ? "width=66|height=50" : "width=64|height=48") != std::string::npos);
    }
    if (target == "gif" && videoSource) {
        MT_CHECK(metadata.find("nb_read_frames=1") == std::string::npos);
        MT_CHECK(metadata.find("nb_read_frames=N/A") == std::string::npos);
    }
    if (target == "mp4") {
        const auto data = mt::readFile(output).value();
        MT_CHECK(data.find("moov") < data.find("mdat"));
        MT_CHECK(metadata.find("codec_name=h264") != std::string::npos);
    }
    const auto decode = mt::convert::runEngine(engine, {L"-v", L"error", L"-xerror", L"-i", output.native(), L"-f", L"null", L"-"},
        {}, 10s, [](auto line) { std::cerr << line << '\n'; });
    MT_CHECK(decode.error.empty());
    MT_EQ(decode.exitCode, 0UL);
}

}

MT_TEST(every_advertised_pair_decodes) {
    Sandbox space;
    const auto ffmpeg = mt::findFfmpeg();
    MT_CHECK(!ffmpeg.empty());
    const auto ffprobe = ffmpeg.parent_path() / L"ffprobe.exe";
    MT_CHECK(fs::is_regular_file(ffprobe));
    const std::vector<std::string> images{"png", "jpg", "webp", "bmp", "tiff", "gif", "ico"};
    const std::vector<std::string> videos{"mp4", "mov", "mkv", "webm", "avi"};
    const std::vector<std::string> audio{"mp3", "wav", "flac", "ogg", "m4a"};
    std::map<std::string, fs::path> originals;
    for (const auto& [group, kind] : {std::pair{&images, L"image"}, {&videos, L"video"}, {&audio, L"audio"}}) {
        for (const auto& ext : *group) {
            const auto fixture = space.dir / fs::path(L"образец-" + std::wstring(ext.begin(), ext.end()) + L"." + std::wstring(ext.begin(), ext.end()));
            const auto source = space.dir / fs::path(fixture.stem().native() + L".unknown");
            produce(ffmpeg, fixture, kind);
            fs::rename(fixture, source);
            MT_EQ(mt::detectFormat(source), ext);
            originals.emplace(ext, source);
        }
    }
    std::size_t pairs = 0;
    for (const auto& [from, source] : originals) {
        std::vector<std::string> expected;
        const bool video = std::ranges::find(videos, from) != videos.end();
        if (video) {
            expected = videos;
            expected.insert(expected.end(), audio.begin(), audio.end());
            expected.push_back("gif");
        } else if (std::ranges::find(audio, from) != audio.end()) {
            expected = audio;
        } else {
            expected = images;
            std::erase(expected, "ico");
            if (from == "gif") expected.insert(expected.end(), {"mp4", "mov", "mkv", "webm"});
        }
        std::erase(expected, from);
        auto targets = mt::targetsFor({source.native()});
        std::erase_if(targets, [](const auto& id) { return id == "avif" || id == "jxl" || id == "tga" || id == "pdf"; });
        std::ranges::sort(expected);
        std::ranges::sort(targets);
        MT_EQ(targets, expected);
        for (const auto& to : targets) {
            std::cout << from << " -> " << to << std::endl;
            std::vector<mt::ConvertProgress> progress;
            const auto result = mt::convertFile(source, to, ffmpeg, {}, [&](auto value) { progress.push_back(value); });
            if (!result.errorKey.empty()) std::cerr << result.errorKey << ' ' << result.errorDetail << '\n';
            MT_CHECK(!result.output.empty());
            MT_CHECK(progress.size() >= 2);
            MT_EQ(progress.back().fraction, 1.0);
            if (video) MT_CHECK(std::ranges::any_of(progress, [](const auto& value) {
                return value.fraction && *value.fraction < 1.0;
            }));
            probeAndDecode(ffmpeg, ffprobe, result.output, to, video);
            MT_EQ(result.warningKey, "");
            ++pairs;
        }
    }
    auto batch = mt::targetsFor({originals.at("png").native(), originals.at("webm").native()});
    MT_EQ(batch, std::vector<std::string>{"gif"});
    const std::vector<std::wstring> largeBatch(500, originals.at("png").native());
    MT_EQ(mt::targetsFor(largeBatch), mt::targetsFor({originals.at("png").native()}));
    std::cout << pairs << " advertised pairs verified" << std::endl;
    MT_EQ(pairs, 110U);
}

MT_TEST(output_collisions_corrupt_inputs_and_cancellation) {
    Sandbox space;
    const auto ffmpeg = mt::findFfmpeg();
    MT_CHECK(!ffmpeg.empty());
    const auto source = space.dir / L"кириллица %d.png";
    produce(ffmpeg, source, L"image");
    const auto existing = space.dir / L"кириллица %d.bmp";
    MT_CHECK(mt::writeFileAtomic(existing, "original"));
    const auto converted = mt::convertFile(source, "BMP", {});
    MT_EQ(converted.output.filename(), fs::path(L"кириллица %d (2).bmp"));
    MT_EQ(mt::readFile(existing).value(), "original");
    MT_EQ(mt::detectFormat(converted.output), "bmp");

    const auto damaged = space.dir / L"битый.png";
    MT_CHECK(mt::writeFileAtomic(damaged, "\x89PNG\r\n\x1a\n"));
    MT_EQ(mt::convertFile(damaged, "jpg", {}).errorKey, "error.convert.wic");
    MT_EQ(mt::convertFile(damaged, "webp", ffmpeg).errorKey, "error.convert.ffmpeg");
    MT_EQ(mt::convertFile(source, "webp", {}).errorKey, "error.convert.engine_missing");
    MT_EQ(mt::convertFile(source, "../bad", ffmpeg).errorKey, "error.convert.route");
    MT_EQ(mt::convertFile(existing, "jpg", ffmpeg).errorKey, "error.convert.input");

    const auto video = space.dir / L"video.mp4";
    produce(ffmpeg, video, L"video");
    std::stop_source cancel;
    const auto cancelled = mt::convertFile(video, "gif", ffmpeg, cancel.get_token(), [&](const auto& current) {
        if (current.fraction) cancel.request_stop();
    });
    MT_CHECK(cancelled.cancelled);
    MT_CHECK(cancelled.output.empty());
    for (const auto& file : fs::directory_iterator(space.dir))
        MT_CHECK(!file.path().filename().native().starts_with(L".mt-"));
}

MT_TEST(engine_resolves_links_and_bounds_runtime) {
    const auto engine = mt::findFfmpeg();
    MT_CHECK(engine.is_absolute());
    MT_CHECK((GetFileAttributesW(engine.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) == 0);
    MT_EQ(mt::findFfmpeg(engine.native()), engine);
    MT_EQ(mt::findFfmpeg(L"fake-ffmpeg.exe"), engine);
    const auto timeout = mt::convert::runEngine(engine, {L"-v", L"error", L"-re", L"-f", L"lavfi", L"-i",
        L"color=size=16x16:rate=1", L"-f", L"null", L"-"}, {}, 100ms);
    MT_EQ(timeout.error, "timeout");
    const auto advancing = mt::convert::runEngine(engine, {L"-v", L"error", L"-progress", L"pipe:1", L"-stats_period", L"0.1",
        L"-re", L"-f", L"lavfi", L"-i", L"color=size=16x16:rate=20", L"-t", L"3", L"-f", L"null", L"-"}, {}, 1200ms);
    MT_EQ(advancing.error, "");
    MT_EQ(advancing.exitCode, 0UL);
}

MT_TEST(concurrent_conversions_reserve_distinct_output_names) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    MT_CHECK(!engine.empty());
    const auto input = space.dir / L"совпадение.png";
    produce(engine, input, L"image");
    MT_CHECK(fs::create_directory(space.dir / L"совпадение.jpg"));
    const auto convert = [&] { return mt::convertFile(input, "jpg", {}); };
    auto one = std::async(std::launch::async, convert);
    auto two = std::async(std::launch::async, convert);
    std::vector names{one.get().output, two.get().output};
    std::ranges::sort(names);
    MT_EQ(names[0].filename(), fs::path(L"совпадение (2).jpg"));
    MT_EQ(names[1].filename(), fs::path(L"совпадение (3).jpg"));
    for (const auto& name : names) MT_EQ(mt::detectFormat(name), "jpg");
}

MT_TEST(iso_container_audio_and_rf64_are_classified_from_content) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    MT_CHECK(!engine.empty());
    const auto mp4 = space.dir / L"audio.mp4";
    produce(engine, mp4, L"audio");
    MT_EQ(mt::detectFormat(mp4), "m4a");
    const auto wav = space.dir / L"rf64.wav";
    const auto result = mt::convert::runEngine(engine, {L"-v", L"error", L"-f", L"lavfi", L"-i",
        L"anullsrc=r=48000:cl=stereo", L"-t", L"0.2", L"-rf64", L"always", wav.native()}, {}, 10s);
    MT_EQ(result.exitCode, 0UL);
    MT_CHECK(result.error.empty());
    MT_CHECK(mt::readFile(wav).value().starts_with("RF64"));
    MT_EQ(mt::detectFormat(wav), "wav");
    const auto output = mt::convertFile(wav, "flac", engine);
    MT_CHECK(output.errorKey.empty());
    probeAndDecode(engine, engine.parent_path() / L"ffprobe.exe", output.output, "flac", false);
}

MT_TEST(file_action_results_do_not_touch_clipboard) {
    Sandbox space;
    const auto path = space.dir / L"файл.txt";
    MT_CHECK(mt::writeFileAtomic(path, "abc"));
    mt::ActionRegistry registry;
    mt::registerFileActions(registry);
    const mt::ActionContext context{mt::ContextKind::Files, {}, {path.native()}, nullptr};
    MT_EQ(registry.forContext(context).size(), 7U);
    MT_CHECK(registry.find("archive.create")->accepts == mt::ContextKind::Files);
    MT_EQ(registry.run("file.copy_name", context, {}).text, "файл.txt");
    MT_EQ(registry.run("file.hash", context, {}).text,
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    MT_CHECK(registry.run("file.copy_path", context, {}).text.ends_with("файл.txt"));
    MT_EQ(registry.run("file.convert", context, {}).errorKey, "error.action.params");
    MT_EQ(registry.find("file.convert")->host, "worker");
    MT_EQ(registry.find("file.open_terminal")->result, "none");
}


namespace {

void make(const fs::path& engine, std::vector<std::wstring> args, const fs::path& output) {
    args.insert(args.begin(), {L"-v", L"error", L"-nostdin", L"-y"});
    args.push_back(output.native());
    const auto result = mt::convert::runEngine(engine, args, {}, 15s, [](auto line) { std::cerr << line << '\n'; });
    MT_CHECK(result.error.empty());
    MT_EQ(result.exitCode, 0UL);
}

std::string pixels(const fs::path& engine, const fs::path& image) {
    const auto raw = image.parent_path() / L"pixels.raw";
    make(engine, {L"-i", image.native(), L"-frames:v", L"1", L"-pix_fmt", L"rgba", L"-f", L"rawvideo"}, raw);
    return mt::readFile(raw).value();
}

void transparentPng(const fs::path& engine, const fs::path& output) {
    make(engine, {L"-f", L"lavfi", L"-i", L"color=c=black@0.0:s=16x16,format=rgba", L"-frames:v", L"1", L"-update", L"1"}, output);
}

std::string probe(const fs::path& engine, const fs::path& file, const std::wstring& entries) {
    std::string text;
    const auto result = mt::convert::runEngine(engine.parent_path() / L"ffprobe.exe", {L"-v", L"error", L"-show_entries",
        entries, L"-of", L"compact", file.native()}, {}, 10s, [&](auto line) { text += std::string(line) + '\n'; });
    MT_EQ(result.exitCode, 0UL);
    return text;
}

}

MT_TEST(transparency_becomes_white_in_jpg) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto source = space.dir / L"alpha.png";
    transparentPng(engine, source);
    const auto result = mt::convertFile(source, "jpg", engine);
    MT_CHECK(result.errorKey.empty());
    MT_CHECK(static_cast<unsigned char>(pixels(engine, result.output)[0]) > 250);
}

MT_TEST(transparency_survives_png_to_gif) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto source = space.dir / L"alpha.png";
    transparentPng(engine, source);
    const auto result = mt::convertFile(source, "gif", engine);
    MT_CHECK(result.errorKey.empty());
    MT_EQ(static_cast<int>(pixels(engine, result.output)[3]), 0);
}

MT_TEST(exif_orientation_is_applied) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto plain = space.dir / L"plain.jpg";
    make(engine, {L"-f", L"lavfi", L"-i", L"testsrc=s=64x32", L"-frames:v", L"1", L"-update", L"1"}, plain);
    auto data = mt::readFile(plain).value();
    const std::string exif("\xff\xe1\0\x22" "Exif\0\0" "MM\0*\0\0\0\x08" "\0\x01" "\x01\x12\0\x03\0\0\0\x01\0\x06\0\0" "\0\0\0\0", 36);
    data.insert(2, exif);
    const auto source = space.dir / L"rotated.jpg";
    MT_CHECK(mt::writeFileAtomic(source, data));
    const auto result = mt::convertFile(source, "png", engine);
    MT_CHECK(result.errorKey.empty());
    MT_CHECK(probe(engine, result.output, L"stream=width,height").find("width=32|height=64") != std::string::npos);
}

MT_TEST(path_close_to_max_path_converts) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto length = space.dir.native().size();
    MT_CHECK(length < 200);
    const auto folder = space.dir / std::wstring(230 - length, L'x');
    MT_CHECK(fs::create_directory(folder));
    const auto source = folder / L"a.png";
    transparentPng(engine, source);
    MT_EQ(mt::convertFile(source, "bmp", engine).errorKey, "");
}

MT_TEST(audio_tags_survive) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto source = space.dir / L"song.flac";
    make(engine, {L"-f", L"lavfi", L"-i", L"sine=d=0.3", L"-metadata", L"artist=Somebody"}, source);
    const auto result = mt::convertFile(source, "mp3", engine);
    MT_CHECK(result.errorKey.empty());
    MT_CHECK(probe(engine, result.output, L"format_tags").find("Somebody") != std::string::npos);
}

namespace {

using Microsoft::WRL::ComPtr;

std::array<int, 3> pixelAt(const fs::path& engine, const fs::path& file, int x, int y, std::wstring_view time = L"0") {
    const auto raw = file.parent_path() / L"pixel.raw";
    make(engine, {L"-ss", std::wstring(time), L"-i", file.native(), L"-frames:v", L"1", L"-vf",
        L"format=rgb24,crop=1:1:" + std::to_wstring(x) + L":" + std::to_wstring(y), L"-pix_fmt", L"rgb24", L"-f", L"rawvideo"}, raw);
    const auto data = mt::readFile(raw).value();
    MT_EQ(data.size(), 3U);
    return {static_cast<unsigned char>(data[0]), static_cast<unsigned char>(data[1]), static_cast<unsigned char>(data[2])};
}

bool closeTo(const std::array<int, 3>& pixel, std::array<int, 3> expected, int tolerance = 12) {
    const bool same = std::abs(pixel[0] - expected[0]) <= tolerance && std::abs(pixel[1] - expected[1]) <= tolerance &&
        std::abs(pixel[2] - expected[2]) <= tolerance;
    if (!same) std::cerr << "pixel " << pixel[0] << ',' << pixel[1] << ',' << pixel[2] << '\n';
    return same;
}

mt::ConvertResult succeed(const fs::path& source, std::string_view target, const fs::path& engine) {
    auto result = mt::convertFile(source, target, engine);
    if (!result.errorKey.empty()) std::cerr << result.errorKey << ' ' << result.errorDetail << '\n' << (result.log ? *result.log : "");
    MT_CHECK(result.errorKey.empty() && !result.output.empty());
    return result;
}

struct WicImage {
    WICPixelFormatGUID format;
    UINT width;
    UINT height;
    std::vector<BYTE> data;
};

void writeWic(const fs::path& file, const GUID& container, const std::vector<WicImage>& frames, bool adobeRgb = false) {
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> encoder;
        MT_EQ(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)), S_OK);
        MT_EQ(factory->CreateStream(&stream), S_OK);
        MT_EQ(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE), S_OK);
        MT_EQ(factory->CreateEncoder(container, nullptr, &encoder), S_OK);
        MT_EQ(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), S_OK);
        for (auto image : frames) {
            ComPtr<IWICBitmapFrameEncode> frame;
            MT_EQ(encoder->CreateNewFrame(&frame, nullptr), S_OK);
            MT_EQ(frame->Initialize(nullptr), S_OK);
            MT_EQ(frame->SetSize(image.width, image.height), S_OK);
            auto format = image.format;
            MT_EQ(frame->SetPixelFormat(&format), S_OK);
            MT_CHECK(format == image.format);
            if (adobeRgb) {
                ComPtr<IWICColorContext> context;
                MT_EQ(factory->CreateColorContext(&context), S_OK);
                wchar_t folder[MAX_PATH]{};
                MT_CHECK(GetSystemDirectoryW(folder, MAX_PATH) != 0);
                const auto profile = fs::path(folder) / L"spool\\drivers\\color\\AdobeRGB1998.icc";
                MT_EQ(context->InitializeFromFilename(profile.c_str()), S_OK);
                IWICColorContext* contexts[] = {context.Get()};
                MT_EQ(frame->SetColorContexts(1, contexts), S_OK);
            }
            const auto size = static_cast<UINT>(image.data.size());
            MT_EQ(frame->WritePixels(image.height, size / image.height, size, image.data.data()), S_OK);
            MT_EQ(frame->Commit(), S_OK);
        }
        MT_EQ(encoder->Commit(), S_OK);
    }
    if (SUCCEEDED(apartment)) CoUninitialize();
}

WicImage solid(std::array<BYTE, 3> bgr, UINT width = 8, UINT height = 8) {
    WicImage image{GUID_WICPixelFormat24bppBGR, width, height, {}};
    for (UINT i = 0; i < width * height; ++i) image.data.insert(image.data.end(), bgr.begin(), bgr.end());
    return image;
}

fs::path systemTool(const wchar_t* name) {
    wchar_t folder[MAX_PATH]{};
    MT_CHECK(GetSystemDirectoryW(folder, MAX_PATH) != 0);
    return fs::path(folder) / name;
}

std::size_t count(std::string_view text, std::string_view word) {
    std::size_t found = 0;
    for (auto at = text.find(word); at != std::string_view::npos; at = text.find(word, at + word.size())) ++found;
    return found;
}

void transparentGif(const fs::path& engine, const fs::path& output) {
    make(engine, {L"-f", L"lavfi", L"-i",
        L"color=c=black@0.0:s=32x32:r=5:d=2,format=rgba,drawbox=x=0:y=0:w=4:h=4:c=red@1:t=fill:replace=1",
        L"-filter_complex", L"split[a][b];[a]palettegen=reserve_transparent=1[p];[b][p]paletteuse", L"-loop", L"0"}, output);
}

}

MT_TEST(transparency_becomes_white_in_every_opaque_target) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto png = space.dir / L"alpha.png";
    transparentPng(engine, png);
    MT_CHECK(closeTo(pixelAt(engine, succeed(png, "bmp", {}).output, 8, 8), {255, 255, 255}));
    const auto webp = succeed(png, "webp", engine).output;
    MT_EQ(static_cast<int>(pixels(engine, webp)[3]), 0);
    for (const auto target : {"jpg", "bmp"}) MT_CHECK(closeTo(pixelAt(engine, succeed(webp, target, engine).output, 8, 8), {255, 255, 255}));
    const auto gif = space.dir / L"clear.gif";
    transparentGif(engine, gif);
    MT_CHECK(closeTo(pixelAt(engine, succeed(gif, "mp4", engine).output, 16, 24), {255, 255, 255}));
    const auto webm = space.dir / L"alpha.webm";
    make(engine, {L"-f", L"lavfi", L"-i", L"color=c=black@0.0:s=32x32:r=10,format=yuva420p", L"-t", L"1", L"-c:v", L"libvpx-vp9"}, webm);
    MT_CHECK(closeTo(pixelAt(engine, succeed(webm, "mp4", engine).output, 16, 16), {255, 255, 255}));
}

MT_TEST(half_transparent_pixels_blend_with_white) {
    Sandbox space;
    const auto source = space.dir / L"half.png";
    WicImage image{GUID_WICPixelFormat32bppBGRA, 8, 8, {}};
    for (int i = 0; i < 64; ++i) image.data.insert(image.data.end(), {0, 0, 255, 128});
    writeWic(source, GUID_ContainerFormatPng, {image});
    MT_CHECK(closeTo(pixelAt(mt::findFfmpeg(), succeed(source, "jpg", {}).output, 4, 4), {255, 127, 127}, 6));
}

MT_TEST(every_exif_orientation_maps_corners) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto plain = space.dir / L"corners.jpg";
    make(engine, {L"-f", L"lavfi", L"-i", L"color=white:s=64x32,format=rgb24,drawbox=0:0:32:16:red:fill,"
        L"drawbox=32:0:32:16:lime:fill,drawbox=0:16:32:16:blue:fill", L"-frames:v", L"1", L"-update", L"1", L"-q:v", L"1",
        L"-pix_fmt", L"yuvj444p"}, plain);
    const auto original = mt::readFile(plain).value();
    const std::array<int, 3> red{255, 0, 0}, green{0, 255, 0}, blue{0, 0, 255}, white{255, 255, 255};
    const std::pair<std::array<int, 3>, std::array<int, 3>> corners[] = {
        {red, green}, {green, red}, {white, blue}, {blue, white}, {red, blue}, {blue, red}, {white, green}, {green, white}};
    for (int orientation = 1; orientation <= 8; ++orientation) {
        std::string exif("\xff\xe1\0\x22" "Exif\0\0" "MM\0*\0\0\0\x08" "\0\x01" "\x01\x12\0\x03\0\0\0\x01\0\x06\0\0" "\0\0\0\0", 36);
        exif[29] = static_cast<char>(orientation);
        auto data = original;
        data.insert(2, exif);
        const auto source = space.dir / (L"o" + std::to_wstring(orientation) + L".jpg");
        MT_CHECK(mt::writeFileAtomic(source, data));
        const auto output = succeed(source, "png", {}).output;
        const int width = orientation < 5 ? 64 : 32;
        std::cout << "orientation " << orientation << std::endl;
        MT_CHECK(closeTo(pixelAt(engine, output, 6, 6), corners[orientation - 1].first, 25));
        MT_CHECK(closeTo(pixelAt(engine, output, width - 6, 6), corners[orientation - 1].second, 25));
    }
}

MT_TEST(paths_beyond_max_path_convert) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    auto folder = mt::extendedPath(space.dir);
    for (int i = 0; i < 3; ++i) {
        folder /= std::wstring(100, L'x');
        MT_CHECK(fs::create_directory(folder));
    }
    const auto seed = space.dir / L"a.png", video = space.dir / L"v.mp4";
    transparentPng(engine, seed);
    produce(engine, video, L"video");
    fs::copy_file(seed, folder / L"a.png");
    fs::copy_file(video, folder / L"v.mp4");
    const auto shown = fs::path(folder.native().substr(4));
    for (const auto target : {"bmp", "webp"}) {
        const auto output = succeed(shown / L"a.png", target, engine).output;
        MT_CHECK(!output.native().starts_with(L"\\\\?\\"));
        MT_CHECK(output.native().size() > 300);
        MT_EQ(mt::detectFormat(output), target);
    }
    for (const auto target : {"gif", "mkv", "mp3"}) MT_EQ(mt::detectFormat(succeed(shown / L"v.mp4", target, engine).output), target);
}

MT_TEST(audio_tags_and_cover_survive_between_formats) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto song = space.dir / L"song.mp3";
    make(engine, {L"-f", L"lavfi", L"-i", L"sine=d=1", L"-f", L"lavfi", L"-i", L"color=blue:s=32x32", L"-map", L"0", L"-map", L"1",
        L"-frames:v", L"1", L"-c:v", L"mjpeg", L"-disposition:v", L"attached_pic", L"-metadata", L"artist=Somebody"}, song);
    for (const auto target : {"m4a", "flac"}) {
        const auto output = succeed(song, target, engine);
        const auto info = probe(engine, output.output, L"format_tags:stream_disposition=attached_pic");
        MT_CHECK(info.find("Somebody") != std::string::npos);
        MT_CHECK(info.find("attached_pic=1") != std::string::npos);
        MT_EQ(output.warningKey, "");
    }
    const auto ogg = succeed(song, "ogg", engine).output;
    MT_CHECK(probe(engine, ogg, L"stream_tags").find("Somebody") != std::string::npos);
    const auto renamed = space.dir / L"second.ogg";
    fs::rename(ogg, renamed);
    MT_CHECK(probe(engine, succeed(renamed, "mp3", engine).output, L"format_tags").find("Somebody") != std::string::npos);
}

MT_TEST(hdr_video_is_tone_mapped) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    for (const auto* transfer : {L"smpte2084", L"arib-std-b67"}) {
        const auto source = space.dir / (std::wstring(transfer) + L".mkv");
        make(engine, {L"-f", L"lavfi", L"-i", L"color=c=0x808080:s=64x64:r=10", L"-t", L"1", L"-vf",
            std::wstring(L"format=yuv420p10le,setparams=color_primaries=bt2020:color_trc=") + transfer + L":colorspace=bt2020nc",
            L"-c:v", L"libx265", L"-x265-params", L"log-level=0"}, source);
        MT_CHECK(probe(engine, source, L"stream=color_transfer").find(transfer[0] == L's' ? "smpte2084" : "arib-std-b67") != std::string::npos);
        const auto output = succeed(source, "mp4", engine);
        MT_EQ(output.warningKey, "");
        const auto info = probe(engine, output.output, L"stream=color_transfer,pix_fmt");
        MT_CHECK(info.find("pix_fmt=yuv420p|") != std::string::npos);
        MT_CHECK(info.find("color_transfer=bt709") != std::string::npos);
        const auto gray = pixelAt(engine, output.output, 32, 32);
        MT_CHECK(std::abs(gray[0] - gray[1]) < 8 && gray[0] > 20);
        if (transfer[0] == L's') MT_CHECK(gray[0] > 135 || gray[0] < 121);
        succeed(source, "gif", engine);
    }
}

MT_TEST(animated_gif_stays_animated_in_webp) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto source = space.dir / L"moving.gif";
    make(engine, {L"-f", L"lavfi", L"-i", L"testsrc=s=64x64:r=5:d=2"}, source);
    const auto output = succeed(source, "webp", engine).output;
    MT_CHECK(count(mt::readFile(output).value(), "ANMF") >= 5);
    MT_EQ(mt::convertFile(output, "png", engine).errorKey, "error.convert.animated_webp");
}

MT_TEST(tiff_pages_become_numbered_files) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto source = space.dir / L"скан.tiff";
    writeWic(source, GUID_ContainerFormatTiff, {solid({0, 0, 255}), solid({0, 255, 0}), solid({255, 0, 0})});
    MT_CHECK(mt::writeFileAtomic(space.dir / L"скан-2.png", "taken"));
    const auto png = succeed(source, "png", {});
    MT_EQ(png.output.filename(), fs::path(L"скан-1.png"));
    MT_EQ(png.morePages.size(), 2U);
    MT_EQ(png.morePages[0].filename(), fs::path(L"скан-2 (2).png"));
    MT_CHECK(closeTo(pixelAt(engine, png.output, 4, 4), {255, 0, 0}));
    MT_CHECK(closeTo(pixelAt(engine, png.morePages[0], 4, 4), {0, 255, 0}));
    MT_CHECK(closeTo(pixelAt(engine, png.morePages[1], 4, 4), {0, 0, 255}));
    MT_EQ(succeed(source, "webp", engine).morePages.size(), 2U);
}

MT_TEST(truncated_and_damaged_media_are_told_apart) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto whole = space.dir / L"whole.mp4";
    make(engine, {L"-f", L"lavfi", L"-i", L"testsrc2=s=320x240:r=10", L"-f", L"lavfi", L"-i", L"sine", L"-t", L"10",
        L"-pix_fmt", L"yuv420p", L"-g", L"10", L"-movflags", L"+faststart"}, whole);
    const auto data = mt::readFile(whole).value();
    const auto cut = space.dir / L"cut.mp4";
    MT_CHECK(mt::writeFileAtomic(cut, std::string_view(data).substr(0, data.size() / 2)));
    for (const auto target : {"mkv", "mp3"}) {
        const auto result = succeed(cut, target, engine);
        MT_EQ(result.warningKey, "worker.warning.short");
        MT_CHECK(result.warningDetail.ends_with(" / 0:10"));
        MT_CHECK(result.log && !result.log->empty());
    }
    MT_EQ(succeed(whole, "mkv", engine).warningKey, "");

    auto scratched = data;
    for (std::size_t i = 0; i < 400; ++i) scratched[scratched.size() / 2 + i] = static_cast<char>(i * 37);
    const auto damaged = space.dir / L"damaged.mp4";
    MT_CHECK(mt::writeFileAtomic(damaged, scratched));
    succeed(damaged, "mkv", engine);

    const auto uneven = space.dir / L"uneven.mkv";
    make(engine, {L"-f", L"lavfi", L"-i", L"testsrc=s=64x64:r=10:d=8", L"-f", L"lavfi", L"-i", L"sine=d=2"}, uneven);
    MT_EQ(succeed(uneven, "mp3", engine).warningKey, "");
}

MT_TEST(missing_tracks_have_a_clear_message) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto silent = space.dir / L"silent.mp4";
    make(engine, {L"-f", L"lavfi", L"-i", L"testsrc=s=64x64:r=10:d=1"}, silent);
    MT_EQ(mt::convertFile(silent, "mp3", engine).errorKey, "error.convert.no_audio");
    MT_EQ(mt::convertFile(space.dir / L"нет.png", "jpg", engine).errorKey, "error.convert.missing");
}

MT_TEST(all_audio_tracks_are_kept_with_language) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto source = space.dir / L"tracks.mkv";
    make(engine, {L"-f", L"lavfi", L"-i", L"testsrc=s=64x64:r=10:d=1", L"-f", L"lavfi", L"-i", L"sine=d=1", L"-map", L"0", L"-map", L"1",
        L"-map", L"1", L"-metadata:s:a:0", L"language=rus", L"-metadata:s:a:1", L"language=eng", L"-metadata", L"location=secret"}, source);
    for (const auto target : {"mp4", "mov"}) {
        const auto info = probe(engine, succeed(source, target, engine).output, L"stream=codec_type:stream_tags=language:format_tags");
        MT_EQ(count(info, "codec_type=audio"), 2U);
        MT_CHECK(info.find("rus") != std::string::npos && info.find("eng") != std::string::npos);
        MT_CHECK(info.find("secret") == std::string::npos);
    }
}

MT_TEST(icon_uses_its_largest_picture) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto source = space.dir / L"icon.ico";
    make(engine, {L"-f", L"lavfi", L"-i", L"color=red:s=16x16,format=rgba", L"-f", L"lavfi", L"-i", L"color=blue:s=64x64,format=rgba",
        L"-map", L"0", L"-map", L"1", L"-frames:v", L"1", L"-c:v", L"png"}, source);
    MT_CHECK(probe(engine, succeed(source, "png", {}).output, L"stream=width").find("width=64") != std::string::npos);
}

MT_TEST(deep_cmyk_and_profiled_images_are_converted) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto deep = space.dir / L"deep.tiff";
    WicImage gray{GUID_WICPixelFormat48bppRGB, 4, 4, {}};
    for (int i = 0; i < 48; ++i) gray.data.insert(gray.data.end(), {0x34, 0x12});
    writeWic(deep, GUID_ContainerFormatTiff, {gray});
    const auto png = succeed(deep, "png", {}).output;
    MT_CHECK(probe(engine, png, L"stream=pix_fmt").find("rgb48") != std::string::npos);
    succeed(deep, "jpg", {});

    const auto cmyk = space.dir / L"cmyk.tiff";
    WicImage cyan{GUID_WICPixelFormat32bppCMYK, 4, 4, {}};
    for (int i = 0; i < 16; ++i) cyan.data.insert(cyan.data.end(), {255, 0, 0, 0});
    writeWic(cmyk, GUID_ContainerFormatTiff, {cyan});
    const auto converted = pixelAt(engine, succeed(cmyk, "png", {}).output, 2, 2);
    MT_CHECK(converted[0] < 60 && converted[1] > 120 && converted[2] > 180);

    wchar_t folder[MAX_PATH]{};
    MT_CHECK(GetSystemDirectoryW(folder, MAX_PATH) != 0);
    if (!fs::exists(fs::path(folder) / L"spool\\drivers\\color\\AdobeRGB1998.icc")) {
        std::cout << "AdobeRGB1998.icc is absent, profile check skipped" << std::endl;
        return;
    }
    const auto profiled = space.dir / L"adobe.png";
    writeWic(profiled, GUID_ContainerFormatPng, {solid({100, 200, 100})}, true);
    const auto mapped = pixelAt(engine, succeed(profiled, "bmp", {}).output, 4, 4);
    MT_CHECK(mapped[0] < 80 && std::abs(mapped[1] - 200) < 15);
}

MT_TEST(mp3_after_padding_is_detected) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto source = space.dir / L"plain.mp3";
    make(engine, {L"-f", L"lavfi", L"-i", L"sine=d=1", L"-id3v2_version", L"0", L"-write_xing", L"0"}, source);
    const auto frames = mt::readFile(source).value();
    MT_EQ(mt::detectFormat(source), "mp3");
    const auto padded = space.dir / L"padded.bin";
    MT_CHECK(mt::writeFileAtomic(padded, std::string("ID3\x04\0\0\0\0\0\0", 10) + std::string(3000, '\0') + frames));
    MT_EQ(mt::detectFormat(padded), "mp3");
    MT_CHECK(mt::writeFileAtomic(padded, std::string(5000, '\0') + frames));
    MT_EQ(mt::detectFormat(padded), "mp3");
    MT_CHECK(mt::writeFileAtomic(padded, std::string("ID3\x04\0\0\0\0\0\0", 10) + std::string(3000, '\xff')));
    MT_EQ(mt::detectFormat(padded), "");
}

MT_TEST(configured_engine_is_verified_once_and_reported) {
    const auto found = mt::chooseFfmpeg(L"");
    MT_CHECK(!found.path.empty() && !found.configuredRejected);
    wchar_t folder[MAX_PATH]{};
    MT_CHECK(GetSystemDirectoryW(folder, MAX_PATH) != 0);
    for (const auto& wrong : {fs::path(folder) / L"where.exe", fs::path(L"C:\\missing\\ffmpeg.exe")}) {
        const auto choice = mt::chooseFfmpeg(wrong.native());
        MT_EQ(choice.path, found.path);
        MT_CHECK(choice.configuredRejected);
    }
    MT_CHECK(!mt::chooseFfmpeg(found.path.native()).configuredRejected);
}

MT_TEST(temporary_files_of_dead_processes_are_removed) {
    Sandbox space;
    const auto markers = mt::localDataDir() / L"converting";
    std::string detail;
    mt::convert::TempFile mine;
    MT_CHECK(mine.create(space.dir, L"png", detail));
    const auto dead = mt::launchProcess(systemTool(L"where.exe"), {L"/?"}, &detail, {}, CREATE_NO_WINDOW);
    MT_CHECK(dead);
    MT_EQ(WaitForSingleObject(dead.get(), 5000), WAIT_OBJECT_0);
    const auto id = std::to_wstring(GetProcessId(dead.get()));
    const auto abandoned = space.dir / (L".mt-" + id + L"-1.mp4"), foreign = space.dir / L"чужой.mp4";
    MT_CHECK(mt::writeFileAtomic(abandoned, "x") && mt::writeFileAtomic(foreign, "x"));
    MT_CHECK(mt::writeFileAtomic(markers / (id + L"-1"), mt::wideToUtf8(abandoned.native()).value()));
    MT_CHECK(mt::writeFileAtomic(markers / (id + L"-2"), mt::wideToUtf8(foreign.native()).value()));
    mt::removeAbandonedTempFiles();
    MT_CHECK(!fs::exists(abandoned));
    MT_CHECK(fs::exists(foreign));
    MT_CHECK(fs::exists(mine.path()));
    MT_CHECK(!fs::exists(markers / (id + L"-1")));
}

MT_TEST(settings_choose_destination_and_job_params_win) {
    const auto settings = mt::parseJson(R"({"converter":{"destination":"folder","folder":"D:\\Out","rememberFormat":false},
        "actionParams":{"file.convert":{"to":"webp"}}})").value();
    const auto usual = mt::convertOptions(settings, {});
    MT_EQ(usual.target, "webp");
    MT_EQ(usual.folder->native(), L"D:\\Out");
    MT_CHECK(!usual.rememberFormat);
    const auto job = mt::convertOptions(settings, mt::Json::Object{{"to", "PNG"}, {"destination", "adjacent"}});
    MT_EQ(job.target, "png");
    MT_CHECK(!job.folder);
    MT_EQ(mt::convertOptions(settings, mt::Json::Object{{"folder", "E:\\Mine"}}).folder->native(), L"E:\\Mine");
    const auto defaults = mt::convertOptions({}, mt::Json::Object{{"to", "png"}});
    MT_CHECK(!defaults.folder && defaults.rememberFormat);
}

MT_TEST(destination_folder_is_used_and_its_problems_are_named) {
    Sandbox space;
    const auto engine = mt::findFfmpeg();
    const auto source = space.dir / L"рисунок.png";
    transparentPng(engine, source);
    const auto folder = space.dir / L"готовые файлы";
    const auto into = [&](const fs::path& destination, std::string_view target) {
        return mt::convertFile(source, target, engine, {}, {}, destination);
    };
    MT_EQ(into(folder, "jpg").errorKey, "error.convert.folder_missing");
    MT_EQ(into({}, "jpg").errorKey, "error.convert.folder_missing");
    MT_EQ(into(L"relative", "jpg").errorKey, "error.convert.folder_missing");
    MT_CHECK(fs::create_directory(folder));
    MT_EQ(into(folder, "jpg").output, folder / L"рисунок.jpg");
    MT_EQ(into(folder, "webp").output, folder / L"рисунок.webp");
    MT_CHECK(!fs::exists(space.dir / L"рисунок.jpg"));

    const auto protect = [&](const wchar_t* rules) {
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        MT_CHECK(ConvertStringSecurityDescriptorToSecurityDescriptorW(rules, SDDL_REVISION_1, &descriptor, nullptr));
        const bool applied = SetFileSecurityW(folder.c_str(), DACL_SECURITY_INFORMATION, descriptor) != FALSE;
        LocalFree(descriptor);
        MT_CHECK(applied);
    };
    protect(L"D:P(A;OICI;GRGX;;;WD)");
    const auto denied = into(folder, "bmp");
    protect(L"D:P(A;OICI;FA;;;WD)");
    MT_EQ(denied.errorKey, "error.convert.folder_access");
}

MT_TEST(last_target_is_offered_for_the_same_source_type) {
    Sandbox space;
    const auto png = space.dir / L"a.png", bmp = space.dir / L"b.bmp";
    writeWic(png, GUID_ContainerFormatPng, {solid({1, 2, 3})});
    writeWic(bmp, GUID_ContainerFormatBmp, {solid({1, 2, 3})});
    MT_CHECK(mt::rememberTarget("png", "tiff") && mt::rememberTarget("bmp", "nonsense"));
    MT_EQ(mt::targetChoices({png.native(), png.native()}).preferred, "tiff");
    MT_EQ(mt::targetChoices({bmp.native()}).preferred, "");
    MT_EQ(mt::targetChoices({png.native(), bmp.native()}).preferred, "");
    MT_EQ(mt::targetChoices({png.native()}).targets, mt::targetsFor({png.native()}));
}
