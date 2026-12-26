#pragma once

#include "setup/session.h"

namespace mt::studio {

class Modules {
public:
    Json list();
    Json measure(const Json& selected);
    void apply(const Json& selected, bool download, std::function<void(Json)> post);

    static void changeEngine(std::string id, bool remove, std::function<void(Json)> post);

    static std::filesystem::path program();
    static std::filesystem::path homeInside(const std::filesystem::path& chosen);
    static std::string homeProblem(const std::filesystem::path& home);
    static bool move(const std::filesystem::path& home);

private:
    const setup::Session& session();
    std::optional<setup::Session> session_;
};

}
