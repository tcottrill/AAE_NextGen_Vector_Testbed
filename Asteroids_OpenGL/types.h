#ifndef STUFF_H
#define STUFF_H


#ifdef __cplusplus
extern "C" {
#endif

#define ssize_t SSIZE_T
// -----------------------------------------------------------------------------
// Basic Integer Type Definitions
// -----------------------------------------------------------------------------
typedef unsigned char  UINT8;   //  8-bit unsigned
typedef unsigned short UINT16;  // 16-bit unsigned
typedef unsigned int   UINT32;  // 32-bit unsigned

typedef signed char    INT8;    //  8-bit signed
typedef signed short   INT16;   // 16-bit signed
typedef signed int     INT32;   // 32-bit signed


// -----------------------------------------------------------------------------
// Basic constants / helpers
// -----------------------------------------------------------------------------

#ifndef PI
#define PI 3.14159265f
#endif

// BCD helper (0-99)
#define BCD(x) ((((x) / 10) << 4) | ((x) % 10))

// Bit helpers
#define BITMASK(n) (1u << (n))
#define BITTEST(v, n) (((unsigned)(v) >> (n)) & 1u)
#define BIT(n) BITMASK(n)
#define LONGBIT(n) (1UL << (n))

// Legacy bit op helpers (lvalue operations)
#define bitget(p, m) ((p) & (m))
#define bitset(p, m) ((p) |= (m))
#define bitclr(p, m) ((p) &= ~(m))
#define bitflp(p, m) ((p) ^= (m))
#define bit_write(c, p, m) ((c) ? bitset((p), (m)) : bitclr((p), (m)))

// Correct BITSWAP8 (your old version was broken)
#define BITSWAP8(val, B7, B6, B5, B4, B3, B2, B1, B0) \
    ((BITTEST((val), (B7)) << 7) | \
     (BITTEST((val), (B6)) << 6) | \
     (BITTEST((val), (B5)) << 5) | \
     (BITTEST((val), (B4)) << 4) | \
     (BITTEST((val), (B3)) << 3) | \
     (BITTEST((val), (B2)) << 2) | \
     (BITTEST((val), (B1)) << 1) | \
     (BITTEST((val), (B0)) << 0))


#ifdef __cplusplus
  }
#endif 
#endif