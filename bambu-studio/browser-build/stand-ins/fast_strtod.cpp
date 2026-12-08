// strtod, strtof and atof for the browser build, linked with -Wl,--wrap=strtod,--wrap=strtof,--wrap=atof.
// The C library's strtod (musl) reads every number through 128-bit long double arithmetic, which WebAssembly does
// in software (__floatscan, __addtf3, __multf3, fmodl): writing the G-code spent about 4 s of one thread on it for a
// 68-part plate (GCodeEditor::parse_layer_gcode reads each X/Y/Z/E/F with atof). On the desktop long double is the
// x87's hardware type. fast_float (Bambu Studio's own copy, src/fast_float) gives the same correctly rounded value as
// strtod; anything it does not read the same way (hex, inf/nan, overflow, underflow, subnormals, no digits) goes to
// the C library's own strtod, so every result, end pointer and errno is what strtod gives.
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <limits>
#include "fast_float/fast_float.h"

extern "C" double __real_strtod(const char *s, char **end);
extern "C" float __real_strtof(const char *s, char **end);

namespace {
// Parses a plain decimal number at s; false = let the C library read it.
template<typename T> bool fast_read(const char *s, char **end, T &out)
{
    const char *p = s;
    while (std::isspace((unsigned char)*p)) ++p;
    bool neg = false;
    if (*p == '+' || *p == '-') { neg = *p == '-'; ++p; }
    if (!(std::isdigit((unsigned char)*p) || (*p == '.' && std::isdigit((unsigned char)p[1])))) return false;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) return false;
    // The number's last possible character: strtod's input is NUL-terminated and may run on for megabytes (a layer's
    // G-code), so the end handed to from_chars is found here instead of with strlen.
    const char *q = p; bool exp = false;
    for (;; ++q) {
        const char c = *q;
        if (std::isdigit((unsigned char)c) || c == '.') continue;
        if ((c == 'e' || c == 'E') && !exp) { exp = true; if (q[1] == '+' || q[1] == '-') ++q; continue; }
        break;
    }
    T v;
    const auto r = fast_float::from_chars(p, q, v);
    if (r.ec != std::errc() || r.ptr == p) return false;
    if (!std::isfinite(v)) return false;                                   // overflow: ERANGE from the C library
    if (v == 0 ? exp : std::fabs(v) < std::numeric_limits<T>::min()) return false;  // underflow, subnormal
    out = neg ? -v : v;
    if (end) *end = const_cast<char *>(r.ptr);
    return true;
}
}

extern "C" double __wrap_strtod(const char *s, char **end)
{
    double v;
    return fast_read(s, end, v) ? v : __real_strtod(s, end);
}

extern "C" float __wrap_strtof(const char *s, char **end)
{
    float v;
    return fast_read(s, end, v) ? v : __real_strtof(s, end);
}

extern "C" double __wrap_atof(const char *s)
{
    return __wrap_strtod(s, nullptr);
}
