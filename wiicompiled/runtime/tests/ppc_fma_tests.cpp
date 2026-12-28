// The software fused multiply-add of the x86-64-v2 build (include/isa/ppc_isa_fma.h) against the processor's own FMA,
// bit for bit, with FPSCR[NI]'s flush modes off and on. Built for x86-64-v2 only, so the header picks the software
// version; the reference functions alone may use FMA. Without FMA in the processor there is nothing to compare with:
// the test then only checks a few known answers.
#include "isa/ppc_isa_fma.h"

#include <cpuid.h>

#include <cstdio>
#include <iterator>
#include <random>

#if !RECOMP_PPC_SOFTWARE_FMA
#error "ppc_fma_tests must be built without hardware FMA"
#endif

using PpcSoftFma::Bits;

[[gnu::target("fma"), gnu::noinline]] static uint64_t HardwareDouble(uint64_t a, uint64_t c, uint64_t b) {
    return Bits<uint64_t>(_mm_cvtsd_f64(_mm_fmadd_sd(_mm_set_sd(Bits<double>(a)), _mm_set_sd(Bits<double>(c)),
                                                     _mm_set_sd(Bits<double>(b)))));
}
[[gnu::target("fma"), gnu::noinline]] static __m128 HardwarePair(__m128 a, __m128 c, __m128 b) {
    return _mm_fmadd_ps(a, c, b);
}

static bool HardwareHasFma() {
    unsigned eax, ebx, ecx, edx;
    if (!__get_cpuid(1, &eax, &ebx, &ecx, &edx)) return false;
    constexpr unsigned kNeeded = (1u << 12) | (1u << 27) | (1u << 28);  // FMA, OSXSAVE, AVX
    if ((ecx & kNeeded) != kNeeded) return false;
    unsigned low, high;
    __asm__ __volatile__("xgetbv" : "=a"(low), "=d"(high) : "c"(0));
    return (low & 6u) == 6u;
}

static unsigned failures = 0;
static void Report(const char* what, uint64_t a, uint64_t c, uint64_t b, uint64_t got, uint64_t want, bool flush) {
    if (++failures <= 20)
        std::printf("FAILED %s flush=%d a=%016llx c=%016llx b=%016llx got=%016llx want=%016llx\n", what, flush,
                    (unsigned long long)a, (unsigned long long)c, (unsigned long long)b, (unsigned long long)got,
                    (unsigned long long)want);
}

template <typename Word> static int NanCount(Word a, Word c, Word b, Word infinity) {
    const Word magnitude = Word(~Word{0}) >> 1;
    return ((a & magnitude) > infinity) + ((c & magnitude) > infinity) + ((b & magnitude) > infinity);
}

static void CheckDouble(uint64_t a, uint64_t c, uint64_t b, bool flush) {
    // Which of several NaNs wins depends on the instruction form the compiler picks: not compared.
    if (NanCount<uint64_t>(a, c, b, 0x7FF0000000000000ull) > 1) return;
    const uint64_t want = HardwareDouble(a, c, b);
    const uint64_t got = Bits<uint64_t>(PpcHostFma(Bits<double>(a), Bits<double>(c), Bits<double>(b)));
    const uint64_t exact = Bits<uint64_t>(PpcSoftFma::Exact<double>(Bits<double>(a), Bits<double>(c), Bits<double>(b)));
    if (got != want) Report("double", a, c, b, got, want, flush);
    if ((c & 0x7FFFFFF) == 0) {
        const uint64_t rounded = Bits<uint64_t>(PpcHostFmaRoundedC(Bits<double>(a), Bits<double>(c), Bits<double>(b)));
        if (rounded != want) Report("double, rounded c", a, c, b, rounded, want, flush);
    }
    if (exact != want) Report("double exact", a, c, b, exact, want, flush);
}

static void CheckFloat(uint32_t a, uint32_t c, uint32_t b, uint32_t a1, uint32_t c1, uint32_t b1, bool flush) {
    if (NanCount<uint32_t>(a, c, b, 0x7F800000u) > 1 || NanCount<uint32_t>(a1, c1, b1, 0x7F800000u) > 1) return;
    const auto load = [](uint32_t lane0, uint32_t lane1) {
        return _mm_castsi128_ps(_mm_setr_epi32(int(lane0), int(lane1), 0, 0));
    };
    const uint64_t want = _mm_cvtsi128_si64(_mm_castps_si128(HardwarePair(load(a, a1), load(c, c1), load(b, b1))));
    const uint64_t pair = _mm_cvtsi128_si64(_mm_castps_si128(PpcHostFmaPair(load(a, a1), load(c, c1), load(b, b1))));
    const uint32_t scalar = Bits<uint32_t>(PpcHostFma(Bits<float>(a), Bits<float>(c), Bits<float>(b)));
    const uint32_t exact = Bits<uint32_t>(PpcSoftFma::Exact<float>(Bits<float>(a), Bits<float>(c), Bits<float>(b)));
    if (pair != want) Report("pair", (uint64_t(a1) << 32) | a, (uint64_t(c1) << 32) | c, (uint64_t(b1) << 32) | b, pair, want, flush);
    if (scalar != uint32_t(want)) Report("float", a, c, b, scalar, uint32_t(want), flush);
    if (exact != uint32_t(want)) Report("float exact", a, c, b, exact, uint32_t(want), flush);
}

int main() {
    // (1 + 2^-23)^2 - (1 + 2^-22) = 2^-46, which a rounded product loses.
    if (Bits<uint32_t>(PpcHostFma(Bits<float>(0x3F800001u), Bits<float>(0x3F800001u), Bits<float>(0xBF800002u))) != 0x28800000u)
        Report("known float", 0x3F800001u, 0x3F800001u, 0xBF800002u, 0, 0x28800000u, false);
    // (1 + 2^-52)^2 - (1 + 2^-51) = 2^-104
    if (Bits<uint64_t>(PpcHostFma(Bits<double>(0x3FF0000000000001ull), Bits<double>(0x3FF0000000000001ull),
                                  Bits<double>(0xBFF0000000000002ull))) != 0x3970000000000000ull)
        Report("known double", 0, 0, 0, 0, 0x3970000000000000ull, false);
    if (!HardwareHasFma()) {
        std::printf("No FMA in this processor: only the known answers were checked (%u failures)\n", failures);
        return failures != 0;
    }

    static constexpr uint32_t kFloats[] = {
        0, 1, 2, 0x007FFFFF, 0x00800000, 0x00800001, 0x00FFFFFF, 0x01000000, 0x1F800000, 0x20000000, 0x33800000,
        0x34000000, 0x3EFFFFFF, 0x3F000000, 0x3F7FFFFF, 0x3F800000, 0x3F800001, 0x3FC00000, 0x40000000, 0x4B7FFFFF,
        0x4B800000, 0x5F800000, 0x7F000000, 0x7F7FFFFF, 0x7F800000, 0x7F800001, 0x7FC01234};
    static constexpr uint64_t kDoubles[] = {
        0, 1, 0x000FFFFFFFFFFFFFull, 0x0010000000000000ull, 0x0010000000000001ull, 0x0020000000000000ull,
        0x1FF0000000000000ull, 0x2000000000000000ull, 0x3690000000000000ull, 0x380FFFFFE0000000ull,
        0x3810000000000000ull, 0x3CA0000000000000ull, 0x3FE0000000000000ull, 0x3FEFFFFFFFFFFFFFull,
        0x3FF0000000000000ull, 0x3FF0000000000001ull, 0x3FF0000008000000ull, 0x3FF0000020000000ull,
        0x3FF8000000000000ull, 0x4330000080000000ull, 0x47EFFFFFE0000000ull, 0x5FF0000000000000ull,
        0x7FE0000000000000ull, 0x7FEFFFFFFFFFFFFFull, 0x7FF0000000000000ull, 0x7FF0000000000001ull,
        0x7FF8000000001234ull};
    std::mt19937_64 random(294);
    const unsigned savedControl = _mm_getcsr();
    for (const bool flush : {false, true}) {
        _mm_setcsr(flush ? savedControl | 0x8040u : savedControl & ~0x8040u);
        for (uint32_t a : kFloats) for (uint32_t c : kFloats) for (uint32_t b : kFloats)
        for (uint32_t signs = 0; signs < 8; ++signs)
            CheckFloat(a | (signs << 31), c | (signs >> 1 << 31), b | (signs >> 2 << 31), b, a, c, flush);
        for (uint64_t a : kDoubles) for (uint64_t c : kDoubles) for (uint64_t b : kDoubles)
        for (uint64_t signs = 0; signs < 8; ++signs)
            CheckDouble(a | (signs << 63), c | (signs >> 1 << 63), b | (signs >> 2 << 63), flush);

        for (unsigned n = 0; n < 6000000; ++n) {
            const uint64_t r0 = random(), r1 = random(), r2 = random(), r3 = random();
            // Any bits at all.
            CheckFloat(uint32_t(r0), uint32_t(r1), uint32_t(r2), uint32_t(r0 >> 32), uint32_t(r1 >> 32), uint32_t(r2 >> 32), flush);
            CheckDouble(r0, r1, r2, flush);
            // An addend near the product, few significant bits: ties, cancellation and results around the smallest normal.
            const int exponentA = 1 + int(r3 % 254), low = int((r3 >> 8) % 24), spread = int((r3 >> 16) % 60) - 30;
            const int exponentC = 1 + int((r3 >> 24) % 254);
            const auto clamp = [](int value) { return uint32_t(value < 0 ? 0 : value > 254 ? 254 : value); };
            const uint32_t keep = ~0u << low;
            const uint32_t fa = (uint32_t(r0) & 0x80000000u) | clamp(exponentA) << 23 | (uint32_t(r0) & 0x7FFFFF & keep);
            const uint32_t fc = (uint32_t(r1) & 0x80000000u) | clamp(exponentC) << 23 | (uint32_t(r1) & 0x7FFFFF & keep);
            const uint32_t fb = (uint32_t(r2) & 0x80000000u) | clamp(exponentA + exponentC - 127 + spread) << 23 |
                                (uint32_t(r2) & 0x7FFFFF & keep);
            CheckFloat(fa, fc, fb, fc, fa, fb ^ 0x80000000u, flush);
            // The guest's scalars: singles held in doubles, frC with a 25-bit fraction, any addend.
            const uint64_t da = Bits<uint64_t>(double(Bits<float>(fa))), dc = Bits<uint64_t>(double(Bits<float>(fc)));
            const uint64_t db = Bits<uint64_t>(double(Bits<float>(fb)));
            CheckDouble(da, dc | (r3 >> 40 & 3) << 27, db, flush);
            CheckDouble(da | (r1 >> 32 & 0x1FFFFFFF), dc, db | (r2 >> 32 & 0x1FFFFFFF), flush);
            // Just inside and just outside the operand widths whose product is exact.
            CheckDouble((r0 & 0x800FFFFFFFFFFFFFull & (~0ull << (24 + (r3 >> 50 & 3)))) | 0x3FF0000000000000ull,
                        (r1 & 0x800FFFFFFFFFFFFFull & (~0ull << (25 + (r3 >> 52 & 3)))) | 0x3FF0000000000000ull,
                        (r2 & 0x800FFFFFFFFFFFFFull) | uint64_t(1023 + spread) << 52, flush);
            // Doubles around each other, and products around the smallest normal double.
            const int base = 1 + int((r3 >> 32) % 2046);
            const uint64_t xa = (r0 & 0x800FFFFFFFFFFFFFull) | uint64_t(base) << 52;
            const int other = (r3 & 1) ? 1023 + int((r3 >> 44) % 100) - 50 : 1023 - base + int((r3 >> 44) % 120) - 60;
            const uint64_t xc = (r1 & 0x800FFFFFFFFFFFFFull) | uint64_t(other < 0 ? 0 : other > 2046 ? 2046 : other) << 52;
            const int near = base + other - 1023 + spread * 2;
            CheckDouble(xa, xc, (r2 & 0x800FFFFFFFFFFFFFull) | uint64_t(near < 0 ? 0 : near > 2046 ? 2046 : near) << 52, flush);
        }
    }
    _mm_setcsr(savedControl);
    std::printf("%s (%u failures)\n", failures ? "ppc_fma_tests FAILED" : "ppc_fma_tests passed", failures);
    return failures != 0;
}
