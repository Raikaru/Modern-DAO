#include <Windows.h>
#include <cstdio>
#include <vector>
#include <type_traits>
#include <cstdint>
#ifndef _M_X64
#error This check requires a native x64 compiler.
#endif
static_assert(sizeof(void*) == 8 && sizeof(long) == 4 && sizeof(wchar_t) == 2, "Win64 LLP64 is required");
int main() {
    std::vector<unsigned int> sample{17, 8};
    std::printf("MSVC %d  Win64 pointer %zu  long %zu  size_t %zu  wchar_t %zu  STL vector %zu  test %u\n",
                  _MSC_FULL_VER, sizeof(void*), sizeof(long), sizeof(size_t), sizeof(wchar_t), sizeof(sample), sample[0] + sample[1]);
    return sample[0] + sample[1] == 25 ? 0 : 1;
}
