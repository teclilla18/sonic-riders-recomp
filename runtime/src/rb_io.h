/* SR_RBTEST (rbtest.c, rollback research): copy a device's host-side state to or from a buffer.
 * RB_IO(x) in a function `size_t <dev>_rb_io(uint8_t* p, int put)`: p == NULL only counts the bytes. */
#ifndef RB_IO_H
#define RB_IO_H
#include <string.h>
#define RB_BEGIN size_t rb_n = 0
#define RB_IO(x) do { if (p) { if (put) memcpy((void*)&(x), p + rb_n, sizeof(x)); else memcpy(p + rb_n, (const void*)&(x), sizeof(x)); } rb_n += sizeof(x); } while (0)
#define RB_END return rb_n
#endif
