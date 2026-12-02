// MSVC's <limits> restores <windows.h>'s min/max macros after its own text.
// libstdc++ undefines them and leaves them undefined, so this file defines
// the macros again after the standard headers, the way that pop does, and
// then includes the header the curl transport uses.

#include <cstddef>
#include <limits>

#define max(a, b) (((a) > (b)) ? (a) : (b))
#define min(a, b) (((a) < (b)) ? (a) : (b))

template <class T>
constexpr T parenthesizedSizeMax() {
  return (std::numeric_limits<T>::max)();
}

#include "curl_windows.hpp"

int main() {
  constexpr auto parenthesized = parenthesizedSizeMax<std::size_t>();
  constexpr auto plain = std::numeric_limits<std::size_t>::max();
  return parenthesized == plain && parenthesized > 0 ? 0 : 1;
}
