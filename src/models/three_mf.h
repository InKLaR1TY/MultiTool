#pragma once

#include "detail.h"
#include "formats/xml.h"
#include "formats/zip.h"

namespace mt::models::detail {

inline constexpr std::string_view coreNamespace = "http://schemas.microsoft.com/3dmanufacturing/core/2015/02";
inline constexpr std::string_view productionNamespace = "http://schemas.microsoft.com/3dmanufacturing/production/2015/06";
inline constexpr std::string_view materialNamespace = "http://schemas.microsoft.com/3dmanufacturing/material/2015/02";
inline constexpr std::string_view modelRelationship = "http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel";
inline constexpr std::string_view relationshipsNamespace = "http://schemas.openxmlformats.org/package/2006/relationships";
inline constexpr std::string_view contentTypesNamespace = "http://schemas.openxmlformats.org/package/2006/content-types";
inline constexpr std::string_view defaultModelPath = "3D/3dmodel.model";

using Transform = std::array<double, 12>;
inline constexpr Transform identity{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};

Transform parseTransform(std::string_view text);
Transform combine(const Transform& inner, const Transform& outer);
Vec3 apply(const Transform& transform, const Vec3& point);
double determinant(const Transform& transform);
std::optional<Unit> unitFromName(std::string_view name, double& scale);
std::string_view unitName(Unit unit);
std::string partName(std::string_view target);
const formats::ZipEntry* findEntry(const formats::ZipReader& archive, std::string_view name);

template<class Value>
Value unwrap(formats::Result<Value> result, Error error = Error::invalid) {
    if (!result) throw result.cancelled() ? Error::cancelled : error;
    return *std::move(result);
}

inline void checked(const formats::Status& status, Error error = Error::invalid) {
    if (!status) throw status.cancelled() ? Error::cancelled : error;
}

}
