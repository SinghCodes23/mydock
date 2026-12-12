#pragma once
// Quick answers for the launcher: unit conversions ("5 km to mi", "72 f in c") and the time somewhere else ("time in tokyo",
// "tokyo time", "time pst"). Everything is computed on this PC; nothing is fetched.
#include <string>

namespace mydock {

// q = what was typed (any case). On a match: title = the headline answer, sub = a short explanation, copy = text for Enter.
bool AnswerQuery(const std::wstring& q, std::wstring& title, std::wstring& sub, std::wstring& copy);

}  // namespace mydock
