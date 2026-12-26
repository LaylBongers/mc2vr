// Number semantics of the Python reference that the byte-exact outputs depend on: float16 packing
// (struct "e"), math.dist, round(), the float32 shortest repr (templates.round_f32) and repr(float)
// for the TOML dumps. Builds must use IEEE double arithmetic without contraction or x87 excess
// precision (CMake: -ffp-contract=off; 64-bit only, SSE2 doubles).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace mc2vr::assets::py {

// struct.pack("<e", x): IEEE half from a double, round-half-even (CPython PyFloat_Pack2). Throws
// ValueError on overflow (as Python's OverflowError).
std::uint16_t half_from_double(double x);
double half_to_double(std::uint16_t h);
// struct.unpack("<e", struct.pack("<e", x)).
inline double half_round(double x) { return half_to_double(half_from_double(x)); }

// math.dist(p, q) for 3-vectors (CPython's vector_norm: compensated, correctly rounded in practice).
double dist3(const double p[3], const double q[3]);

// round(x, ndigits): correctly rounded to ndigits decimals, half-even on the exact value.
double round_n(double x, int ndigits);

// templates.round_f32: a float32 (held as double) as the shortest %.{6..17}g decimal that packs
// back to the same float32.
double round_f32(double x);

// repr(float): shortest round-trip digits, Python's layout ("1.0", "0.0001", "1e-05", "1e+16").
std::string repr(double x);

// repr(str) for the messages and dumps (single quotes unless the text holds ' and no ").
std::string repr(std::string_view s);

// math.radians(x): x * (pi / 180).
double radians(double x);

// A Python number (int or float) with Python's arithmetic: int op int stays int, anything else is
// float. The reference's matrices mix literal ints (0, 1) with floats, and builtin sum() treats
// them differently (an int prefix summed exactly, then Neumaier-compensated float summation since
// Python 3.12), which shows in the last bit and in the sign of zero.
struct Num {
    bool is_int = false;
    long long i = 0;
    double f = 0.0;
    Num() = default;
    Num(double v) : f(v) {}                                   // NOLINT: implicit, as a Python float
    static Num integer(long long v) { Num n; n.is_int = true; n.i = v; return n; }
    double d() const { return is_int ? double(i) : f; }
};
Num operator*(const Num &a, const Num &b);
Num operator+(const Num &a, const Num &b);
Num operator-(const Num &a, const Num &b);
Num operator-(const Num &a);
// builtin sum(items) (start 0).
Num sum(const Num *items, std::size_t n);
template <class C>
Num sum(const C &c)
{
    return sum(c.data(), c.size());
}

}  // namespace mc2vr::assets::py
