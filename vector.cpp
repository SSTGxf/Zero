#include <immintrin.h>

// Twelve independent chains keep the two Zen 2 FMA units fed.
// Each lane adds exactly one per iteration. Inputs stay below 2^24.
bool vector_run(int iterations) {
    const auto one = _mm256_set1_ps(1.f);
    __m256 v[12];
    for (int k=0; k<12; ++k) v[k] = _mm256_set1_ps(float(k));
    for (int i=0; i<iterations; ++i) {
#define STEP(k) v[k] = _mm256_fmadd_ps(v[k], one, one)
        STEP(0); STEP(1); STEP(2); STEP(3);
        STEP(4); STEP(5); STEP(6); STEP(7);
        STEP(8); STEP(9); STEP(10); STEP(11);
#undef STEP
    }
    for (int k=0; k<12; ++k) {
        auto expected = _mm256_set1_ps(float(iterations+k));
        if (_mm256_movemask_ps(_mm256_cmp_ps(v[k], expected, _CMP_EQ_OQ)) != 255)
            return false;
    }
    return true;
}
