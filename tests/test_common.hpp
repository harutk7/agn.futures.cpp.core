#pragma once

/**
 * @file test_common.hpp
 * @brief Simple test framework without external dependencies.
 */

#include <iostream>
#include <string>
#include <functional>
#include <vector>
#include <chrono>
#include <cmath>
#include <sstream>
#include <filesystem>

namespace test {

// ANSI color codes for terminal output
namespace color {
    inline constexpr const char* reset = "\033[0m";
    inline constexpr const char* red = "\033[31m";
    inline constexpr const char* green = "\033[32m";
    inline constexpr const char* yellow = "\033[33m";
    inline constexpr const char* blue = "\033[34m";
}

struct TestResult {
    std::string name;
    bool passed;
    std::string message;
    double duration_ms;
};

class TestRunner {
public:
    static TestRunner& instance() {
        static TestRunner runner;
        return runner;
    }

    void add_test(const std::string& name, std::function<void()> test) {
        tests_.push_back({name, std::move(test)});
    }

    int run() {
        std::cout << color::blue << "Running " << tests_.size() << " tests...\n"
                  << color::reset;

        int passed = 0;
        int failed = 0;

        for (const auto& [name, test_fn] : tests_) {
            current_test_ = name;
            test_passed_ = true;
            error_message_.clear();

            auto start = std::chrono::high_resolution_clock::now();

            try {
                test_fn();
            } catch (const std::exception& e) {
                test_passed_ = false;
                error_message_ = std::string("Exception: ") + e.what();
            } catch (...) {
                test_passed_ = false;
                error_message_ = "Unknown exception";
            }

            auto end = std::chrono::high_resolution_clock::now();
            double duration = std::chrono::duration<double, std::milli>(end - start).count();

            if (test_passed_) {
                std::cout << color::green << "  ✓ " << color::reset << name
                          << " (" << duration << "ms)\n";
                ++passed;
            } else {
                std::cout << color::red << "  ✗ " << color::reset << name
                          << " (" << duration << "ms)\n";
                if (!error_message_.empty()) {
                    std::cout << "    " << color::red << error_message_ << color::reset << "\n";
                }
                ++failed;
            }

            results_.push_back({name, test_passed_, error_message_, duration});
        }

        std::cout << "\n";
        std::cout << color::green << "Passed: " << passed << color::reset << ", "
                  << color::red << "Failed: " << failed << color::reset << "\n";

        return failed > 0 ? 1 : 0;
    }

    void fail(const std::string& message) {
        test_passed_ = false;
        error_message_ = message;
    }

    [[nodiscard]] bool current_passed() const { return test_passed_; }

private:
    TestRunner() = default;

    std::vector<std::pair<std::string, std::function<void()>>> tests_;
    std::vector<TestResult> results_;
    std::string current_test_;
    bool test_passed_ = true;
    std::string error_message_;
};

struct TestRegistrar {
    TestRegistrar(const std::string& name, std::function<void()> test) {
        TestRunner::instance().add_test(name, std::move(test));
    }
};

}  // namespace test

#define TEST_CASE(name) \
    static void test_##name(); \
    static test::TestRegistrar registrar_##name(#name, test_##name); \
    static void test_##name()

#define ASSERT_TRUE(expr) \
    do { \
        if (!(expr)) { \
            std::ostringstream ss; \
            ss << "ASSERT_TRUE failed: " << #expr << " at " << __FILE__ << ":" << __LINE__; \
            test::TestRunner::instance().fail(ss.str()); \
            return; \
        } \
    } while (0)

#define ASSERT_FALSE(expr) \
    do { \
        if (expr) { \
            std::ostringstream ss; \
            ss << "ASSERT_FALSE failed: " << #expr << " at " << __FILE__ << ":" << __LINE__; \
            test::TestRunner::instance().fail(ss.str()); \
            return; \
        } \
    } while (0)

#define ASSERT_EQ(expected, actual) \
    do { \
        auto _expected = (expected); \
        auto _actual = (actual); \
        if (_expected != _actual) { \
            std::ostringstream ss; \
            ss << "ASSERT_EQ failed: expected " << _expected << " but got " << _actual \
               << " at " << __FILE__ << ":" << __LINE__; \
            test::TestRunner::instance().fail(ss.str()); \
            return; \
        } \
    } while (0)

#define ASSERT_NE(expected, actual) \
    do { \
        if ((expected) == (actual)) { \
            std::ostringstream ss; \
            ss << "ASSERT_NE failed: values are equal at " << __FILE__ << ":" << __LINE__; \
            test::TestRunner::instance().fail(ss.str()); \
            return; \
        } \
    } while (0)

#define ASSERT_LT(a, b) \
    do { \
        if (!((a) < (b))) { \
            std::ostringstream ss; \
            ss << "ASSERT_LT failed: " << (a) << " >= " << (b) \
               << " at " << __FILE__ << ":" << __LINE__; \
            test::TestRunner::instance().fail(ss.str()); \
            return; \
        } \
    } while (0)

#define ASSERT_LE(a, b) \
    do { \
        if (!((a) <= (b))) { \
            std::ostringstream ss; \
            ss << "ASSERT_LE failed: " << (a) << " > " << (b) \
               << " at " << __FILE__ << ":" << __LINE__; \
            test::TestRunner::instance().fail(ss.str()); \
            return; \
        } \
    } while (0)

#define ASSERT_GT(a, b) \
    do { \
        if (!((a) > (b))) { \
            std::ostringstream ss; \
            ss << "ASSERT_GT failed: " << (a) << " <= " << (b) \
               << " at " << __FILE__ << ":" << __LINE__; \
            test::TestRunner::instance().fail(ss.str()); \
            return; \
        } \
    } while (0)

#define ASSERT_GE(a, b) \
    do { \
        if (!((a) >= (b))) { \
            std::ostringstream ss; \
            ss << "ASSERT_GE failed: " << (a) << " < " << (b) \
               << " at " << __FILE__ << ":" << __LINE__; \
            test::TestRunner::instance().fail(ss.str()); \
            return; \
        } \
    } while (0)

#define ASSERT_NEAR(expected, actual, tolerance) \
    do { \
        auto _diff = std::abs((expected) - (actual)); \
        if (_diff > (tolerance)) { \
            std::ostringstream ss; \
            ss << "ASSERT_NEAR failed: expected " << (expected) << " +/- " << (tolerance) \
               << " but got " << (actual) << " (diff=" << _diff << ")" \
               << " at " << __FILE__ << ":" << __LINE__; \
            test::TestRunner::instance().fail(ss.str()); \
            return; \
        } \
    } while (0)

// Helper to create temporary test directories
class TempDir {
public:
    TempDir() {
        path_ = std::filesystem::temp_directory_path() /
                ("wal_test_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(path_);
    }

    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    [[nodiscard]] const std::filesystem::path& path() const { return path_; }
    [[nodiscard]] std::filesystem::path file(const std::string& name) const {
        return path_ / name;
    }

private:
    std::filesystem::path path_;
};

#define RUN_TESTS() \
    int main() { \
        return test::TestRunner::instance().run(); \
    }
