#pragma once

#include "convert.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mt::convert {

enum class Media { Image, Video, Audio, Document, Table, Data, Subtitle, Model, Font, Archive, Picture };

struct Format {
    std::string_view id;
    Media media;
    bool wic;
    std::wstring_view demuxer;
    std::wstring_view muxer;
    std::vector<std::wstring> encoder;
};

std::span<const Format> allFormats();
const Format* findFormat(std::string_view id);
std::string_view formatFamily(const Format& format);
bool hasRoute(const Format& from, const Format& to);
bool isMedia(const Format& format);
std::string_view doubleExtension(const std::filesystem::path& file);
std::string_view formatByExtension(const std::filesystem::path& file);
void addEdges(ConversionGraph& graph);
const ConversionGraph& stageGraph();
EngineSet enginesFrom(const std::vector<std::string>& inputs, std::string_view target = {});

}
