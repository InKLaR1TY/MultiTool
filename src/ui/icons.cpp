#include "icons.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cctype>
#include <numbers>

namespace mt {
namespace {

class PathParser {
public:
    PathParser(std::string_view input, ID2D1GeometrySink& sink) : input_(input), sink_(sink) {}

    bool parse() {
        char command = 0;
        while (skip()) {
            const auto next = static_cast<unsigned char>(input_.front());
            if (std::isalpha(next)) {
                command = static_cast<char>(next);
                input_.remove_prefix(1);
            }
            const auto upper = static_cast<char>(std::toupper(static_cast<unsigned char>(command)));
            const bool relative = command != upper;
            if (!segment(upper, relative)) return false;
            previous_ = upper;
            if (upper == 'M') command = relative ? 'l' : 'L';
            if (upper == 'Z') command = 0;
        }
        end(D2D1_FIGURE_END_OPEN);
        return started_;
    }

private:
    bool skip() {
        const auto next = input_.find_first_not_of(" ,\t\r\n");
        if (next == std::string_view::npos) return false;
        input_.remove_prefix(next);
        return true;
    }

    bool number(float& value) {
        if (!skip()) return false;
        if (input_.front() == '+') input_.remove_prefix(1);
        if (input_.empty()) return false;
        const auto result = std::from_chars(input_.data(), input_.data() + input_.size(), value);
        if (result.ec != std::errc{} || !std::isfinite(value)) return false;
        input_.remove_prefix(static_cast<std::size_t>(result.ptr - input_.data()));
        return true;
    }

    bool flag(bool& value) {
        if (!skip() || (input_.front() != '0' && input_.front() != '1')) return false;
        value = input_.front() == '1';
        input_.remove_prefix(1);
        return true;
    }

    bool point(D2D1_POINT_2F& value, bool relative) {
        if (!number(value.x) || !number(value.y)) return false;
        if (relative) {
            value.x += position_.x;
            value.y += position_.y;
        }
        return true;
    }

    void end(D2D1_FIGURE_END kind) {
        if (active_) sink_.EndFigure(kind);
        active_ = false;
    }

    bool arc(D2D1_POINT_2F& target, bool relative) {
        float rx{}, ry{}, rotation{};
        bool large{}, sweep{};
        if (!number(rx) || !number(ry) || !number(rotation) || !flag(large) || !flag(sweep) ||
            !point(target, relative)) return false;
        rx = std::abs(rx);
        ry = std::abs(ry);
        if (target.x == position_.x && target.y == position_.y) return true;
        if (rx == 0 || ry == 0) {
            sink_.AddLine(target);
            return true;
        }
        const auto theta = rotation * std::numbers::pi_v<float> / 180;
        const auto dx = (position_.x - target.x) / 2;
        const auto dy = (position_.y - target.y) / 2;
        const auto stretch = std::max(1.0f, std::hypot((std::cos(theta) * dx + std::sin(theta) * dy) / rx,
            (-std::sin(theta) * dx + std::cos(theta) * dy) / ry));
        sink_.AddArc({target, {rx * stretch, ry * stretch}, rotation,
            sweep ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
            large ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL});
        return true;
    }

    bool segment(char command, bool relative) {
        D2D1_POINT_2F target = position_;
        if (command == 'M') {
            if (!point(target, relative)) return false;
            end(D2D1_FIGURE_END_OPEN);
            sink_.BeginFigure(target, D2D1_FIGURE_BEGIN_HOLLOW);
            first_ = position_ = target;
            active_ = started_ = true;
            return true;
        }
        if (!started_) return false;
        if (command == 'Z') {
            if (!active_) return false;
            end(D2D1_FIGURE_END_CLOSED);
            position_ = first_;
            return true;
        }
        if (!active_) {
            first_ = position_;
            sink_.BeginFigure(position_, D2D1_FIGURE_BEGIN_HOLLOW);
            active_ = true;
        }
        if (command == 'C' || command == 'S') {
            D2D1_POINT_2F first = position_, second{};
            if (command == 'C' && !point(first, relative)) return false;
            if (command == 'S' && (previous_ == 'C' || previous_ == 'S')) {
                first = {2 * position_.x - control_.x, 2 * position_.y - control_.y};
            }
            if (!point(second, relative) || !point(target, relative)) return false;
            sink_.AddBezier({first, second, target});
            control_ = second;
        } else if (command == 'A') {
            if (!arc(target, relative)) return false;
        } else {
            if (command == 'L') {
                if (!point(target, relative)) return false;
            } else if (command == 'H' || command == 'V') {
                auto& coordinate = command == 'H' ? target.x : target.y;
                float value{};
                if (!number(value)) return false;
                coordinate = relative ? coordinate + value : value;
            } else {
                return false;
            }
            sink_.AddLine(target);
        }
        position_ = target;
        return true;
    }

    std::string_view input_;
    ID2D1GeometrySink& sink_;
    D2D1_POINT_2F position_{}, first_{}, control_{};
    char previous_ = 0;
    bool active_ = false, started_ = false;
};

}

bool parseIconPath(std::string_view data, ID2D1GeometrySink& sink) {
    return PathParser(data, sink).parse();
}

}

