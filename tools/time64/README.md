# Dates after 2038

The compiler of Espressif has a 32-bit `time_t`, so dates end on 19 January 2038. The size is fixed in its C and
C++ libraries. `build.sh` copies the compiler and rebuilds these libraries from Espressif's sources with a 64-bit
`time_t`. The original compiler is not changed.

    ./build.sh ~/.espressif/tools/xtensa-lx106-elf/esp-2020r3-49-gd5524c1-8.4.0/xtensa-lx106-elf ~/esp/toolchain-time64

It needs git, make, gcc and about 2 GB of space. To use the new compiler, load the SDK into the terminal, then:

    export PATH=~/esp/toolchain-time64/bin:$PATH

Do a clean build (`idf.py fullclean`) after changing the compiler.

- Libraries that were built with the other compiler and use `time_t`, `struct timeval` or `struct stat` do not fit.
  Espressif's Wi-Fi libraries do not use them. The wolfSSL library in this SDK does, so use mbedTLS.
- SPIFFS stores file times in 32 bits, which is enough until 2106 (`SPIFFS_MTIME_WIDE_64_BITS` changes that).
- `tools/regression-test` checks dates in 2050 and 2100 when it is built with this compiler.
