// SecondSonPC — the mod loader's tests: TEST(name) { CHECK(expr); } (tests/mods/test_main.cpp runs them).
#pragma once

#include <string_view>

namespace SecondSon::Tests {
struct Register {
    Register(const char* name, void (*fn)());
};
void Fail(const char* file, int line, const char* expr);
} // namespace SecondSon::Tests

#define TEST(name)                                                                                                     \
    static void name();                                                                                                \
    static ::SecondSon::Tests::Register name##_registration(#name, &name);                                             \
    static void name()

#define CHECK(expr)                                                                                                    \
    do {                                                                                                               \
        if (!(expr)) {                                                                                                 \
            ::SecondSon::Tests::Fail(__FILE__, __LINE__, #expr);                                                       \
        }                                                                                                              \
    } while (0)
