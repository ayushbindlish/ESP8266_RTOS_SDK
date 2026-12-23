#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* Record one check. Prints "PASS" or "FAIL" with the text, which may use printf formats. */
#define CHECK(cond, ...)                             \
    do {                                             \
        bool ok_ = (cond);                           \
        test_count(ok_);                             \
        printf(ok_ ? "PASS " : "FAIL ");             \
        printf(__VA_ARGS__);                         \
        printf("\n");                                \
        fflush(stdout);                              \
    } while (0)

#define DELAY_MS(ms) vTaskDelay((ms) / portTICK_PERIOD_MS)

#ifdef __cplusplus
extern "C" {
#endif

void test_count(bool ok);

/* Read a line "ssid<TAB>password" sent by run.py. Returns false if there is none. */
bool test_wifi_credentials(char *ssid, size_t ssid_len, char *pass, size_t pass_len);

/* Open a TCP server socket on this port, or a client connection to it */
int test_listen(int port);
int test_connect(int port);

void test_timers(void);
void test_pins(void);
void test_spi(void);
void test_i2c_device(void);
void test_system(void);
void test_cxx(void);
void test_net(void);
void test_tls(void);
void test_wifi(void);

#ifdef __cplusplus
}
#endif
