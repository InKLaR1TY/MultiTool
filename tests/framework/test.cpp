#include "test.h"

#include <windows.h>
#include <cstdlib>

#include <exception>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {

class Failure {};

auto& cases() {
    static std::vector<std::pair<const char*, mt::test::Function>> tests;
    return tests;
}

}

namespace mt::test {

Registration::Registration(const char* name, Function function) {
    cases().emplace_back(name, function);
}

void check(bool condition, const char* expression, const char* file, int line) {
    if (!condition) {
        std::cerr << file << ':' << line << ": " << expression << '\n';
        throw Failure{};
    }
}

}

int main() {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    std::size_t failures = 0;
    for (const auto& [name, function] : cases()) {
        try {
            function();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "FAIL " << name << ": " << error.what() << '\n';
        } catch (...) {
            ++failures;
            std::cerr << "FAIL " << name << '\n';
        }
    }
    std::cout << cases().size() - failures << '/' << cases().size() << " passed\n";
    return failures == 0 && !cases().empty() ? 0 : 1;
}

