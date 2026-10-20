// PS3 toolchain smoke test. Runs on the target (not required for milestone 1;
// the point right now is that it compiles and links as a PPU ELF).
#include "smoke_lib.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

int main()
{
    auto msg = std::make_unique<std::string>("ps3 cmake smoke");
    const int result = smoke_sum(20, 22);

    std::printf("%s: %d\n", msg->c_str(), result);
    std::printf("endianness=%s pointers=%zu bytes\n",
                (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__) ? "big" : "little",
                sizeof(void*));

    return result == 42 ? EXIT_SUCCESS : EXIT_FAILURE;
}
