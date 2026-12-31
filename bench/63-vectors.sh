#!/bin/bash
# The vector operations of SSE, AVX2, FMA and F16C give the values that Clang gives at -O0.
# Usage: 63-vectors.sh CWK [CLANG++]. Environment: DIR (work folder)
cwk=$(realpath "$1") clang=${2:-clang++}; D=${DIR:-$(mktemp -d)}; mkdir -p "$D"; cd "$D" || exit 1; export CWK_CACHE=
for f in avx2 fma f16c; do grep -qw $f /proc/cpuinfo || { echo "skipped, as this processor has no $f"; exit 0; }; done
cat > s.cc <<'X'
#include <immintrin.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstdint>
static uint64_t seed = 88172645463325252ull;
static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return uint32_t(seed >> 11); }
static float value() { static const float odd[] = {0.f, -0.f, INFINITY, -INFINITY, NAN, 1e-40f, 3e38f, 1.f, -1.f}; uint32_t r = rnd(); return r % 5 == 0 ? odd[rnd() % 9] : (int(rnd() % 2000001) - 1000000) / 997.f; }
static __m128 vec() { float f[4] = {value(), value(), value(), value()}; return _mm_loadu_ps(f); }
static __m128i ints() { uint32_t f[4] = {rnd(), rnd(), rnd(), rnd()}; return _mm_loadu_si128((__m128i *)f); }
static uint64_t h = 14695981039346656037ull;
static void add(const void *p, size_t n) { for (size_t i = 0; i < n; ++i) h = (h ^ ((const unsigned char *)p)[i]) * 1099511628211ull; }
// The sign and content of a NaN may differ between compilers
static void see(__m128 v) { float f[4]; _mm_storeu_ps(f, v); for (float &x : f) if (x != x) x = 12345.f; add(f, 16); }
static void bits(__m128 v) { float f[4]; _mm_storeu_ps(f, v); add(f, 16); }
static void see(__m128i v) { char f[16]; _mm_storeu_si128((__m128i *)f, v); add(f, 16); }
static void see(int v) { add(&v, 4); }
static void step(const char *name) { std::printf("%s %016llx\n", name, (unsigned long long)h); }
typedef float F4 __attribute__((vector_size(16))); typedef int I4 __attribute__((vector_size(16)));
typedef double D2 __attribute__((vector_size(16))); typedef long long L2 __attribute__((vector_size(16)));
template <class F> static void run(const char *name, F f) { for (int i = 0; i < 3000; ++i) f(); step(name); }
#define B(name, e) run(name, [] { __m128 a = vec(), b = vec(), c = vec(); (void)a, (void)b, (void)c; see(e); })
#define BI(name, e) run(name, [] { __m128i a = ints(), b = ints(); __m128 f = vec(), g = vec(); (void)a, (void)b, (void)f, (void)g; see(e); })
int main() {
  B("max", _mm_max_ps(a, b)); B("min", _mm_min_ps(a, b)); B("max same", _mm_max_ps(a, a)); B("max const", _mm_max_ps(a, _mm_set1_ps(2))); B("min const", _mm_min_ps(_mm_setzero_ps(), a));
  B("fma", _mm_fmadd_ps(a, b, c)); B("fma aab", _mm_fmadd_ps(a, a, b)); B("fma aaa", _mm_fmadd_ps(a, a, a)); B("fnma", _mm_fnmadd_ps(a, b, c)); B("fms", _mm_fmsub_ps(a, b, c));
  B("blendv", _mm_blendv_ps(a, b, c)); B("blendv same", _mm_blendv_ps(a, a, a)); B("blendv mask", _mm_blendv_ps(a, b, _mm_cmplt_ps(a, b)));
  B("insert 08", _mm_insert_ps(a, b, 0x08)); B("insert d1", _mm_insert_ps(a, b, 0xd1)); B("insert same", _mm_insert_ps(a, a, 0x4e));
  B("sqrt", _mm_sqrt_ps(_mm_andnot_ps(_mm_set1_ps(-0.f), a))); B("movmsk", _mm_movemask_ps(a)); B("rsqrt", _mm_rsqrt_ss(_mm_set_ss(4)));
  B("cmplt", _mm_cmplt_ps(a, b)); B("cmple", _mm_cmple_ps(a, b)); B("cmpeq", _mm_cmpeq_ps(a, a)); B("cmpneq", _mm_cmpneq_ps(a, b)); B("cmpgt", _mm_cmpgt_ps(a, b)); B("cmpge", _mm_cmpge_ps(a, b));
  B("cmpnlt", _mm_cmpnlt_ps(a, b)); B("cmpnle", _mm_cmpnle_ps(a, b)); B("cmpord", _mm_cmpord_ps(a, b)); B("cmpunord", _mm_cmpunord_ps(a, b)); B("ueq", _mm_cmp_ps(a, b, _CMP_EQ_UQ)); B("one", _mm_cmp_ps(a, b, _CMP_NEQ_OQ));
  run("bool vector", [] { F4 a = vec(), b = vec(); I4 lt = a < b, other = a >= b; see(__m128i(lt | (other & 5))); auto k = __builtin_convertvector(a < b, I4); see(__m128i(k)); });
  run("doubles", [] { D2 a = {value(), value()}, b = {value(), value()}; see(__m128i(a < b)); see(__m128i(a == b)); see(__m128i(a != b)); see(_mm_castpd_si128(_mm_cmp_pd(a, b, _CMP_NLE_UQ))); D2 m = _mm_max_pd(a, b), n = _mm_min_pd(a, b); see(__m128i(m > n)); D2 r = _mm_fmadd_pd(__m128d(a), __m128d(b), __m128d(a)); see(__m128i(r < a)); see(__m128i(_mm_sqrt_pd(_mm_and_pd(a, _mm_castsi128_pd(_mm_set1_epi64x(0x7fffffffffffffff)))) > b)); });
  BI("slli", _mm_slli_epi32(a, 7)); BI("srli", _mm_srli_epi32(a, 31)); BI("srai", _mm_srai_epi32(a, 5)); BI("slli 40", _mm_slli_epi32(a, 40)); BI("srai 40", _mm_srai_epi32(a, 40));
  BI("variable shifts", _mm_xor_si128(_mm_slli_epi32(a, int(rnd() % 40)), _mm_xor_si128(_mm_srli_epi32(a, int(rnd() % 40)), _mm_srai_epi32(b, int(rnd() % 40)))));
  BI("cvtdq", _mm_cvtepi32_ps(a)); BI("shuffle", _mm_shuffle_epi8(a, b)); BI("cvtt", _mm_cvttps_epi32(f)); BI("minu", _mm_min_epu32(a, b)); BI("maxu", _mm_max_epu32(a, b)); BI("mins", _mm_min_epi32(a, b)); BI("maxs", _mm_max_epi32(a, b));
  BI("ps2ph", _mm_cvtps_ph(f, 0)); BI("ps2ph 3", _mm_cvtps_ph(f, 3)); BI("ph2ps", _mm_cvtph_ps(a)); BI("ph2ps mem", _mm_cvtph_ps(_mm_loadl_epi64(&b)));
}
X
echo 'int other() { return 1; }' > t.cc
flags="-std=c++17 -mavx2 -mfma -mf16c -O0 -w"
"$clang" $flags s.cc t.cc -o ref && ./ref > ref.txt || exit 1
CWK_TPDE_LOG=1 "$cwk" -once -objdir o -o app -- $flags s.cc t.cc > build.log 2>&1 || { tail -5 build.log; exit 1; }
./app > app.txt; diff ref.txt app.txt | sed 's/^/WRONG /' | head -20
grep -h 'Failed to compile' o/*.log && { echo "WRONG: LLVM had to help"; exit 1; }
cmp -s ref.txt app.txt && echo "$(wc -l < ref.txt) operations, all as with Clang"
