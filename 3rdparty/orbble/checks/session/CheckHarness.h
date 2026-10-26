// Shared by the offline check executables.
//
// A failed expectation is reported by throwing, and each check's main() turns
// that into a FAIL line and a non-zero exit code, so every check reports the
// same way whichever backend it runs against.
#pragma once

#include <stdexcept>

inline void Require(bool value, const char* description) {
    if (!value) throw std::runtime_error(description);
}
