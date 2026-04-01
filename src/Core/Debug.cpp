#include "Debug.h"

#ifdef DEBUG_OUTPUT
std::atomic<bool> gDebugOutputEnabled{true};
#endif
