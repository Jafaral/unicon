/*
 * memcmp.c - memcmp() for web pages, in place of the C library's, which
 * compares one byte at a time.  The run-time system compares strings for
 * every table and set that has them as keys, so it matters.
 */
#include <stddef.h>
#include <stdint.h>

/* eight bytes at any address, whatever is there */
typedef uint64_t __attribute__((aligned(1), may_alias)) eight;

int memcmp(const void *a, const void *b, size_t n)
{
   const unsigned char *p = a, *q = b;

   for (; n >= 8 && *(const eight *)p == *(const eight *)q; n -= 8) {
      p += 8;
      q += 8;
      }
   for (; n > 0; n--, p++, q++)
      if (*p != *q)
         return *p - *q;
   return 0;
}
