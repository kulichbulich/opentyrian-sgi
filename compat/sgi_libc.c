/*
 * Replacements for libc/libm functions that the deployment target may not have.
 *
 *   sgi_round(), sgi_roundf()  - C99 round(), reached through the macros in
 *                                compat/sgi_compat.h.
 *
 * WHY, in one paragraph, because it is not obvious and it cost a debugging
 * session on real hardware: IRIX links dynamic executables without demanding
 * that every undefined symbol resolve, and rld binds lazily. A function that is
 * in the cross toolchain's sysroot but not in the target's libm therefore
 * builds, links, and runs -- until the first call, which aborts the process
 * with "rld: Fatal Error: attempted access to unresolvable symbol". round() and
 * roundf() are exactly that on an older 6.5: present here, absent there.
 *
 * SGI marks such functions in its own headers with `#pragma optional`, which
 * makes MIPSpro emit a weak reference the program can test before calling. GCC
 * does not implement that pragma, so it emits an ordinary strong reference and
 * the program dies instead. Every symbol this binary needs that carries that
 * pragma is therefore a candidate; see PORTING.md Bug #11 and
 * tools/check-target-symbols.sh, which does the intersection.
 *
 * The implementation below uses only floor(), which is in the IRIX 6.2-era math
 * API (math62.h) and carries no `#pragma optional`. Anything added here must
 * meet the same bar, or it just moves the crash.
 *
 * This translation unit is compiled WITHOUT the -include of sgi_compat.h (see
 * the Makefile), so `round` and `roundf` are not macros here and the names
 * below are the real definitions rather than a recursive redirect.
 */
#include <math.h>

/*
 * C99 7.12.9.6: round to the nearest integer value, rounding halfway cases away
 * from zero, regardless of the current rounding direction.
 *
 * The obvious floor(x + 0.5) is wrong for exactly one magnitude: the largest
 * double below 0.5 (0.49999999999999994), where the addition itself rounds up
 * to 1.0 and floor then answers 1 where round() must answer 0.
 *
 * The guard has to be written as `t - 0.5 > a`, comparing x against the
 * midpoint, and NOT as the tempting `t - a > 0.5`. The latter looks equivalent
 * and silently fails on precisely the input it exists for: 1.0 - 0.49999999999999994
 * is 0.50000000000000005..., which is half an ulp above 0.5 and therefore
 * rounds back to exactly 0.5, so the test never fires. Verified by exhaustive
 * comparison against glibc's round()/roundf() over several million values plus
 * the usual special cases -- with the wrong form it reports two mismatches.
 *
 * `t - 0.5` is exact for every t this can produce: t is integral, and once |t|
 * grows past 2^52 the input was already integral and the comparison is false
 * either way.
 *
 * Working on the magnitude and re-applying the sign at the end is what makes
 * round(-0.49999999999999994) come out as -0.0 rather than +0.0, and it uses no
 * libm call of its own -- fabs() would have been fine, but not needing it keeps
 * this file's dependency list at floor() alone.
 */
double
sgi_round(double x)
{
    double a, t;

    /* Preserves -0.0, which the magnitude path below would turn into +0.0.
       C99 requires round(-0.0) to be -0.0. */
    if (x == 0.0) {
        return x;
    }

    a = (x < 0.0) ? -x : x;
    t = floor(a + 0.5);
    if (t - 0.5 > a) {
        t -= 1.0;
    }

    return (x < 0.0) ? -t : t;
}

/*
 * Computing in double is exact for every float input: a float converts to
 * double losslessly, and the result is an integer well inside double's exact
 * range, so the conversion back cannot round. It also means the inexact-addition
 * case handled above cannot arise here at all -- the largest float below 0.5 is
 * 0.49999997, and 0.49999997 + 0.5 is exact in double.
 */
float
sgi_roundf(float x)
{
    return (float)sgi_round((double)x);
}
