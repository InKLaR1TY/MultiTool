#include "tools.h"

namespace mt {

void registerMediaTools(ActionRegistry& registry) {
    const std::vector<std::string> videos{"mp4", "mov", "mkv", "webm", "avi", "m4v", "wmv", "mpeg", "mpg", "ts", "flv", "3gp"};
    const std::vector<std::string> sounds{"mp3", "wav", "flac", "ogg", "m4a", "aac", "opus", "wma", "aiff"};
    const std::vector<std::string> ffmpeg{"ffmpeg"};
    const ActionParam range{.id = "range", .type = "string", .required = true};
    const ActionParam speed{.id = "speed", .type = "choice", .defaultValue = "1.5", .choices = Json::Array{"0.5", "0.75", "1.25", "1.5", "2", "4"}};
    addTool(registry, {.id = "video.compress", .keywords = {"compress", "сжать", "уменьшить"}, .fileTypes = videos,
        .params = {{.id = "strength", .type = "choice", .defaultValue = "medium", .choices = Json::Array{"light", "medium", "strong"}},
            {.id = "height", .type = "choice", .defaultValue = "source", .choices = Json::Array{"source", "1080", "720", "480"}}}, .engines = ffmpeg});
    addTool(registry, {.id = "video.trim", .keywords = {"cut", "trim", "обрезать", "вырезать"}, .fileTypes = videos, .params = {range}, .engines = ffmpeg, .form = true});
    addTool(registry, {.id = "video.mute", .keywords = {"mute", "без звука"}, .fileTypes = videos, .engines = ffmpeg});
    addTool(registry, {.id = "video.speed", .keywords = {"speed", "скорость", "ускорить"}, .fileTypes = videos, .params = {speed}, .engines = ffmpeg});
    addTool(registry, {.id = "video.frames", .keywords = {"frames", "screenshots", "кадры"}, .fileTypes = videos,
        .params = {{.id = "seconds", .type = "int", .defaultValue = 10, .min = 1, .max = 600, .step = 1}}, .engines = ffmpeg});
    addTool(registry, {.id = "video.rotate", .keywords = {"rotate", "flip", "повернуть", "отразить"}, .fileTypes = videos,
        .params = {{.id = "turn", .type = "choice", .defaultValue = "90", .choices = Json::Array{"90", "180", "270", "mirror"}}}, .engines = ffmpeg});
    addTool(registry, {.id = "video.join", .keywords = {"join", "concat", "склеить", "объединить"}, .fileTypes = videos, .engines = ffmpeg, .together = true, .minItems = 2});
    auto withSubtitles = videos;
    withSubtitles.insert(withSubtitles.end(), {"srt", "ass", "ssa", "vtt"});
    addTool(registry, {.id = "video.subtitles", .keywords = {"subtitles", "srt", "субтитры"}, .fileTypes = std::move(withSubtitles),
        .params = {{.id = "way", .type = "choice", .defaultValue = "track", .choices = Json::Array{"track", "burn"}}}, .engines = ffmpeg, .together = true});
    auto speech = videos;
    speech.insert(speech.end(), sounds.begin(), sounds.end());
    addTool(registry, {.id = "media.transcribe", .keywords = {"speech", "transcript", "subtitles", "whisper", "речь", "расшифровать", "в текст", "субтитры"}, .fileTypes = std::move(speech),
        .params = {{.id = "result", .type = "choice", .defaultValue = "txt", .choices = Json::Array{"txt", "srt", "vtt"}},
            {.id = "language", .type = "choice", .defaultValue = "auto", .choices = Json::Array{"auto", "ru", "en"}},
            {.id = "model", .type = "choice", .defaultValue = "auto", .choices = Json::Array{"auto", "tiny", "base", "small", "turbo"}}}, .engines = {"ffmpeg", "whisper-cpp"}});
    addTool(registry, {.id = "audio.normalize", .keywords = {"loudness", "громкость"}, .fileTypes = sounds, .engines = ffmpeg});
    addTool(registry, {.id = "audio.trim", .keywords = {"cut", "trim", "обрезать", "вырезать"}, .fileTypes = sounds, .params = {range}, .engines = ffmpeg, .form = true});
    addTool(registry, {.id = "audio.speed", .keywords = {"speed", "скорость", "ускорить"}, .fileTypes = sounds, .params = {speed}, .engines = ffmpeg});
}

}
