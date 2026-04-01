#pragma once

// Debug output infrastructure for Endfield Factory Optimizer
// When DEBUG_OUTPUT is defined at compile time, detailed logging is enabled
// All debug output goes to stderr to avoid interfering with stdout

#ifdef DEBUG_OUTPUT

#include <iostream>
#include <iomanip>
#include <chrono>
#include <sstream>
#include <atomic>

extern std::atomic<bool> gDebugOutputEnabled;

inline void setDebugOutputEnabled(bool enabled) {
    gDebugOutputEnabled.store(enabled, std::memory_order_relaxed);
}

// Helper to get timestamp for debug messages
inline std::string getDebugTimestamp() {
    auto now = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    auto timer = std::chrono::system_clock::to_time_t(now);
    std::tm bt = *std::localtime(&timer);
    
    std::ostringstream oss;
    oss << std::put_time(&bt, "%H:%M:%S");
    oss << '.' << std::setfill('0') << std::setw(3) << ms.count();
    return oss.str();
}

// Main debug logging macro with module prefix and timestamp
#define DEBUG_LOG(module, msg) \
    do { \
        if (gDebugOutputEnabled.load(std::memory_order_relaxed)) { \
            std::cerr << "[" << getDebugTimestamp() << "][" << module << "] " << msg << std::endl; \
        } \
    } while(0)

#else

// When DEBUG_OUTPUT is not defined, all debug macros are no-ops (zero overhead)
inline void setDebugOutputEnabled(bool) {}
#define DEBUG_LOG(module, msg) do {} while(0)

#endif // DEBUG_OUTPUT
