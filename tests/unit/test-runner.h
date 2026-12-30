// A tiny test runner for the C++ test programs here: TEST(name) registers one test, CHECK, CHECK_EQUAL and
// CHECK_TEXT end it on the first failure, and main runs every test, one test by name, or lists them with --list.
#pragma once

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <string>

static std::map<std::string, std::function<void()>> &tests() {
  static std::map<std::string, std::function<void()>> registered;
  return registered;
}

struct Registration {
  Registration(const char *name, std::function<void()> body) { tests()[name] = std::move(body); }
};

#define TEST(name)                                            \
  static void name();                                         \
  static const Registration registration_##name(#name, name); \
  static void name()

#define CHECK(condition)                                                                 \
  do {                                                                                   \
    if (!(condition)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition); \
      std::exit(1);                                                                      \
    }                                                                                    \
  } while (0)

#define CHECK_EQUAL(actual, expected)                                                                        \
  do {                                                                                                       \
    const auto actual_value = (actual);                                                                      \
    const auto expected_value = (expected);                                                                  \
    if (!(actual_value == expected_value)) {                                                                 \
      std::fprintf(stderr, "%s:%d: CHECK_EQUAL failed: %s\n", __FILE__, __LINE__, #actual " == " #expected); \
      std::exit(1);                                                                                          \
    }                                                                                                        \
  } while (0)

// Like CHECK_EQUAL for two texts, and prints both.
#define CHECK_TEXT(actual, expected)                                                                    \
  do {                                                                                                  \
    const std::string actual_text = (actual);                                                           \
    const std::string expected_text = (expected);                                                       \
    if (actual_text != expected_text) {                                                                 \
      std::fprintf(stderr, "%s:%d: CHECK_TEXT failed: %s\n  actual:   %s\n  expected: %s\n", __FILE__, \
                   __LINE__, #actual, actual_text.c_str(), expected_text.c_str());                      \
      std::exit(1);                                                                                     \
    }                                                                                                   \
  } while (0)

int main(int argc, char **argv) {
  if (argc == 2 && std::strcmp(argv[1], "--list") == 0) {
    for (const auto &[name, body] : tests())
      std::printf("%s\n", name.c_str());
    return 0;
  }
  if (argc == 1) {
    for (const auto &[name, body] : tests())
      body();
    std::printf("%u tests passed\n", static_cast<unsigned>(tests().size()));
    return 0;
  }
  if (argc != 2 || tests().count(argv[1]) == 0) {
    std::fprintf(stderr, "usage: %s [--list | <test name>]\n", argv[0]);
    return 2;
  }
  tests()[argv[1]]();
  return 0;
}
