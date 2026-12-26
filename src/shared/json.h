#pragma once

#include <concepts>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace mt {

class Json {
public:
    using Array = std::vector<Json>;
    using Object = std::vector<std::pair<std::string, Json>>;

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool value) : value_(value) {}
    template<std::signed_integral Integer>
    Json(Integer value) : value_(static_cast<std::int64_t>(value)) {}
    template<std::unsigned_integral Integer> requires (!std::same_as<Integer, bool>)
    Json(Integer value) {
        if (!std::in_range<std::int64_t>(value)) throw std::out_of_range("JSON integer out of range");
        value_ = static_cast<std::int64_t>(value);
    }
    Json(double value) : value_(value) {}
    Json(const char* value) : value_(std::string(value)) {}
    Json(std::string_view value) : value_(std::string(value)) {}
    Json(std::string value) : value_(std::move(value)) {}
    Json(Array value) : value_(std::move(value)) {}
    Json(Object value) : value_(std::move(value)) {}

    bool isNull() const { return std::holds_alternative<std::monostate>(value_); }
    bool isBool() const { return std::holds_alternative<bool>(value_); }
    bool isInt() const { return std::holds_alternative<std::int64_t>(value_); }
    bool isDouble() const { return std::holds_alternative<double>(value_); }
    bool isNumber() const { return isInt() || isDouble(); }
    bool isString() const { return std::holds_alternative<std::string>(value_); }
    bool isArray() const { return std::holds_alternative<Array>(value_); }
    bool isObject() const { return std::holds_alternative<Object>(value_); }

    bool asBool(bool fallback = false) const;
    std::int64_t asInt(std::int64_t fallback = 0) const;
    double asDouble(double fallback = 0.0) const;
    const std::string& asString() const;
    const Array& asArray() const;
    const Object& asObject() const;
    Array& asArray() { return std::get<Array>(value_); }
    Object& asObject() { return std::get<Object>(value_); }

    const Json* find(std::string_view key) const;
    Json* find(std::string_view key);
    const Json& operator[](std::string_view key) const;
    Json& operator[](std::string_view key);
    bool operator==(const Json&) const = default;

private:
    using Value = std::variant<std::monostate, bool, std::int64_t, double, std::string, Array, Object>;
    Value value_;
};

std::optional<Json> parseJson(std::string_view text, std::string* error = nullptr);
std::string dumpJson(const Json& json, int indent = -1);

}
