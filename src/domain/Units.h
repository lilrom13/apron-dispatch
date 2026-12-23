#pragma once

#include <cmath>

namespace apron {

inline constexpr double kLbsPerKg = 2.2046226218;

inline int kgToLbs(int kg) { return static_cast<int>(std::lround(kg * kLbsPerKg)); }
inline int lbsToKg(int lbs) { return static_cast<int>(std::lround(lbs / kLbsPerKg)); }

} // namespace apron
