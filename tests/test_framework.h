#pragma once
#include <functional>
#include <iostream>
#include <string>
#include <vector>

namespace test {
struct Case {
    std::string name;
    std::function<void()> fn;
};
std::vector<Case>& registry();
int& failures();

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) { registry().push_back({name, std::move(fn)}); }
};

void fail(const char* file, int line, const std::string& message);
void expectTrue(bool value, const char* expr, const char* file, int line);
void expectEq(long long a, long long b, const char* exprA, const char* exprB, const char* file, int line);
} // namespace test

#define TEST(name) \
    static void test_##name(); \
    static ::test::Registrar registrar_##name(#name, test_##name); \
    static void test_##name()

#define EXPECT_TRUE(x) ::test::expectTrue((x), #x, __FILE__, __LINE__)
#define EXPECT_FALSE(x) ::test::expectTrue(!(x), "!(" #x ")", __FILE__, __LINE__)
#define EXPECT_EQ(a, b) ::test::expectEq(static_cast<long long>(a), static_cast<long long>(b), #a, #b, __FILE__, __LINE__)
