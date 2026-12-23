#!/usr/bin/env python
"""
Run the mDNS name parser on this computer with cut and random packets, and let
AddressSanitizer report any read outside the packet. Needs gcc, but no board.
"""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCE = os.path.join(HERE, '..', '..', 'components', 'mdns', 'mdns.c')

BEFORE = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MDNS_NAME_BUF_LEN 64
#define MDNS_DEFAULT_DOMAIN "local"
#define MDNS_SUB_STR "_sub"

typedef struct {
    char host[64], service[64], proto[64], domain[64];
    uint8_t parts, sub;
    bool invalid;
} mdns_name_t;

static size_t append(char *dst, const char *src, size_t size)
{
    size_t len = strlen(dst);
    if (len < size)
        snprintf(dst + len, size - len, "%s", src);
    return len + strlen(src);
}
#define strlcat append
'''

AFTER = r'''
int main(void)
{
    static const char good[] = "\4host\5_http\4_tcp\5local";
    static char buf[MDNS_NAME_BUF_LEN];
    mdns_name_t name;

    for (size_t len = 0; len <= sizeof(good); len++) {
        uint8_t *packet = malloc(len ? len : 1);
        memcpy(packet, good, len);
        memset(&name, 0, sizeof(name));
        const uint8_t *end = _mdns_read_fqdn(packet, packet, &name, buf, len);
        if ((end != NULL) != (len == sizeof(good)) || (end && strcmp(name.host, "host"))) {
            printf("FAIL name cut at %d bytes\n", (int)len);
            return 1;
        }
        free(packet);
    }
    for (int i = 0; i < 1000000; i++) {
        size_t len = 1 + rand() % 80;
        uint8_t *packet = malloc(len);
        for (size_t j = 0; j < len; j++)
            packet[j] = rand() % 4 ? rand() % 8 : rand() % 3 ? 0xC0 : rand();
        memset(&name, 0, sizeof(name));
        _mdns_read_fqdn(packet, packet + rand() % len, &name, buf, len);
        free(packet);
    }
    printf("PASS mDNS names\n");
    return 0;
}
'''


def main():
    with open(SOURCE) as f:
        text = f.read()
    start = text.index('static const uint8_t * _mdns_read_fqdn(')
    function = text[start:text.index('\n}\n', start) + 3]
    with tempfile.TemporaryDirectory() as folder:
        source = os.path.join(folder, 'test.c')
        with open(source, 'w') as f:
            f.write(BEFORE + function + AFTER)
        program = os.path.join(folder, 'test')
        subprocess.check_call(['gcc', '-g', '-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover', source, '-o', program])
        sys.exit(subprocess.call([program]))


if __name__ == '__main__':
    main()
