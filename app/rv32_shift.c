#include <stdint.h>


/* Freestanding RV32 little-endian compiler helpers. Keep the operations in
 * 32-bit words so GCC cannot lower either helper to a call to itself. */
typedef union {
    uint64_t value;
    struct { uint32_t lo, hi; } word;
} wide_word;

uint64_t __ashldi3(uint64_t value, unsigned shift) {
    if (shift == 0) return value;
    if (shift >= 64) return 0;
    wide_word original = {.value = value};
    wide_word output;
    if (shift < 32) {
        output.word.lo = original.word.lo << shift;
        output.word.hi = (original.word.hi << shift) | (original.word.lo >> (32 - shift));
    } else {
        output.word.lo = 0;
        output.word.hi = original.word.lo << (shift - 32);
    }
    return output.value;
}

uint64_t __lshrdi3(uint64_t value, unsigned shift) {
    if (shift == 0) return value;
    if (shift >= 64) return 0;
    wide_word original = {.value = value};
    wide_word output;
    if (shift < 32) {
        output.word.lo = (original.word.lo >> shift) | (original.word.hi << (32 - shift));
        output.word.hi = original.word.hi >> shift;
    } else {
        output.word.lo = original.word.hi >> (shift - 32);
        output.word.hi = 0;
    }
    return output.value;
}

uint64_t __umoddi3(uint64_t numerator, uint64_t denominator) {
    if (!denominator) return numerator;
    uint64_t remainder = 0;
    for (unsigned bit = 64; bit > 0; --bit) {
        uint64_t carried = remainder >> 63;
        remainder = (remainder << 1) | ((numerator >> (bit - 1)) & 1u);
        if (carried || remainder >= denominator) remainder -= denominator;
    }
    return remainder;
}
