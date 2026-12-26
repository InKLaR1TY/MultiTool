#pragma once

namespace mt::test {

using Function = void (*)();

class Registration {
public:
    Registration(const char* name, Function function);
};

void check(bool condition, const char* expression, const char* file, int line);

}

#define MT_TEST(name) \
    static void name(); \
    static const ::mt::test::Registration register_##name(#name, name); \
    static void name()

#define MT_CHECK(...) ::mt::test::check(static_cast<bool>((__VA_ARGS__)), #__VA_ARGS__, __FILE__, __LINE__)
#define MT_EQ(left, right) MT_CHECK((left) == (right))

