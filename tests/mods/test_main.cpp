// SecondSonPC — the mod loader's tests (sspc_mods_tests): a minimal runner, no framework.
#include "test_main.h"

#include <cstdio>
#include <vector>

namespace SecondSon::Tests {

namespace {
struct Entry {
    const char* name;
    void (*fn)();
};
std::vector<Entry>& Registry() {
    static std::vector<Entry> r;
    return r;
}
int g_failures_in_test = 0;
} // namespace

Register::Register(const char* name, void (*fn)()) {
    Registry().push_back({name, fn});
}

void Fail(const char* file, int line, const char* expr) {
    ++g_failures_in_test;
    std::printf("    FAILED %s:%d: %s\n", file, line, expr);
}

} // namespace SecondSon::Tests

TEST(Runner_Smoke) {
    CHECK(1 + 1 == 2);
}

int main(int argc, char** argv) {
    using namespace SecondSon::Tests;
    const char* only = argc > 1 ? argv[1] : nullptr;
    int passed = 0, failed = 0;
    for (const Entry& e : Registry()) {
        if (only != nullptr && std::string_view(e.name).find(only) == std::string_view::npos) {
            continue;
        }
        g_failures_in_test = 0;
        e.fn();
        if (g_failures_in_test == 0) {
            ++passed;
            std::printf("ok   %s\n", e.name);
        } else {
            ++failed;
            std::printf("FAIL %s\n", e.name);
        }
    }
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed;
}
