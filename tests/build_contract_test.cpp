#include <iostream>

int main()
{
#if __cplusplus < 202002L
    std::cerr << "Resource Monitor requires C++20; __cplusplus=" << __cplusplus << '\n';
    return 1;
#else
    std::cout << "C++20 build contract satisfied; __cplusplus=" << __cplusplus << '\n';
    return 0;
#endif
}
