/**
 * @file Debug.cpp
 * @brief Debug logging system implementation (compile-time optional)
 */

#include "core/Debug.h"

#ifdef DEBUG_OUTPUT
namespace Debug {
    std::atomic<bool> outputEnabled{false};
}
#endif
