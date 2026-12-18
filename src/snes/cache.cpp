#include "snes/cache.h"

namespace RetroRecomp::snes {
std::string snesCacheKey(const std::string& romSha256, const char* guestStateLayout,
                         const char* hostBackend) {
    return std::string("snes-") + (guestStateLayout ? guestStateLayout : "unknown") + "-" +
           (hostBackend ? hostBackend : "unknown") + "-v" + std::to_string(kSnesCacheVersion) +
           "-" + romSha256;
}
} // namespace RetroRecomp::snes
