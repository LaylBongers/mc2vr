// The CPU check, in a file built without AVX (net.cpp is built with AVX2 + FMA).

#include "poser/net.hpp"

namespace mc2vr::poser {

bool cpu_supported()
{
    __builtin_cpu_init();
    return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
}

} // namespace mc2vr::poser
