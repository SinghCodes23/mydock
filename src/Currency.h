#pragma once
// "100 usd in inr": parsed instantly, the rate is fetched only when the user presses Enter (one small request, cached 6 h).
#include <windows.h>

#include <string>

namespace mydock {

// Recognises "100 usd in inr", "5eur to gbp", "250 inr -> usd". `target` = "amount|FROM|TO". Pure parsing, no network.
bool ParseCurrency(const std::wstring& q, std::wstring& title, std::wstring& target);

// Fetches on a worker thread. Posts `msg`: wParam 1 ok / 0 failed, lParam = new std::wstring* (the result line, or the reason).
void CurrencyAsync(HWND hwnd, UINT msg, const std::wstring& target);

}  // namespace mydock
