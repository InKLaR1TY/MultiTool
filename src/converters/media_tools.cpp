#include "parts.h"

#include "convert/formats.h"
#include "engines/engine_run.h"
#include "formats/encoding.h"
#include "formats/io.h"
#include "shared/paths.h"
#include "shared/settings.h"
#include "shared/strings.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>

namespace mt::converters {
namespace {

using Path = std::filesystem::path;
using Arguments = std::vector<std::wstring>;

double number(std::string_view text) {
    double value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    return parsed.ec == std::errc{} && std::isfinite(value) ? value : 0;
}

std::optional<double> moment(std::string_view text) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    if (text.empty()) return std::nullopt;
    double total = 0;
    for (;;) {
        const auto colon = text.find(':');
        const auto part = text.substr(0, colon);
        double value = 0;
        const auto parsed = std::from_chars(part.data(), part.data() + part.size(), value);
        if (parsed.ec != std::errc{} || parsed.ptr != part.data() + part.size() || value < 0 || value > 1e6) return std::nullopt;
        total = total * 60 + value;
        if (colon == text.npos) return total;
        text.remove_prefix(colon + 1);
    }
}

struct Range {
    double first = 0;
    std::optional<double> last;
};

std::optional<Range> parseRange(std::string_view text) {
    const auto dash = text.find('-');
    if (dash == text.npos) return std::nullopt;
    const auto left = text.substr(0, dash), right = text.substr(dash + 1);
    const auto blank = [](std::string_view part) { return part.find_first_not_of(' ') == part.npos; };
    if (blank(left) && blank(right)) return std::nullopt;
    Range range;
    if (!blank(left)) {
        const auto first = moment(left);
        if (!first) return std::nullopt;
        range.first = *first;
    }
    if (!blank(right)) {
        range.last = moment(right);
        if (!range.last || *range.last <= range.first) return std::nullopt;
    }
    return range;
}

struct Runner {
    Path ffmpeg;
    const ActionContext& context;
    double duration = 0;
    bool hasVideo = false, hasAudio = false, stretched = false;
    int width = 0, height = 0;
    double rate = 0;

    ProcessResult launch(const Arguments& arguments, const std::function<void(std::string_view)>& line) const {
        return runEngine(ffmpeg, arguments, context.stop, std::chrono::minutes(5), line, EnginePriority::Background);
    }

    void look(const Path& input) {
        launch({L"-hide_banner", L"-nostdin", L"-protocol_whitelist", L"file", L"-i", input.native()}, [&](std::string_view raw) {
            const auto at = raw.find("Duration: ");
            if (at != raw.npos && raw.size() >= at + 21) {
                const auto text = raw.substr(at + 10);
                duration = number(text.substr(0, 2)) * 3600 + number(text.substr(3, 2)) * 60 + number(text.substr(6, 5));
            }
            if (const auto turn = raw.find("rotation of "); turn != raw.npos && width) {
                const auto angle = std::abs(number(raw.substr(raw.find_first_not_of(' ', turn + 12))));
                if (std::abs(angle - 90) < 1 || std::abs(angle - 270) < 1) std::swap(width, height);
            }
            if (!width && raw.find(": Video: ") != raw.npos && raw.find("(attached pic)") == raw.npos) shape(raw);
            hasVideo = hasVideo || (raw.find(": Video: ") != raw.npos && raw.find("(attached pic)") == raw.npos);
            hasAudio = hasAudio || raw.find(": Audio: ") != raw.npos;
        });
    }

    void shape(std::string_view line) {
        for (std::size_t at = line.find(", "); at != line.npos; at = line.find(", ", at + 2)) {
            const auto part = line.substr(at + 2, line.find(", ", at + 2) - at - 2);
            int first = 0, second = 0;
            const auto left = std::from_chars(part.data(), part.data() + part.size(), first);
            if (left.ec == std::errc{} && left.ptr != part.data() + part.size() && *left.ptr == 'x' &&
                std::from_chars(left.ptr + 1, part.data() + part.size(), second).ec == std::errc{} && !width) {
                width = first;
                height = second;
                if (const auto ratio = part.find("SAR "); ratio != part.npos) {
                    const auto colon = part.find(':', ratio);
                    const double over = number(part.substr(ratio + 4)), under = colon == part.npos ? 0 : number(part.substr(colon + 1));
                    if (over > 0 && under > 0 && over != under && over / under < 10 && under / over < 10) {
                        stretched = true;
                        width = std::max(2, static_cast<int>(width * over / under + 0.5));
                    }
                }
            }
            if (part.ends_with(" fps")) rate = std::max(rate, number(part));
            if (const double base = number(part); part.ends_with(" tbr") && base <= 120) rate = std::max(rate, base);
        }
    }

    ActionResult encode(const Path& input, const Arguments& before, const Arguments& after, const Path& output, double length) const {
        Arguments arguments{L"-hide_banner", L"-nostdin", L"-y", L"-progress", L"pipe:1", L"-protocol_whitelist", L"file"};
        arguments.insert(arguments.end(), before.begin(), before.end());
        arguments.insert(arguments.end(), {L"-i", input.native()});
        arguments.insert(arguments.end(), after.begin(), after.end());
        arguments.push_back(output.native());
        std::string last;
        const auto done = launch(arguments, [&](std::string_view line) {
            if (line.starts_with("out_time_us=")) {
                if (length > 0 && context.progress) context.progress({std::clamp(number(line.substr(12)) / 1e6 / length, 0.0, 0.99), {}, {}});
            } else if (line.find('=') == line.npos && !line.empty()) {
                last = line.substr(0, 300);
            }
        });
        if (done.cancelled) {
            auto cancelled = toolFailed({});
            cancelled.cancelled = true;
            return cancelled;
        }
        if (done.error == "timeout") return toolFailed("error.convert.stalled");
        if (!done.error.empty()) return toolFailed("error.convert.engine_launch", done.error);
        if (done.exitCode) return toolFailed("error.convert.media_failed", last);
        return toolDone({output});
    }
};

std::wstring speedOfSound(double speed) {
    std::wstring filter;
    while (speed > 2) {
        filter += L"atempo=2,";
        speed /= 2;
    }
    return filter + L"atempo=" + std::to_wstring(speed);
}

const Arguments soundForVideo{L"-c:a", L"aac", L"-b:a", L"160k"};

Arguments pictureCodec(int quality) {
    return {L"-c:v", L"libx264", L"-crf", std::to_wstring(quality), L"-preset", L"medium", L"-pix_fmt", L"yuv420p", L"-movflags", L"+faststart"};
}

void append(Arguments& target, const Arguments& more) { target.insert(target.end(), more.begin(), more.end()); }

}

namespace {

constexpr std::array<std::string_view, 4> subtitleTypes{".srt", ".ass", ".ssa", ".vtt"};

std::string lowered(const Path& path) {
    auto value = path.extension().native();
    std::ranges::transform(value, value.begin(), towlower);
    return wideToUtf8(value).value_or("");
}

bool isSubtitle(const Path& path) { return std::ranges::find(subtitleTypes, lowered(path)) != subtitleTypes.end(); }

Path neighbour(const Path& video) {
    std::error_code error;
    auto stem = video.stem().native();
    std::vector<Path> found;
    for (std::filesystem::directory_iterator entry(video.parent_path(), error), end; !error && entry != end; entry.increment(error)) {
        const auto& path = entry->path();
        if (!isSubtitle(path)) continue;
        const auto name = path.stem().native();
        if (name.size() < stem.size() || CompareStringOrdinal(name.data(), static_cast<int>(stem.size()), stem.data(), static_cast<int>(stem.size()), TRUE) != CSTR_EQUAL) continue;
        if (name.size() == stem.size() || (name[stem.size()] == L'.' && name.size() - stem.size() <= 8)) found.push_back(path);
    }
    std::ranges::sort(found, {}, [](const Path& path) { return std::pair(path.native().size(), path.native()); });
    return found.empty() ? Path() : found.front();
}

std::wstring filterPath(const Path& path) {
    std::wstring inner, outer;
    for (auto ch : path.native()) {
        if (ch == L'\\') ch = L'/';
        if (ch == L':' || ch == L'\'') inner += L'\\';
        inner += ch;
    }
    for (const auto ch : inner) {
        if (std::wstring_view(L"\\'[],;").find(ch) != std::wstring_view::npos) outer += L'\\';
        outer += ch;
    }
    return outer;
}

ActionResult addSubtitles(Runner& runner, const ActionContext& context, const Json& params) {
const auto& way = params["way"].asString();
    if (!way.empty() && way != "track" && way != "burn") return toolFailed("error.action.params");
    const bool burn = way == "burn";
        Path video, words;
    for (const auto& file : context.files) {
        const auto path = extendedPath(std::filesystem::absolute(file));
        auto& slot = isSubtitle(path) ? words : video;
        if (!slot.empty()) return toolFailed("error.convert.subtitles_pair");
        slot = path;
    }
    if (video.empty()) return toolFailed("error.convert.subtitles_pair");
    if (words.empty()) words = neighbour(video);
    if (words.empty()) return toolFailed("error.convert.subtitles_missing");
    std::error_code error;
    const auto raw = formats::readFileBytes(words, 20 * 1024 * 1024);
    if (!raw) return toolFailed("error.convert.input");
    const auto text = formats::decodeText(*raw);
    if (!text) return toolFailed("error.convert.input");
    const WorkFolder scratch(temporaryFolder()), work(outputFolder(context));
    if (scratch.path().empty() || work.path().empty()) return toolFailed("error.convert.output");
    const auto clean = scratch.path() / (L"subtitles" + utf8ToWide(lowered(words)).value());
    if (!writeFileAtomic(clean, text->utf8)) return toolFailed("error.convert.output");
    runner.look(video);
    if (!runner.hasVideo) return toolFailed("error.convert.no_video");
    const bool matroska = lowered(video) == ".mkv";
    const std::wstring extension = !burn && matroska ? L".mkv" : L".mp4";
    const auto made = work.path() / (L"out" + extension);
    ActionResult done;
    if (burn) {
        Arguments after{L"-map", L"0:V:0", L"-map", L"0:a?", L"-sn", L"-dn", L"-vf", L"scale=trunc(iw/2)*2:trunc(ih/2)*2,subtitles=filename=" + filterPath(clean)};
        append(after, pictureCodec(20));
        append(after, soundForVideo);
        done = runner.encode(video, {}, after, made, runner.duration);
    } else {
        const auto tracks = [&](const Arguments& codecs) {
            Arguments after{L"-map", L"1:V:0", L"-map", L"1:a?", L"-map", L"0:s:0", L"-dn", L"-map_metadata", L"1", L"-map_chapters", L"1"};
            if (matroska) append(after, {L"-map", L"1:s?", L"-map", L"1:t?", L"-c:t", L"copy", L"-c:s", L"copy"});
            append(after, codecs);
            append(after, {L"-c:s:0", matroska ? lowered(words) == ".ass" || lowered(words) == ".ssa" ? L"ass" : L"srt" : L"mov_text", L"-disposition:s:0", L"default"});
            if (!matroska) append(after, {L"-movflags", L"+faststart"});
            return runner.encode(video, {L"-i", clean.native(), L"-protocol_whitelist", L"file"}, after, made, runner.duration);
        };
        done = tracks({L"-c:v", L"copy", L"-c:a", L"copy"});
        if (!done.ok && !done.cancelled && !matroska) {
            auto codecs = pictureCodec(20);
            append(codecs, soundForVideo);
            done = tracks(codecs);
        }
    }
    if (!done.ok) return done;
    auto job = context;
    job.files = {video.native()};
    auto saved = moveTo(made, beside(job, suffix("subtitles"), extension));
    return saved.empty() ? toolFailed("error.convert.output") : toolDone({std::move(saved)});
}

ActionResult joinVideos(const Path& ffmpeg, const ActionContext& context) {
    if (context.files.size() < 2) return toolFailed("error.action.params");
    if (context.files.size() > 50) return toolFailed("error.convert.too_many", "50");
    std::vector<Path> inputs;
    std::vector<Runner> parts;
    double total = 0;
    bool sound = false;
    for (const auto& file : context.files) {
        auto& input = inputs.emplace_back(extendedPath(std::filesystem::absolute(file)));
        auto& part = parts.emplace_back(Runner{ffmpeg, context});
        part.look(input);
        if (!part.hasVideo || part.width < 2 || part.height < 2) return toolFailed("error.convert.no_video");
        total += part.duration;
        sound = sound || part.hasAudio;
    }
    const auto width = std::to_wstring(parts.front().width / 2 * 2), height = std::to_wstring(parts.front().height / 2 * 2);
    const auto rate = std::to_wstring(std::clamp(parts.front().rate > 0 ? parts.front().rate : 30.0, 5.0, 120.0));
    std::wstring graph, chain;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const auto index = std::to_wstring(i);
        graph += L"[" + index + L":V:0]" + (parts[i].stretched ? L"scale=max(2\\,trunc(iw*sar/2)*2):ih,setsar=1," : L"") + L"scale=" + width + L":" + height + L":force_original_aspect_ratio=decrease:force_divisible_by=2,pad=" + width + L":" + height +
            L":(ow-iw)/2:(oh-ih)/2,setsar=1,fps=" + rate + L":start_time=0,format=yuv420p[v" + index + L"];";
        chain += L"[v" + index + L"]";
        if (!sound) continue;
        const auto length = std::to_wstring(std::max(0.1, parts[i].duration));
        graph += (parts[i].hasAudio ? L"[" + index + L":a:0]aresample=48000:async=1:first_pts=0,aformat=channel_layouts=stereo:sample_fmts=fltp" :
            std::wstring(L"anullsrc=r=48000:cl=stereo,aformat=sample_fmts=fltp,atrim=duration=") + length) + L"[a" + index + L"];";
        chain += L"[a" + index + L"]";
    }
    graph += chain + L"concat=n=" + std::to_wstring(parts.size()) + L":v=1:a=" + (sound ? L"1[v][a]" : L"0[v]");
    Arguments before;
    for (std::size_t i = 0; i + 1 < inputs.size(); ++i) append(before, {L"-i", inputs[i].native(), L"-protocol_whitelist", L"file"});
    Arguments after{L"-filter_complex", graph, L"-map", L"[v]"};
    if (sound) append(after, {L"-map", L"[a]"});
    append(after, pictureCodec(20));
    if (sound) append(after, soundForVideo);
    const WorkFolder work(outputFolder(context));
    if (work.path().empty()) return toolFailed("error.convert.output");
    auto done = parts.front().encode(inputs.back(), before, after, work.path() / L"out.mp4", total);
    if (!done.ok) return done;
    auto saved = moveTo(extendedPath(done.outputs.front()), beside(context, suffix("joined"), L".mp4"));
    return saved.empty() ? toolFailed("error.convert.output") : toolDone({std::move(saved)});
}

}

ActionResult runMediaTool(std::string_view id, const ActionContext& context, const Json& params) {
    const auto input = extendedPath(std::filesystem::absolute(context.files.front()));
    std::error_code error;
    if (!std::filesystem::is_regular_file(input, error)) return toolFailed("error.convert.missing");
    const auto settings = Settings::load();
    Runner runner{findFfmpeg(utf8ToWide(settings.root["engines"]["ffmpeg"].asString()).value_or(L"")), context};
    if (runner.ffmpeg.empty()) return toolFailed("error.convert.engine_missing");
    if (id == "video.join") return joinVideos(runner.ffmpeg, context);
    if (id == "video.subtitles") return addSubtitles(runner, context, params);
    runner.look(input);
    const bool video = id.starts_with("video.");
    if (video && !runner.hasVideo) return toolFailed("error.convert.no_video");
    if (!video && !runner.hasAudio) return toolFailed("error.convert.no_audio");

    const auto known = detectFormat(input);
    const auto* format = convert::findFormat(known);
    const bool own = format && format->media == convert::Media::Audio;
    const std::string soundType = own ? known : "mp3";
    const WorkFolder work(outputFolder(context));
    if (work.path().empty()) return toolFailed("error.convert.output");

    const auto finish = [&](ActionResult done, std::string_view name, const std::wstring& extension) {
        if (!done.ok) return done;
        auto saved = moveTo(extendedPath(done.outputs.front()), beside(context, suffix(name), extension));
        return saved.empty() ? toolFailed("error.convert.output") : toolDone({std::move(saved)});
    };
    const auto sound = [&](const Arguments& before, const Arguments& filter, std::string_view name, double length) {
        const auto type = utf8ToWide(soundType).value();
        Arguments after{L"-map", L"0:a:0", L"-vn"};
        append(after, filter);
        append(after, convert::findFormat(soundType)->encoder);
        return finish(runner.encode(input, before, after, work.path() / (L"out." + type), length), name, L"." + type);
    };
    const auto movie = [&](const Arguments& before, const Arguments& after, std::string_view name, double length) {
        Arguments all{L"-map", L"0:V:0", L"-map", L"0:a?", L"-sn", L"-dn"};
        append(all, after);
        return finish(runner.encode(input, before, all, work.path() / L"out.mp4", length), name, L".mp4");
    };

    if (id == "video.trim" || id == "audio.trim") {
        const auto range = parseRange(params["range"].asString());
        if (!range) return toolFailed("error.convert.range");
        if (runner.duration > 0 && range->first >= runner.duration) return toolFailed("error.convert.range");
        Arguments before{L"-ss", std::to_wstring(range->first)};
        const auto end = range->last.value_or(runner.duration);
        if (range->last) append(before, {L"-t", std::to_wstring(*range->last - range->first)});
        const auto length = std::max(0.0, end - range->first);
        if (!video) return sound(before, {}, "cut", length);
        Arguments after{L"-vf", L"scale=trunc(iw/2)*2:trunc(ih/2)*2"};
        append(after, pictureCodec(20));
        append(after, soundForVideo);
        return movie(before, after, "cut", length);
    }
    if (id == "video.speed" || id == "audio.speed") {
        const auto speed = number(params["speed"].asString());
        if (speed < 0.5 || speed > 8) return toolFailed("error.action.params");
        const auto length = runner.duration / speed;
        if (!video) return sound({}, {L"-af", speedOfSound(speed)}, "speed", length);
        Arguments after{L"-vf", L"setpts=PTS/" + std::to_wstring(speed) + L",scale=trunc(iw/2)*2:trunc(ih/2)*2"};
        if (runner.hasAudio) append(after, {L"-af", speedOfSound(speed)});
        append(after, pictureCodec(21));
        append(after, soundForVideo);
        return movie({}, after, "speed", length);
    }
    if (id == "video.rotate") {
        const auto& turn = params["turn"].asString();
        const std::wstring filter = turn == "90" ? L"transpose=clock" : turn == "270" ? L"transpose=cclock" : turn == "180" ? L"hflip,vflip" : turn == "mirror" ? L"hflip" : L"";
        if (filter.empty()) return toolFailed("error.action.params");
        Arguments after{L"-vf", filter + L",scale=trunc(iw/2)*2:trunc(ih/2)*2"};
        append(after, pictureCodec(20));
        append(after, soundForVideo);
        return movie({}, after, "rotated", runner.duration);
    }
    if (id == "audio.normalize") return sound({}, {L"-af", L"loudnorm=I=-16:TP=-1.5:LRA=11,aresample=48000"}, "loud", runner.duration);
    if (id == "video.mute") {
        const auto extension = input.extension().native();
        return finish(runner.encode(input, {}, {L"-map", L"0:V:0", L"-c", L"copy", L"-an"}, work.path() / (L"out" + extension), runner.duration), "mute", extension);
    }
    if (id == "video.compress") {
        const auto& strength = params["strength"].asString();
        const auto& height = params["height"].asString();
        const auto limit = height == "1080" || height == "720" || height == "480" ? utf8ToWide(height).value() : std::wstring(L"ih");
        Arguments after{L"-vf", L"scale=-2:'trunc(min(" + limit + L",ih)/2)*2'"};
        append(after, pictureCodec(strength == "light" ? 24 : strength == "strong" ? 32 : 28));
        append(after, {L"-c:a", L"aac", L"-b:a", L"128k"});
        auto done = movie({}, after, "compressed", runner.duration);
        if (!done.ok) return done;
        const auto made = extendedPath(done.outputs.front());
        if (std::filesystem::file_size(made, error) >= std::filesystem::file_size(input, error)) {
            std::filesystem::remove(made, error);
            return toolFailed("error.convert.not_smaller");
        }
        return done;
    }
    if (id == "video.frames") {
        const auto step = std::clamp<std::int64_t>(params["seconds"].asInt(10), 1, 3600);
        const WorkFolder frames(temporaryFolder());
        if (frames.path().empty()) return toolFailed("error.convert.output");
        auto done = runner.encode(input, {}, {L"-map", L"0:V:0", L"-vf", L"fps=1/" + std::to_wstring(step) + L":start_time=0:round=up", L"-q:v", L"2", L"-f", L"image2"},
            frames.path() / L"%05d.jpg", runner.duration);
        if (!done.ok) return done;
        const auto folder = beside(context, suffix("frames"), L"");
        if (folder.empty() || !std::filesystem::create_directory(folder, error)) return toolFailed("error.convert.output");
        std::vector<Path> saved;
        for (const auto& file : std::filesystem::directory_iterator(frames.path())) {
            const auto target = folder / file.path().filename();
            std::filesystem::copy_file(file.path(), target, error);
            if (error || context.stop.stop_requested()) {
                const auto code = error.value();
                std::filesystem::remove_all(folder, error);
                auto stopped = toolFailed(code ? "error.convert.output" : "", code ? std::to_string(code) : "");
                stopped.cancelled = !code;
                return stopped;
            }
            saved.push_back(target);
        }
        if (saved.empty()) {
            std::filesystem::remove(folder, error);
            return toolFailed("error.convert.no_video");
        }
        std::ranges::sort(saved);
        return toolDone(std::move(saved));
    }
    return toolFailed("error.action.unknown");
}

}
