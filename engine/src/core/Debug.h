/**
 * @file Debug.h
 * @brief Debug output infrastructure with runtime enable/disable control
 * 
 * When DEBUG_OUTPUT is defined at compile time, detailed logging is available.
 * Output can be controlled at runtime via Debug::setOutputEnabled().
 * All debug output goes to stderr to avoid interfering with stdout.
 */
#pragma once

#ifdef DEBUG_OUTPUT

#include <iostream>
#include <iomanip>
#include <chrono>
#include <sstream>
#include <atomic>

/**
 * @namespace Debug
 * @brief Runtime debug output control for diagnostic logging
 */
namespace Debug {
    /// Global atomic flag controlling whether debug output is enabled
    extern std::atomic<bool> outputEnabled;
    
    /**
     * @brief Enable or disable debug output at runtime
     * @param enabled true to enable debug logging, false to disable
     */
    inline void setOutputEnabled(bool enabled) noexcept {
        outputEnabled.store(enabled, std::memory_order_relaxed);
    }
    
    /**
     * @brief Check if debug output is currently enabled
     * @return true if debug logging is active, false otherwise
     */
    inline bool isOutputEnabled() noexcept {
        return outputEnabled.load(std::memory_order_relaxed);
    }
}

/**
 * @brief Gets current timestamp formatted for debug messages
 * @return Timestamp string in HH:MM:SS.mmm format
 */
inline std::string getDebugTimestamp() {
    auto now = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    auto timer = std::chrono::system_clock::to_time_t(now);
    
    // Use thread-safe localtime
    std::tm bt;
#ifdef _WIN32
    localtime_s(&bt, &timer);  // Windows thread-safe version
#else
    localtime_r(&timer, &bt);  // POSIX thread-safe version
#endif
    
    std::ostringstream oss;
    oss << std::put_time(&bt, "%H:%M:%S");
    oss << '.' << std::setfill('0') << std::setw(3) << ms.count();
    return oss.str();
}

/**
 * @brief Main debug logging macro with module prefix and timestamp
 * @param module Module name (e.g., "SA", "ROUTER", "GUI")
 * @param msg Message to log (supports stream operators)
 * 
 * Example: DEBUG_LOG("SA", "Temperature: " << temp << ", Energy: " << energy);
 */
#define DEBUG_LOG(module, msg) \
    do { \
        if (Debug::isOutputEnabled()) { \
            std::cerr << "[" << getDebugTimestamp() << "][" << module << "] " << msg << std::endl; \
        } \
    } while(0)

#else

/// When DEBUG_OUTPUT is not defined, all debug macros compile to no-ops (zero overhead)
namespace Debug {
    /// @brief No-op when debug is disabled
    inline void setOutputEnabled(bool) noexcept {}
    /// @brief Always returns false when debug is disabled
    inline bool isOutputEnabled() noexcept { return false; }
}
/// No-op macro when debug output is disabled
#define DEBUG_LOG(module, msg) do {} while(0)

#endif // DEBUG_OUTPUT
