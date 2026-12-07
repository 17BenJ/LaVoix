#include "BuildInfo.h"

// Set for this one file by CMakeLists.txt.
#ifndef LAVOIX_BUILD_ID
 #define LAVOIX_BUILD_ID "local"
#endif

#ifndef LAVOIX_VERSION
 #define LAVOIX_VERSION "0.0.0"
#endif

const char* buildInfo::id() noexcept
{
    return LAVOIX_BUILD_ID;
}

const char* buildInfo::version() noexcept
{
    return LAVOIX_VERSION;
}
