/**
 * @file TestAssert.h
 * @brief Shared lightweight C++ test assertion macros with value diagnostics.
 */
#pragma once

#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include <type_traits>

namespace TestAssertDetail {

template <typename T, typename = void>
struct IsStreamable : std::false_type {};

template <typename T>
struct IsStreamable<T, std::void_t<decltype(std::declval<std::ostream&>() << std::declval<const T&>())>>
    : std::true_type {};

template <typename T>
std::string formatValue(const T& value) {
    std::ostringstream oss;
    oss << std::boolalpha;
    if constexpr (std::is_enum_v<T>) {
        oss << static_cast<std::underlying_type_t<T>>(value);
    } else if constexpr (IsStreamable<T>::value) {
        oss << value;
    } else {
        oss << "<unprintable>";
    }
    return oss.str();
}

template <typename A, typename B>
[[noreturn]] void failBinary(const char* macroName,
                             const char* lhsExpr,
                             const char* rhsExpr,
                             const char* op,
                             const A& lhs,
                             const B& rhs,
                             const char* file,
                             int line) {
    std::cerr << macroName << " failed at " << file << ":" << line << "\n"
              << "  Expected: (" << lhsExpr << ") " << op << " (" << rhsExpr << ")\n"
              << "  Actual:   " << formatValue(lhs) << " vs " << formatValue(rhs) << "\n";
    std::exit(1);
}

[[noreturn]] inline void failCondition(const char* condExpr, const char* file, int line) {
    std::cerr << "CHECK failed at " << file << ":" << line << ": " << condExpr << "\n";
    std::exit(1);
}

} // namespace TestAssertDetail

#define CHECK(cond)                                                                \
    do {                                                                           \
        if (!(cond)) {                                                             \
            ::TestAssertDetail::failCondition(#cond, __FILE__, __LINE__);          \
        }                                                                          \
    } while (0)

#define CHECK_BINARY_OP(macroName, lhs, rhs, op)                                   \
    do {                                                                           \
        const auto& testAssertLhs = (lhs);                                         \
        const auto& testAssertRhs = (rhs);                                         \
        if (!(testAssertLhs op testAssertRhs)) {                                   \
            ::TestAssertDetail::failBinary(                                        \
                macroName, #lhs, #rhs, #op, testAssertLhs, testAssertRhs, __FILE__, __LINE__); \
        }                                                                          \
    } while (0)

#define CHECK_EQ(lhs, rhs) CHECK_BINARY_OP("CHECK_EQ", lhs, rhs, ==)
#define CHECK_NE(lhs, rhs) CHECK_BINARY_OP("CHECK_NE", lhs, rhs, !=)
#define CHECK_LT(lhs, rhs) CHECK_BINARY_OP("CHECK_LT", lhs, rhs, <)
#define CHECK_LE(lhs, rhs) CHECK_BINARY_OP("CHECK_LE", lhs, rhs, <=)
#define CHECK_GT(lhs, rhs) CHECK_BINARY_OP("CHECK_GT", lhs, rhs, >)
#define CHECK_GE(lhs, rhs) CHECK_BINARY_OP("CHECK_GE", lhs, rhs, >=)
