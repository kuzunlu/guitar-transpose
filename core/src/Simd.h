#pragma once

// Sums of products, four at a time. The compiler may not do this by itself, because it changes the order of the
// additions (the result differs only in the last digit). Internal to tp_core.

#if defined(_M_X64) || defined(__SSE2__)
    #include <emmintrin.h>
    #define TP_SSE2 1
#endif

namespace tp::detail
{

inline float dot(const float* a, const float* b, int n)
{
    int i = 0;
    float sum = 0.0f;
#ifdef TP_SSE2
    __m128 s0 = _mm_setzero_ps(), s1 = _mm_setzero_ps();
    for (; i + 8 <= n; i += 8)
    {
        s0 = _mm_add_ps(s0, _mm_mul_ps(_mm_loadu_ps(a + i), _mm_loadu_ps(b + i)));
        s1 = _mm_add_ps(s1, _mm_mul_ps(_mm_loadu_ps(a + i + 4), _mm_loadu_ps(b + i + 4)));
    }
    if (i + 4 <= n)
    {
        s0 = _mm_add_ps(s0, _mm_mul_ps(_mm_loadu_ps(a + i), _mm_loadu_ps(b + i)));
        i += 4;
    }
    alignas(16) float t[4];
    _mm_store_ps(t, _mm_add_ps(s0, s1));
    sum = (t[0] + t[1]) + (t[2] + t[3]);
#endif
    for (; i < n; ++i)
        sum += a[i] * b[i];
    return sum;
}

// The sum of (a + t (b - a)) x over 8 values: a filter between two filters.
inline float dotBetween8(const float* a, const float* b, float t, const float* x)
{
#ifdef TP_SSE2
    const __m128 mt = _mm_set1_ps(t);
    const __m128 a0 = _mm_loadu_ps(a), a1 = _mm_loadu_ps(a + 4);
    const __m128 h0 = _mm_add_ps(a0, _mm_mul_ps(mt, _mm_sub_ps(_mm_loadu_ps(b), a0)));
    const __m128 h1 = _mm_add_ps(a1, _mm_mul_ps(mt, _mm_sub_ps(_mm_loadu_ps(b + 4), a1)));
    alignas(16) float s[4];
    _mm_store_ps(s, _mm_add_ps(_mm_mul_ps(h0, _mm_loadu_ps(x)), _mm_mul_ps(h1, _mm_loadu_ps(x + 4))));
    return (s[0] + s[1]) + (s[2] + s[3]);
#else
    float sum = 0.0f;
    for (int k = 0; k < 8; ++k)
        sum += (a[k] + t * (b[k] - a[k])) * x[k];
    return sum;
#endif
}

} // namespace tp::detail
