// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
#ifndef _TYPES_H
#define _TYPES_H

#include <exec/types.h>

typedef uint64_t u64;
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;

typedef int64_t s64;
typedef int32_t s32;
typedef int16_t s16;
typedef int8_t s8;

typedef uint64_t __le64;
typedef uint32_t __le32;
typedef uint16_t __le16;
typedef uint8_t __le8;

typedef uint64_t __be64;
typedef uint32_t __be32;
typedef uint16_t __be16;

typedef ULONG dma_addr_t;

/* An address as a device on the bus uses it, for the CPU to work with.  It is
 * not always the 68k's address of the same memory, so it is never dereferenced.
 * A field the device reads from memory holds it as a __le64.  Masks for it are
 * 64 bits wide, "& ~(bus_addr_t)MASK": the complement of a 32-bit one clears
 * the high half. */
typedef u64 bus_addr_t;

#define UINT_MAX 0xffffffffu
#define USHORT_MAX 0xffffu

#ifndef likely
#if defined(__GNUC__) || defined(__clang__)
#define likely(x) __builtin_expect(!!(x), 1)
#else
#define likely(x) (x)
#endif
#endif

#ifndef unlikely
#if defined(__GNUC__) || defined(__clang__)
#define unlikely(x) __builtin_expect(!!(x), 0)
#else
#define unlikely(x) (x)
#endif
#endif

#define DMA_ALIGN_MIN 64
#define DMA_ALIGN_MIN_MASK (DMA_ALIGN_MIN - 1)

#endif