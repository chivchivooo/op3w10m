#ifndef OP3_THUMB_BRANCH_H
#define OP3_THUMB_BRANCH_H

#include <stdint.h>

/* Thumb-2 B.W (T4) in little-endian halfword order. */
static inline __attribute__((section(".dxe_ext.text"))) uint32_t op3_thumb_bw(uint32_t from, uint32_t to) {
    uint32_t off = to - (from + 4U);
    uint32_t s = (off >> 24) & 1U;
    uint32_t i1 = (off >> 23) & 1U;
    uint32_t i2 = (off >> 22) & 1U;
    uint32_t j1 = (~(i1 ^ s)) & 1U;
    uint32_t j2 = (~(i2 ^ s)) & 1U;
    uint32_t hw1 = 0xF000U | (s << 10) | ((off >> 12) & 0x3FFU);
    uint32_t hw2 = 0x9000U | (j1 << 13) | (j2 << 11) | ((off >> 1) & 0x7FFU);
    return hw1 | (hw2 << 16);
}

#endif
