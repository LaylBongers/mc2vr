#include "assets/pynum.hpp"

#include <cfloat>
#include <charconv>
#include <cmath>
#include <cstring>

#include "assets/common.hpp"

namespace mc2vr::assets::py {

std::uint16_t half_from_double(double x)
{
    // CPython PyFloat_Pack2
    unsigned short sign, bits;
    int e;
    if (x == 0.0) {
        sign = std::signbit(x) ? 1 : 0;
        e = 0;
        bits = 0;
    } else if (std::isinf(x)) {
        sign = x < 0.0;
        e = 0x1f;
        bits = 0;
    } else if (std::isnan(x)) {
        sign = std::signbit(x) ? 1 : 0;
        e = 0x1f;
        bits = 512;
    } else {
        sign = x < 0.0;
        if (sign)
            x = -x;
        double f = std::frexp(x, &e);
        f *= 2.0;
        e--;
        if (e >= 16)
            throw ValueError("float too large to pack with e format");
        else if (e < -25) {
            f = 0.0;
            e = 0;
        } else if (e < -14) {
            f = std::ldexp(f, 14 + e);
            e = 0;
        } else {
            e += 15;
            f -= 1.0;
        }
        f *= 1024.0;
        bits = (unsigned short)f;
        f -= bits;
        if (f > 0.5 || (f == 0.5 && bits % 2 == 1)) {
            ++bits;
            if (bits == 1024) {
                bits = 0;
                ++e;
                if (e == 31)
                    throw ValueError("float too large to pack with e format");
            }
        }
    }
    return std::uint16_t(bits | (e << 10) | (sign << 15));
}

double half_to_double(std::uint16_t h)
{
    int sign = h >> 15, e = (h >> 10) & 0x1f, f = h & 0x3ff;
    double x;
    if (e == 0x1f)
        x = f ? NAN : INFINITY;
    else if (e == 0)
        x = std::ldexp(double(f), -24);
    else
        x = std::ldexp(double(f | 0x400), e - 25);
    return sign ? -x : x;
}

namespace {

struct DL {
    double hi, lo;
};
DL dl_fast_sum(double a, double b)
{
    double x = a + b;
    double y = (a - x) + b;
    return {x, y};
}
DL dl_mul(double x, double y)
{
    double z = x * y;
    double zz = std::fma(x, y, -z);
    return {z, zz};
}

double vector_norm(int n, double *vec, double max, bool found_nan)
{
    double x, h, scale, csum = 1.0, frac1 = 0.0, frac2 = 0.0;
    DL pr, sm;
    int max_e;
    if (std::isinf(max))
        return max;
    if (found_nan)
        return NAN;
    if (max == 0.0 || n <= 1)
        return max;
    std::frexp(max, &max_e);
    if (max_e < -1023) {
        for (int i = 0; i < n; i++)
            vec[i] /= DBL_MIN;
        return DBL_MIN * vector_norm(n, vec, max / DBL_MIN, found_nan);
    }
    scale = std::ldexp(1.0, -max_e);
    for (int i = 0; i < n; i++) {
        x = vec[i];
        x *= scale;
        pr = dl_mul(x, x);
        sm = dl_fast_sum(csum, pr.hi);
        csum = sm.hi;
        frac1 += pr.lo;
        frac2 += sm.lo;
    }
    h = std::sqrt(csum - 1.0 + (frac1 + frac2));
    pr = dl_mul(-h, h);
    sm = dl_fast_sum(csum, pr.hi);
    csum = sm.hi;
    frac1 += pr.lo;
    frac2 += sm.lo;
    x = csum - 1.0 + (frac1 + frac2);
    h += x / (2.0 * h);
    return h / scale;
}

}  // namespace

double dist3(const double p[3], const double q[3])
{
    double diffs[3], max = 0.0;
    bool found_nan = false;
    for (int i = 0; i < 3; i++) {
        double x = std::fabs(p[i] - q[i]);
        diffs[i] = x;
        found_nan |= std::isnan(x);
        if (x > max)
            max = x;
    }
    return vector_norm(3, diffs, max, found_nan);
}

double round_n(double x, int ndigits)
{
    if (!std::isfinite(x))
        return x;
    char buf[400];
    auto r = std::to_chars(buf, buf + sizeof buf, x, std::chars_format::fixed, ndigits);
    double out = 0.0;
    std::from_chars(buf, r.ptr, out);
    if (out == 0.0)   // round() keeps the sign of zero
        out = std::copysign(0.0, x);
    return out;
}

double round_f32(double x)
{
    float want = float(x);
    for (int n = 6; n < 18; n++) {
        char buf[64];
        auto r = std::to_chars(buf, buf + sizeof buf, x, std::chars_format::general, n);
        double s = 0.0;
        std::from_chars(buf, r.ptr, s);
        float got = float(s);
        if (std::memcmp(&got, &want, 4) == 0)
            return s;
    }
    return x;
}

std::string repr(double x)
{
    if (std::isnan(x))
        return "nan";
    if (std::isinf(x))
        return x < 0 ? "-inf" : "inf";
    char buf[64];
    auto r = std::to_chars(buf, buf + sizeof buf, x, std::chars_format::scientific);
    std::string s(buf, r.ptr);
    std::string sign;
    if (s[0] == '-') {
        sign = "-";
        s.erase(0, 1);
    }
    auto epos = s.find('e');
    std::string mant = s.substr(0, epos);
    int exp10 = std::stoi(s.substr(epos + 1));
    std::string digits;
    for (char c : mant)
        if (c != '.')
            digits.push_back(c);
    while (digits.size() > 1 && digits.back() == '0')
        digits.pop_back();
    int decpt = exp10 + 1;   // value = 0.digits x 10^decpt
    int nd = int(digits.size());
    std::string out;
    if (x == 0.0) {
        out = "0.0";
    } else if (decpt <= -4 || decpt > 16) {
        out = digits.substr(0, 1);
        if (nd > 1)
            out += "." + digits.substr(1);
        int e = decpt - 1;
        char eb[16];
        std::snprintf(eb, sizeof eb, "e%c%02d", e < 0 ? '-' : '+', e < 0 ? -e : e);
        out += eb;
    } else if (decpt <= 0) {
        out = "0." + std::string(-decpt, '0') + digits;
    } else if (decpt >= nd) {
        out = digits + std::string(decpt - nd, '0') + ".0";
    } else {
        out = digits.substr(0, decpt) + "." + digits.substr(decpt);
    }
    return sign + out;
}

std::string repr(std::string_view s)
{
    bool has_single = s.find('\'') != std::string_view::npos;
    bool has_double = s.find('"') != std::string_view::npos;
    char q = (has_single && !has_double) ? '"' : '\'';
    std::string out(1, q);
    for (unsigned char c : s) {
        if (c == '\\')
            out += "\\\\";
        else if (c == q)
            out += std::string("\\") + char(q);
        else if (c == '\n')
            out += "\\n";
        else if (c == '\r')
            out += "\\r";
        else if (c == '\t')
            out += "\\t";
        else if (c < 0x20 || c == 0x7f) {
            char b[8];
            std::snprintf(b, sizeof b, "\\x%02x", c);
            out += b;
        } else
            out.push_back(char(c));
    }
    out.push_back(q);
    return out;
}

double radians(double x)
{
    static const double deg_to_rad = 3.141592653589793238462643383279502884 / 180.0;
    return x * deg_to_rad;
}

Num operator*(const Num &a, const Num &b)
{
    if (a.is_int && b.is_int)
        return Num::integer(a.i * b.i);
    return Num(a.d() * b.d());
}

Num operator+(const Num &a, const Num &b)
{
    if (a.is_int && b.is_int)
        return Num::integer(a.i + b.i);
    return Num(a.d() + b.d());
}

Num operator-(const Num &a, const Num &b)
{
    if (a.is_int && b.is_int)
        return Num::integer(a.i - b.i);
    return Num(a.d() - b.d());
}

Num operator-(const Num &a)
{
    if (a.is_int)
        return Num::integer(-a.i);
    return Num(-a.f);
}

Num sum(const Num *items, std::size_t n)
{
    // CPython builtin_sum_impl: the int fast path, then the compensated float path.
    std::size_t k = 0;
    long long i_result = 0;
    for (; k < n && items[k].is_int; k++)
        i_result += items[k].i;
    if (k == n)
        return Num::integer(i_result);
    double hi = double(i_result) + items[k].f, lo = 0.0;   // PyNumber_Add(int, float)
    for (k++; k < n; k++) {
        double x = items[k].d();
        double t = hi + x;
        if (std::fabs(hi) >= std::fabs(x))
            lo += (hi - t) + x;
        else
            lo += (x - t) + hi;
        hi = t;
    }
    if (lo != 0.0 && std::isfinite(lo))
        return Num(hi + lo);
    return Num(hi);
}

}  // namespace mc2vr::assets::py
