#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace mt::formats {

struct Error {
    std::string key;
    std::string detail;
    bool operator==(const Error&) const = default;
};

inline constexpr std::string_view cancelledKey = "error.formats.cancelled";

template<class Value>
class [[nodiscard]] Result {
public:
    Result(Value value) : state_(std::in_place_index<0>, std::move(value)) {}
    Result(Error error) : state_(std::in_place_index<1>, std::move(error)) {}

    explicit operator bool() const { return state_.index() == 0; }
    Value& operator*() & { return std::get<0>(state_); }
    const Value& operator*() const& { return std::get<0>(state_); }
    Value&& operator*() && { return std::get<0>(std::move(state_)); }
    Value* operator->() { return &std::get<0>(state_); }
    const Value* operator->() const { return &std::get<0>(state_); }
    const Error& error() const { return std::get<1>(state_); }
    bool cancelled() const { return state_.index() == 1 && error().key == cancelledKey; }

private:
    std::variant<Value, Error> state_;
};

template<>
class [[nodiscard]] Result<void> {
public:
    Result() = default;
    Result(Error error) : state_(std::move(error)) {}

    explicit operator bool() const { return state_.index() == 0; }
    const Error& error() const { return std::get<1>(state_); }
    bool cancelled() const { return state_.index() == 1 && error().key == cancelledKey; }

private:
    std::variant<std::monostate, Error> state_;
};

using Status = Result<void>;

}
