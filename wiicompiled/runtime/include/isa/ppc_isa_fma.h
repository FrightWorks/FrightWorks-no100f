#pragma once
// Fused multiply-add for the guest's fmadd and ps_madd families. A build with hardware FMA (x86-64-v3, AArch64) uses
// it. The x86-64-v2 build, for processors without AVX2 and FMA, gets the same bits from the code below: a plain
// a * c + b rounds twice, which moves guest results by an ULP and lets positions and timers drift from the other build.
//
// The common case costs one multiply, one add and an integer test that the result has one rounding. Ties and full-width
// doubles take error-free sums (WideDouble, SettleTie), and what is left (NaN, infinity, results near the ends of the
// range) an exact integer version. The tests are on bits, not floats, and the error-free sums ask for precise math, so
// -ffast-math in the including file can't remove them.
// The host rounds to nearest (the runtime never changes MXCSR's rounding mode); FTZ and DAZ follow FPSCR[NI] and are
// honoured as hardware FMA does. tests/ppc_fma_tests.cpp compares every path with the processor's own FMA.

#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>

#if defined(__x86_64__)
#include <immintrin.h>
#endif

#if defined(__x86_64__) && !defined(__FMA__)
#define RECOMP_PPC_SOFTWARE_FMA 1
// The checks make these bodies big enough for the compiler to stop inlining them, and a call costs more than they do.
#define RECOMP_PPC_FMA_INLINE __attribute__((always_inline)) inline
#else
#define RECOMP_PPC_SOFTWARE_FMA 0
#define RECOMP_PPC_FMA_INLINE inline
#endif

#if RECOMP_PPC_SOFTWARE_FMA

namespace PpcSoftFma {

template <typename To, typename From>
inline To Bits(From value) {
    static_assert(sizeof(To) == sizeof(From));
    To result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

template <typename T> struct Format;
template <> struct Format<double> {
    using Word = uint64_t;
    static constexpr int kFractionBits = 52, kBias = 1023;
};
template <> struct Format<float> {
    using Word = uint32_t;
    static constexpr int kFractionBits = 23, kBias = 127;
};

inline int TopBit(unsigned __int128 value) {
    const uint64_t high = static_cast<uint64_t>(value >> 64);
    return high ? 127 - __builtin_clzll(high) : 63 - __builtin_clzll(static_cast<uint64_t>(value));
}

// a * c + b, exact until the one rounding to T.
template <typename T>
[[gnu::noinline, gnu::cold]] T Exact(T a, T c, T b) {
    using F = Format<T>;
    using Word = typename F::Word;
    constexpr int kSignShift = sizeof(Word) * 8 - 1;
    constexpr Word kSign = Word{1} << kSignShift;
    constexpr Word kFraction = (Word{1} << F::kFractionBits) - 1;
    constexpr Word kInfinity = static_cast<Word>(~kSign & ~kFraction);
    constexpr Word kQuiet = Word{1} << (F::kFractionBits - 1);
    constexpr int kMinExponent = 1 - F::kBias, kMaxExponent = F::kBias;

    const uint32_t control = _mm_getcsr();
    const bool flushResult = (control & 0x8000u) != 0, flushInputs = (control & 0x0040u) != 0;
    Word words[3] = {Bits<Word>(a), Bits<Word>(c), Bits<Word>(b)};
    // x86 passes on the first NaN operand, quieted.
    for (Word word : words) {
        if ((word & ~kSign) > kInfinity) return Bits<T>(static_cast<Word>(word | kQuiet));
    }
    if (flushInputs) {
        for (Word& word : words) {
            if ((word & kInfinity) == 0) word &= kSign;
        }
    }
    const Word productSign = (words[0] ^ words[1]) & kSign, addendSign = words[2] & kSign;
    const Word magnitudeA = words[0] & ~kSign, magnitudeC = words[1] & ~kSign, magnitudeB = words[2] & ~kSign;
    const T invalid = Bits<T>(static_cast<Word>(kSign | kInfinity | kQuiet));
    if (magnitudeA == kInfinity || magnitudeC == kInfinity) {
        if (magnitudeA == 0 || magnitudeC == 0) return invalid;
        if (magnitudeB == kInfinity && addendSign != productSign) return invalid;
        return Bits<T>(static_cast<Word>(productSign | kInfinity));
    }
    if (magnitudeB == kInfinity) return Bits<T>(words[2]);

    // value = significand * 2^exponent
    const auto split = [](Word magnitude, int& exponent) -> uint64_t {
        const int field = static_cast<int>(magnitude >> F::kFractionBits);
        exponent = (field ? field : 1) - F::kBias - F::kFractionBits;
        return field ? (magnitude & kFraction) | (Word{1} << F::kFractionBits) : magnitude;
    };
    int exponentA, exponentC, exponentB;
    unsigned __int128 product = split(magnitudeA, exponentA);
    product *= split(magnitudeC, exponentC);
    unsigned __int128 addend = split(magnitudeB, exponentB);
    int exponent = exponentA + exponentC;
    Word sign = productSign;
    if (product == 0 && addend == 0) return Bits<T>(static_cast<Word>(productSign & addendSign));

    // Top bit to 125 in both (room for the carry), then line up the smaller one, keeping what falls off as a sticky bit.
    const auto normalize = [](unsigned __int128& value, int& valueExponent) {
        const int shift = 125 - TopBit(value);
        value <<= shift;
        valueExponent -= shift;
    };
    if (product != 0) normalize(product, exponent);
    if (addend != 0) normalize(addend, exponentB);
    unsigned __int128 sum;
    if (addend == 0) {
        sum = product;
    } else if (product == 0) {
        sum = addend;
        exponent = exponentB;
        sign = addendSign;
    } else {
        if (exponentB > exponent || (exponentB == exponent && addend > product)) {
            std::swap(product, addend);
            std::swap(exponent, exponentB);
            sign = addendSign;
        }
        const int distance = exponent - exponentB;
        if (distance > 0) {
            addend = distance > 127
                ? 1
                : (addend >> distance) | ((addend & ((static_cast<unsigned __int128>(1) << distance) - 1)) != 0);
        }
        sum = productSign == addendSign ? product + addend : product - addend;
        if (sum == 0) return T(0);
    }

    const int top = TopBit(sum);
    // Rounded to nearest even with `shift` low bits dropped.
    const auto rounded = [&sum](int shift) -> uint64_t {
        if (shift > 127) return 0;
        if (shift <= 0) return static_cast<uint64_t>(sum << -shift);
        const unsigned __int128 half = static_cast<unsigned __int128>(1) << (shift - 1);
        const unsigned __int128 rest = sum & ((half << 1) - 1);
        const uint64_t kept = static_cast<uint64_t>(sum >> shift);
        return kept + (rest > half || (rest == half && (kept & 1)));
    };
    const int unrounded = top + exponent;
    int resultExponent = unrounded;
    uint64_t significand = rounded(top - F::kFractionBits);
    if (significand >> (F::kFractionBits + 1)) {
        significand >>= 1;
        ++resultExponent;
    }
    if (resultExponent < kMinExponent) {  // x86 decides this after rounding
        if (flushResult) return Bits<T>(sign);
        return Bits<T>(static_cast<Word>(sign | rounded(top - F::kFractionBits + kMinExponent - unrounded)));
    }
    if (resultExponent > kMaxExponent) return Bits<T>(static_cast<Word>(sign | kInfinity));
    return Bits<T>(static_cast<Word>(sign | (static_cast<Word>(resultExponent + F::kBias) << F::kFractionBits) |
                                     (static_cast<Word>(significand) & kFraction)));
}

inline constexpr uint64_t kSignBit = 0x8000000000000000ull;

// x + y = sum + error, exactly (Knuth's TwoSum).
struct SumWithError {
    double sum, error;
};
inline SumWithError ExactSum(double x, double y) {
#pragma float_control(precise, on)
    const double sum = x + y;
    const double partY = sum - x;
    return {sum, (x - (sum - partY)) + (y - partY)};
}

// The sum rounded to odd: a later rounding to fewer bits then gives what one rounding of the exact value gives.
inline double RoundedToOdd(SumWithError value) {
    const uint64_t bits = Bits<uint64_t>(value.sum), error = Bits<uint64_t>(value.error);
    if ((error & ~kSignBit) == 0 || (bits & 1) != 0) return value.sum;
    return Bits<double>(((bits ^ error) & kSignBit) == 0 ? bits + 1 : bits - 1);
}

// A sum that rounds to a tie between two floats, moved off it when the exact value isn't one.
[[gnu::noinline]] inline double SettleTie(double product, double addend) {
    return RoundedToOdd(ExactSum(product, addend));
}

// a * c + b for factors whose product needs more than a double, by Boldo and Melquiond's method ("Emulation of a FMA
// and correctly rounded sums: proved algorithms using rounding to odd", 2008).
[[gnu::noinline]] inline double WideDouble(double a, double c, double b) {
#pragma float_control(precise, on)
    const uint64_t magnitudeA = Bits<uint64_t>(a) & ~kSignBit, magnitudeC = Bits<uint64_t>(c) & ~kSignBit;
    const uint64_t magnitudeB = Bits<uint64_t>(b) & ~kSignBit;
    // Every factor in [2^-400, 2^400), the addend too or zero: nothing below can overflow or lose bits to underflow.
    constexpr uint64_t kLow = uint64_t{1023 - 400} << 52, kSpan = uint64_t{800} << 52;
    if (magnitudeA - kLow >= kSpan || magnitudeC - kLow >= kSpan || (magnitudeB != 0 && magnitudeB - kLow >= kSpan)) {
        // A zero factor (matrices are full of them) has an exact product.
        constexpr uint64_t kInfinity = 0x7FF0000000000000ull;
        if ((magnitudeA == 0 && magnitudeC < kInfinity) || (magnitudeC == 0 && magnitudeA < kInfinity)) return a * c + b;
        return Exact<double>(a, c, b);
    }
    // a * c = product + productError (Dekker, with Veltkamp's split into halves of 26 bits)
    const double splitA = a * 134217729.0, splitC = c * 134217729.0;
    const double highA = splitA - (splitA - a), highC = splitC - (splitC - c);
    const double lowA = a - highA, lowC = c - highC;
    const double product = a * c;
    const double productError = ((highA * highC - product) + highA * lowC + lowA * highC) + lowA * lowC;
    const SumWithError low = ExactSum(b, productError);
    const SumWithError high = ExactSum(product, low.sum);
    return high.sum + RoundedToOdd(ExactSum(low.error, high.error));
}

// The sum of an exact product and an addend, when nothing says it needs the exact version: the caller has checked the
// low bits of a and c. Factors of at least 2^-511 have a normal product, and zeros are fine (minus one, they wrap to
// the top of the range); a factor too large ends in a sum that is not finite.
RECOMP_PPC_FMA_INLINE bool ProductMayUnderflow(uint64_t factorBits) {
    return (factorBits << 1) - 1 < 0x4000000000000000ull - 1;
}

RECOMP_PPC_FMA_INLINE double Add(double a, double c, double b) {
    const double sum = a * c + b;
    if ((Bits<uint64_t>(sum) << 1) >= 0xFFE0000000000000ull) [[unlikely]] return Exact<double>(a, c, b);
    return sum;
}

}  // namespace PpcSoftFma

RECOMP_PPC_FMA_INLINE double PpcHostFma(double a, double c, double b) {
    using namespace PpcSoftFma;
    const uint64_t bitsA = Bits<uint64_t>(a), bitsC = Bits<uint64_t>(c);
    // At most 27 and 26 significant bits (singles, and frC after its 25-bit rounding): the product fits a double, so
    // the add is the only rounding.
    if (((bitsA & 0x3FFFFFFull) | (bitsC & 0x7FFFFFFull)) != 0 || ProductMayUnderflow(bitsA) || ProductMayUnderflow(bitsC))
        [[unlikely]]
        return WideDouble(a, c, b);
    return Add(a, c, b);
}

// The same for a c that PpcForce25BitInline has rounded: only a denormal one can have low bits left.
RECOMP_PPC_FMA_INLINE double PpcHostFmaRoundedC(double a, double c, double b) {
    using namespace PpcSoftFma;
    const uint64_t bitsA = Bits<uint64_t>(a);
    if ((bitsA & 0x3FFFFFFull) != 0 || ProductMayUnderflow(bitsA) || ProductMayUnderflow(Bits<uint64_t>(c))) [[unlikely]]
        return WideDouble(a, c, b);
    return Add(a, c, b);
}

RECOMP_PPC_FMA_INLINE float PpcHostFma(float a, float c, float b) {
    using namespace PpcSoftFma;
    // The product is exact in a double; the sum isn't always, which only matters when it lands on a tie between two
    // floats, or outside a float's normal range. A zero sum is always exact.
    const double product = static_cast<double>(a) * static_cast<double>(c), addend = b;
    const double sum = product + addend;
    const uint64_t bits = Bits<uint64_t>(sum), magnitude = bits & 0x7FFFFFFFFFFFFFFFull;
    constexpr uint64_t kSmallestNormal = 0x3810000000000000ull, kInfinity = 0x7FF0000000000000ull;
    if (magnitude != 0 && magnitude - kSmallestNormal >= kInfinity - kSmallestNormal) [[unlikely]]
        return Exact<float>(a, c, b);
    if ((bits & 0x1FFFFFFFull) == 0x10000000ull) [[unlikely]] return static_cast<float>(SettleTie(product, addend));
    return static_cast<float>(sum);
}

#if defined(__SSE4_2__)  // host tests of other headers build for plain x86-64
// Lanes 0 and 1 of a * c + b (a paired single); lanes 2 and 3 come out zero.
RECOMP_PPC_FMA_INLINE __m128 PpcHostFmaPair(__m128 a, __m128 c, __m128 b) {
    using namespace PpcSoftFma;
    const __m128d product = _mm_mul_pd(_mm_cvtps_pd(a), _mm_cvtps_pd(c)), addend = _mm_cvtps_pd(b);
    const __m128d sum = _mm_add_pd(product, addend);
    // The scalar version's checks, on each sum's two halves: the low one holds the bits a float drops, the high one
    // the exponent (zero only for a zero sum: a product of floats is at least 2^-298).
    const __m128i halves = _mm_and_si128(_mm_castpd_si128(sum), _mm_setr_epi32(0x1FFFFFFF, 0x7FFFFFFF, 0x1FFFFFFF, 0x7FFFFFFF));
    const __m128i tie = _mm_cmpeq_epi32(halves, _mm_setr_epi32(0x10000000, -1, 0x10000000, -1));
    const __m128i zero = _mm_cmpeq_epi32(halves, _mm_setzero_si128());
    // Outside [2^-126, infinity): moved down so that one signed compare covers both ends. Never true for a low half.
    const __m128i moved = _mm_add_epi32(halves, _mm_setr_epi32(0, int(0x80000000u - 0x38100000u), 0, int(0x80000000u - 0x38100000u)));
    const __m128i outside = _mm_cmpgt_epi32(moved, _mm_setr_epi32(0x7FFFFFFF, int(0x80000000u + 0x47E00000u - 1u),
                                                                  0x7FFFFFFF, int(0x80000000u + 0x47E00000u - 1u)));
    const __m128i range = _mm_andnot_si128(zero, outside);
    if (_mm_movemask_epi8(_mm_or_si128(tie, range)) != 0) [[unlikely]] {
        if (_mm_movemask_epi8(range) == 0) {
            alignas(16) double products[2], addends[2];
            _mm_store_pd(products, product);
            _mm_store_pd(addends, addend);
            return _mm_cvtpd_ps(_mm_setr_pd(SettleTie(products[0], addends[0]), SettleTie(products[1], addends[1])));
        }
        alignas(16) float laneA[4], laneC[4], laneB[4];
        _mm_store_ps(laneA, a);
        _mm_store_ps(laneC, c);
        _mm_store_ps(laneB, b);
        return _mm_setr_ps(PpcHostFma(laneA[0], laneC[0], laneB[0]), PpcHostFma(laneA[1], laneC[1], laneB[1]), 0.0f, 0.0f);
    }
    return _mm_cvtpd_ps(sum);
}
#endif

#else

inline double PpcHostFma(double a, double c, double b) { return std::fma(a, c, b); }
inline double PpcHostFmaRoundedC(double a, double c, double b) { return std::fma(a, c, b); }
inline float PpcHostFma(float a, float c, float b) { return std::fma(a, c, b); }
#if defined(__x86_64__)
inline __m128 PpcHostFmaPair(__m128 a, __m128 c, __m128 b) { return _mm_fmadd_ps(a, c, b); }
#endif

#endif
