#include "engine.h"
#include "formats.h"
#include "shared/strings.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <deque>

namespace mt::convert {
namespace {

using Arguments = std::vector<std::wstring>;

constexpr std::wstring_view gifFilters = L"fps=15,scale='min(720,iw)':-1:flags=lanczos";
constexpr std::wstring_view whiteBackground =
    L"format=rgba,split[front][area];[area]drawbox=c=white:t=fill:replace=1[back];[back][front]overlay=format=rgb";

struct MediaInfo {
    double duration = 0.0;
    bool estimated = false;
    bool video = false;
    bool alpha = false;
    bool hiddenAlpha = false;
    unsigned audioTracks = 0;
    std::string transfer;
    std::string videoCodec;
    std::wstring cover;
    std::string coverCodec;
};

double number(std::string_view text) {
    double value = 0.0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && std::isfinite(value) ? value : 0.0;
}

std::string_view trimmed(std::string_view text) {
    const auto start = text.find_first_not_of(' ');
    return start == std::string_view::npos ? std::string_view{} : text.substr(start);
}

bool isProgress(std::string_view line) {
    const auto equal = line.find('=');
    return equal != 0 && equal != std::string_view::npos && std::ranges::all_of(line.substr(0, equal), [](char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
    });
}

std::string clock(double seconds) {
    const auto total = static_cast<long long>(std::max(0.0, seconds));
    const auto two = [](long long value) { return (value < 10 ? "0" : "") + std::to_string(value); };
    const auto minutes = total / 60 % 60;
    return (total >= 3600 ? std::to_string(total / 3600) + ":" + two(minutes) : std::to_string(minutes)) + ":" + two(total % 60);
}

ConvertResult failure(std::string key, std::string detail = {}) {
    ConvertResult result;
    result.errorKey = std::move(key);
    result.errorDetail = std::move(detail);
    return result;
}

bool hasAlphaFormat(std::string_view stream) {
    constexpr std::string_view prefixes[] = {"rgba", "bgra", "argb", "abgr", "yuva", "gbrap", "ya8", "ya16", "pal8"};
    for (auto at = stream.find(", "); at != std::string_view::npos; at = stream.find(", ", at + 2)) {
        const auto token = stream.substr(at + 2);
        if (std::ranges::any_of(prefixes, [&](auto prefix) { return token.starts_with(prefix); })) return true;
    }
    return false;
}

struct InfoReader {
    MediaInfo info;
    bool inVideo = false;

    void line(std::string_view raw) {
        const auto text = trimmed(raw);
        if (text.starts_with("Duration: ") && text.size() >= 18 && text[12] == ':' && text[15] == ':') {
            info.duration = number(text.substr(10, 2)) * 3600 + number(text.substr(13, 2)) * 60 + number(text.substr(16));
        } else if (raw.find("Estimating duration from bitrate") != std::string_view::npos) {
            info.estimated = true;
        } else if (text.starts_with("Stream #0:")) {
            stream(text);
        } else if (inVideo && asciiLower(text.substr(0, 10)) == "alpha_mode" && text.ends_with(": 1")) {
            info.hiddenAlpha = true;
        }
    }

    void stream(std::string_view text) {
        inVideo = false;
        const auto audio = text.find(": Audio: "), video = text.find(": Video: ");
        if (audio != std::string_view::npos) {
            ++info.audioTracks;
        } else if (video != std::string_view::npos) {
            const auto rest = text.substr(video + 9);
            const auto codec = std::string(rest.substr(0, rest.find_first_of(" ,")));
            if (text.find("(attached pic)") != std::string_view::npos) {
                const auto digits = text.substr(10, text.find_first_not_of("0123456789", 10) - 10);
                if (info.cover.empty()) {
                    info.cover.assign(digits.begin(), digits.end());
                    info.coverCodec = codec;
                }
            } else if (!info.video) {
                info.video = inVideo = true;
                info.videoCodec = codec;
                info.alpha = hasAlphaFormat(rest);
                for (const std::string_view transfer : {"smpte2084", "arib-std-b67"})
                    if (rest.find(transfer) != std::string_view::npos) info.transfer = transfer;
            }
        }
    }
};

struct EngineProgress {
    double start = 0.0;
    double span = 1.0;
    double duration = 0.0;
    double position = 0.0;
    double speed = 0.0;

    void line(std::string_view text, const std::function<void(ConvertProgress)>& callback) {
        if (text.starts_with("out_time_us=")) {
            position = std::max(position, number(text.substr(12)) / 1000000.0);
        } else if (text.starts_with("speed=")) {
            speed = number(trimmed(text.substr(6)));
        } else if (text.starts_with("progress=") && duration > 0.0 && callback) {
            const double fraction = start + span * std::clamp(position / duration, 0.0, 0.99);
            const auto remaining = speed > 0.0 ? std::optional((1.0 - fraction) * duration / (span * speed)) : std::nullopt;
            callback({fraction, remaining});
        }
    }
};

class Session {
public:
    Session(const std::filesystem::path& ffmpeg, std::stop_token stop) : ffmpeg_(ffmpeg), stop_(std::move(stop)) {}

    ConvertResult run(const Arguments& arguments, const std::function<void(std::string_view)>& onLine, bool probe = false) {
        bool diskFull = false;
        const auto engine = runEngine(ffmpeg_, arguments, stop_, stallLimit, [&](std::string_view line) {
            onLine(line);
            if (isProgress(line)) return;
            diskFull = diskFull || line.find("No space left on device") != std::string_view::npos;
            constexpr std::size_t keptLines = 40;
            lines_.emplace_back(line.substr(0, 1000));
            if (lines_.size() > keptLines) lines_.pop_front();
        }, probe ? EnginePriority::Normal : EnginePriority::Background);
        ConvertResult result;
        if (engine.cancelled || stop_.stop_requested()) result.cancelled = true;
        else if (engine.error == "timeout") result = failure("error.convert.stalled");
        else if (!engine.error.empty()) result = failure("error.convert.engine_launch", engine.error);
        else if (diskFull) result = failure("error.convert.disk_full");
        else if (engine.exitCode != 0 && !probe) result = failure("error.convert.ffmpeg", std::to_string(engine.exitCode));
        exitCode_ = engine.exitCode;
        return result;
    }

    ConvertResult finish(ConvertResult result) const {
        std::string text;
        for (const auto& line : lines_) text += line + "\r\n";
        result.log = std::make_shared<const std::string>(std::move(text));
        return result;
    }

    DWORD exitCode() const { return exitCode_; }

private:
    const std::filesystem::path& ffmpeg_;
    std::stop_token stop_;
    std::deque<std::string> lines_;
    DWORD exitCode_ = 0;
};

bool stopped(const ConvertResult& result) {
    return result.cancelled || !result.errorKey.empty();
}

Arguments openInput(const std::filesystem::path& input, const Format& from, const MediaInfo& info) {
    Arguments args{L"-hide_banner", L"-nostdin", L"-nostats", L"-progress", L"pipe:1", L"-stats_period", L"0.2", L"-y",
        L"-protocol_whitelist", L"file"};
    if (info.hiddenAlpha && (info.videoCodec == "vp9" || info.videoCodec == "vp8"))
        args.insert(args.end(), {L"-c:v", info.videoCodec == "vp9" ? L"libvpx-vp9" : L"libvpx"});
    args.insert(args.end(), {L"-f", std::wstring(from.demuxer), L"-i", input.native()});
    return args;
}

std::wstring toneMapping(Session& session, const MediaInfo& info, ConvertResult& result) {
    bool zscale = false, tonemap = false, libplacebo = false;
    result = session.run({L"-hide_banner", L"-filters"}, [&](std::string_view line) {
        zscale = zscale || line.find(" zscale ") != std::string_view::npos;
        tonemap = tonemap || line.find(" tonemap ") != std::string_view::npos;
        libplacebo = libplacebo || line.find(" libplacebo ") != std::string_view::npos;
    });
    if (stopped(result)) return {};
    if (zscale && tonemap) {
        return L"zscale=tin=" + std::wstring(info.transfer.begin(), info.transfer.end()) +
            L":pin=bt2020:min=bt2020nc:t=linear:npl=100,format=gbrpf32le,zscale=p=bt709,"
            L"tonemap=tonemap=hable:desat=0,zscale=t=bt709:m=bt709:r=tv,format=yuv420p";
    }
    if (libplacebo) {
        return L"libplacebo=colorspace=bt709:color_primaries=bt709:color_trc=bt709:range=tv:"
            L"tonemapping=bt.2390:format=yuv420p";
    }
    result.warningKey = "worker.warning.hdr";
    return {};
}

std::wstring joined(std::initializer_list<std::wstring_view> filters) {
    std::wstring chain;
    for (const auto filter : filters) {
        if (filter.empty()) continue;
        if (!chain.empty()) chain += L',';
        chain += filter;
    }
    return chain;
}

void addAudioTarget(Arguments& args, const Format& from, const Format& to, const MediaInfo& info) {
    if (from.media == Media::Audio) args.insert(args.end(), {L"-map_metadata", from.id == "ogg" ? L"0:s:a:0" : L"0"});
    else args.insert(args.end(), {L"-map_metadata", L"-1"});
    args.insert(args.end(), {L"-map_chapters", L"-1", L"-map", L"0:a:0"});
    const bool cover = from.media == Media::Audio && !info.cover.empty() &&
        (to.id == "mp3" || to.id == "m4a" || to.id == "flac");
    if (!cover) {
        args.push_back(L"-vn");
    } else {
        const bool copy = info.coverCodec == "mjpeg" || info.coverCodec == "png";
        args.insert(args.end(), {L"-map", L"0:" + info.cover, L"-c:v", copy ? L"copy" : L"mjpeg",
            L"-disposition:v:0", L"attached_pic"});
    }
    if (to.id == "mp3") args.insert(args.end(), {L"-id3v2_version", L"3"});
}

void addVideoTarget(Arguments& args, const Format& to, const MediaInfo& info, std::wstring_view toneMap) {
    args.insert(args.end(), {L"-map_metadata", L"-1", L"-map_chapters", L"-1", L"-map", L"0:V:0"});
    const bool allTracks = to.id == "mkv" || to.id == "mp4" || to.id == "mov";
    args.insert(args.end(), {L"-map", allTracks ? L"0:a?" : L"0:a:0?"});
    for (unsigned track = 0; track < (allTracks ? info.audioTracks : 0U); ++track) {
        const auto index = std::to_wstring(track);
        args.insert(args.end(), {L"-map_metadata:s:a:" + index, L"0:s:a:" + index});
    }
    args.insert(args.end(), {L"-pix_fmt", L"yuv420p", L"-vf", joined({toneMap,
        info.alpha || info.hiddenAlpha ? whiteBackground : std::wstring_view{}, L"pad=ceil(iw/2)*2:ceil(ih/2)*2"})});
    if (to.id == "webm") args.insert(args.end(), {L"-c:a", L"libopus", L"-b:a", L"128k"});
    else if (to.id == "avi") args.insert(args.end(), {L"-c:a", L"libmp3lame", L"-q:a", L"3", L"-ac", L"2"});
    else args.insert(args.end(), {L"-c:a", L"aac", L"-b:a", L"192k"});
}

void addImageTarget(Arguments& args, const Format& to, bool animated) {
    args.insert(args.end(), {L"-map_metadata", L"-1", L"-map", L"0:v:0", L"-an"});
    if (to.id == "jpg" || to.id == "bmp") args.insert(args.end(), {L"-vf", std::wstring(whiteBackground)});
    if (!animated) args.insert(args.end(), {L"-frames:v", L"1"});
}

void addOutput(Arguments& args, const Format& to, bool animated, const std::filesystem::path& output) {
    if (animated && to.id == "webp")
        args.insert(args.end(), {L"-c:v", L"libwebp_anim", L"-quality", L"85", L"-compression_level", L"4", L"-loop", L"0"});
    else args.insert(args.end(), to.encoder.begin(), to.encoder.end());
    args.insert(args.end(), {L"-f", std::wstring(to.muxer), output.native()});
}

double reach(Session& session, const std::filesystem::path& input, const Format& from,
    std::initializer_list<std::wstring_view> maps, ConvertResult& result) {
    auto args = openInput(input, from, {});
    for (const auto map : maps) args.insert(args.end(), {L"-map", std::wstring(map)});
    args.insert(args.end(), {L"-c", L"copy", L"-ignore_unknown", L"-f", L"null", L"-"});
    EngineProgress state;
    result = session.run(args, [&](std::string_view line) { state.line(line, {}); });
    return state.position;
}

ConvertResult checkLength(Session& session, const std::filesystem::path& input, const Format& from, const Format& to,
    const MediaInfo& info, double written) {
    ConvertResult result;
    if (info.duration <= 0.0 || info.estimated) return result;
    if (written <= 0.0 && info.duration > 1.0) return failure("error.convert.empty");
    const double tolerance = std::clamp(info.duration * 0.02, 1.0, 5.0);
    if (info.duration - written <= tolerance) return result;
    const double available = reach(session, input, from, {L"0"}, result);
    if (result.cancelled) return result;
    const bool readable = result.errorKey.empty();
    result = {};
    double expected = info.duration;
    if (readable && info.duration - available <= tolerance) {
        expected = to.media == Media::Audio ? reach(session, input, from, {L"0:a:0"}, result)
            : to.media == Media::Video ? reach(session, input, from, {L"0:V:0", L"0:a?"}, result)
            : reach(session, input, from, {L"0:V:0"}, result);
        if (result.cancelled) return result;
        result = {};
    }
    if (expected - written > tolerance) {
        result.warningKey = "worker.warning.short";
        result.warningDetail = clock(written) + " / " + clock(expected);
    }
    return result;
}

}

ConvertResult encodeMedia(const std::filesystem::path& ffmpeg, const std::filesystem::path& input,
    const std::filesystem::path& output, std::string_view fromId, std::string_view toId, bool animated,
    std::stop_token stop, const std::function<void(ConvertProgress)>& progress) {
    const auto& from = *findFormat(fromId);
    const auto& to = *findFormat(toId);
    Session session(ffmpeg, stop);
    const bool still = from.media == Media::Image && to.media == Media::Image && !animated;

    InfoReader reader;
    ConvertResult result;
    std::wstring toneMap;
    if (!still) {
        result = session.run({L"-hide_banner", L"-nostdin", L"-protocol_whitelist", L"file", L"-f", std::wstring(from.demuxer),
            L"-i", input.native()}, [&](std::string_view line) { reader.line(line); }, true);
        if (stopped(result)) return session.finish(result);
        const auto& found = reader.info;
        if (!found.video && !found.audioTracks)
            return session.finish(failure("error.convert.ffmpeg", std::to_string(session.exitCode())));
        if (to.media == Media::Audio && !found.audioTracks) return session.finish(failure("error.convert.no_audio"));
        if (to.media != Media::Audio && !found.video) return session.finish(failure("error.convert.no_video"));
        if (to.media != Media::Audio && !found.transfer.empty()) {
            toneMap = toneMapping(session, found, result);
            if (stopped(result)) return session.finish(result);
        }
    }
    const auto& info = reader.info;
    const auto warning = result.warningKey;

    TempFile palette;
    EngineProgress state{0.0, 1.0, info.duration};
    const auto run = [&](const Arguments& args) {
        return session.run(args, [&](std::string_view line) { state.line(line, progress); });
    };
    auto args = openInput(input, from, info);
    if (from.media == Media::Video && to.id == "gif") {
        std::string detail;
        if (!palette.create(output.parent_path(), L"png", detail)) return failure("error.convert.output", detail);
        const auto filters = joined({toneMap, gifFilters});
        auto first = args;
        first.insert(first.end(), {L"-map", L"0:V:0", L"-vf", filters + L",palettegen", L"-frames:v", L"1",
            L"-c:v", L"png", L"-f", L"image2", L"-update", L"1", palette.path().native()});
        state.span = 0.5;
        result = run(first);
        if (stopped(result)) return session.finish(result);
        if (progress) progress({0.5, std::nullopt});
        state = {0.5, 0.5, info.duration};
        args.insert(args.end(), {L"-protocol_whitelist", L"file", L"-f", L"png_pipe", L"-i", palette.path().native(),
            L"-map_metadata", L"-1", L"-map_chapters", L"-1", L"-filter_complex",
            L"[0:V:0]" + filters + L"[v];[v][1:v:0]paletteuse[out]", L"-map", L"[out]", L"-an"});
    } else if (to.id == "gif") {
        args.insert(args.end(), {L"-map_metadata", L"-1", L"-filter_complex",
            L"[0:v:0]split[a][b];[a]palettegen[p];[b][p]paletteuse[out]", L"-map", L"[out]", L"-an", L"-frames:v", L"1"});
    } else if (to.media == Media::Audio) {
        addAudioTarget(args, from, to, info);
    } else if (to.media == Media::Video) {
        addVideoTarget(args, to, info, toneMap);
    } else {
        addImageTarget(args, to, animated);
    }
    addOutput(args, to, animated, output);
    result = run(args);
    if (!stopped(result) && !still) result = checkLength(session, input, from, to, info, state.position);
    if (result.warningKey.empty() && !stopped(result)) result.warningKey = warning;
    return session.finish(result);
}

}
