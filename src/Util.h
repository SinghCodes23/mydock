#pragma once
#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

namespace mydock {

// Drops every page that is not currently needed. Called when entering idle / dormant states.
inline void TrimWorkingSet() {
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

inline std::wstring ToLower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
    return s;
}

inline bool ContainsNoCase(const std::vector<std::wstring>& list, const std::wstring& lowerName) {
    return std::find(list.begin(), list.end(), lowerName) != list.end();
}

}  // namespace mydock
