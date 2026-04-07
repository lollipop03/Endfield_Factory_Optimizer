/**
 * @file Debug.cpp
 * @brief Debug logging system implementation (compile-time optional)
 */

#include "Debug.h"

#ifdef DEBUG_OUTPUT
namespace Debug {
    std::atomic<bool> outputEnabled{false};
}
#endif
