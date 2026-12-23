// Just for passing cmake project compiling.

#include <time.h>

_Static_assert(sizeof(time_t) == 4, "libwolfssl.a needs a compiler with a 32-bit time_t, or use mbedTLS");
