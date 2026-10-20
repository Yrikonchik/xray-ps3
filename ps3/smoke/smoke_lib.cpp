#include "smoke_lib.h"

#include <climits>
#include <string>
#include <vector>

int smoke_sum(int a, int b)
{
    // Exercise libstdc++ (containers, string, heap) to catch link-order breakage.
    std::vector<std::string> names{"ps3", "smoke"};
    SmokePoint p{a, b};
    return p.sum() + static_cast<int>(names.size()) - 2;
}
