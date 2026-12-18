#include "test_framework.h"
#include <cstdio>

namespace test {
std::vector<Case>& registry() {
    static std::vector<Case> cases;
    return cases;
}
int& failures() {
    static int n = 0;
    return n;
}
void fail(const char* file, int line, const std::string& message) {
    ++failures();
    std::fprintf(stderr, "FAIL %s:%d: %s\n", file, line, message.c_str());
    // Cap the log; continue running the remaining tests.
    if (failures() > 200) std::exit(2);
}
void expectTrue(bool value, const char* expr, const char* file, int line) {
    if (!value) fail(file, line, std::string("expected true: ") + expr);
}
void expectEq(long long a, long long b, const char* exprA, const char* exprB, const char* file, int line) {
    if (a != b) {
        char buf[256];
        std::snprintf(buf, sizeof buf, "%s (%lld, 0x%llX) != %s (%lld, 0x%llX)",
                      exprA, a, (unsigned long long)a, exprB, b, (unsigned long long)b);
        fail(file, line, buf);
    }
}
} // namespace test

int main() {
    // Unbuffered stdout so a crash inside a test still leaves the trace of
    // the test that faulted visible in redirected logs.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("Running %zu tests\n", test::registry().size());
    for (auto& c : test::registry()) {
        int before = test::failures();
        std::printf("[ RUN      ] %s\n", c.name.c_str());
        try {
            c.fn();
        } catch (const std::exception& e) {
            test::fail(__FILE__, __LINE__, std::string("exception: ") + e.what());
        } catch (...) {
            test::fail(__FILE__, __LINE__, "unknown exception");
        }
        std::printf("[ %s ] %s\n", test::failures() == before ? "       OK" : " FAILED", c.name.c_str());
    }
    if (test::failures()) {
        std::printf("%d failure(s)\n", test::failures());
        return 1;
    }
    std::printf("All tests passed\n");
    return 0;
}
