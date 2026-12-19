#include "core/Version.hpp"

#include <algorithm>
#include <cctype>

namespace mydock::linux_app {
namespace {

bool ParseVersionParts(std::string_view tag, int out[3]) {
    out[0] = out[1] = out[2] = 0;
    size_t i = 0;
    while (i < tag.size() && std::isspace(static_cast<unsigned char>(tag[i]))) ++i;
    if (i < tag.size() && (tag[i] == 'v' || tag[i] == 'V')) ++i;

    int idx = 0;
    bool anyDigit = false;
    bool partDigit = false;
    for (; i < tag.size() && idx < 3; ++i) {
        const unsigned char ch = static_cast<unsigned char>(tag[i]);
        if (std::isdigit(ch)) {
            anyDigit = true;
            partDigit = true;
            if (out[idx] < 100000000) {
                out[idx] = out[idx] * 10 + (ch - '0');
            }
        } else if (ch == '.') {
            if (!partDigit) return false;
            ++idx;
            partDigit = false;
        } else {
            break;  // stop at prerelease/build suffix ("-beta", "+meta", etc.)
        }
    }
    return anyDigit;
}

}  // namespace

bool IsNewerVersion(std::string_view latestTag, std::string_view current) {
    int latest[3]{};
    int cur[3]{};
    if (!ParseVersionParts(latestTag, latest)) return false;
    if (!ParseVersionParts(current, cur)) return false;
    for (int i = 0; i < 3; ++i) {
        if (latest[i] != cur[i]) return latest[i] > cur[i];
    }
    return false;
}

}  // namespace mydock::linux_app
