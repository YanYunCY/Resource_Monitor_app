#pragma once

#include <cstdlib>
#include <iostream>
#include <string_view>

namespace test {

inline void require(bool condition, std::string_view message)
{
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

} // namespace test
