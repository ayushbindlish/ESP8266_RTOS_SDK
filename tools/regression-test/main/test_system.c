#include "test.h"

#include <errno.h>
#include <fcntl.h>

#include <pthread.h>
#include <stdlib.h>
#include <sys/time.h>
#include <time.h>

#include "esp8266/eagle_soc.h"
#include "esp8266/uart_register.h"
#include "esp_log.h"
#include "esp_system.h"
#include "http_auth.h"
#include "rom/ets_sys.h"

static char s_text[256];
static int s_len;
static bool s_capture;

static void capture(int c)
{
    if (s_len < (int)sizeof(s_text) - 1)
        s_text[s_len++] = c;
    s_text[s_len] = '\0';
}

/* Replaces the weak function that ets_printf() uses for each character */
int ets_putc(int c)
{
    if (s_capture) {
        capture(c);
        return c;
    }
    while (((READ_PERI_REG(UART_STATUS(0)) >> UART_TXFIFO_CNT_S) & UART_TXFIFO_CNT) >= 126)
        ;
    WRITE_PERI_REG(UART_FIFO(0), c);
    return c;
}

static int log_putchar(int c)
{
    capture(c);
    return c;
}

static int s_once_runs;

static void once_routine(void)
{
    s_once_runs++;
}

#ifdef CONFIG_FREERTOS_ENABLE_REENT
static volatile int s_other_done;

static void other_strtok(void *arg)
{
    char text[] = "x y";

    strtok(text, " ");
    printf("%s", ""); /* must work in a task that starts late */
    s_other_done = strtok(NULL, " ")[0] == 'y';
    vTaskDelete(NULL);
}

static void test_reent(void)
{
    char text[] = "a b";

    strtok(text, " ");
    xTaskCreate(other_strtok, "strtok", 2048, NULL, 10, NULL);
    DELAY_MS(50);
    char *next = strtok(NULL, " ");
    CHECK(s_other_done && next && !strcmp(next, "b"), "each task has its own strtok()");

    int before = esp_get_free_heap_size();
    for (int i = 0; i < 20; i++) {
        xTaskCreate(other_strtok, "strtok", 2048, NULL, 10, NULL);
        DELAY_MS(30);
    }
    int lost = before - (int)esp_get_free_heap_size();
    CHECK(lost < 200, "deleted tasks free their C library data: %d bytes lost", lost);
}
#endif

/* time_t has 4 bytes with the compiler of Espressif, see tools/time64 */
static void test_time64(void)
{
    if (sizeof(time_t) < 8) {
        printf("SKIP dates after 2038: time_t has %d bytes\n", sizeof(time_t));
        return;
    }
    struct timeval old, now, date = {.tv_sec = 4102444799LL, .tv_usec = 0}; /* 2099-12-31 23:59:59 */
    char text[40], *local;
    struct tm tm;
    time_t t;

    gettimeofday(&old, NULL);
    settimeofday(&date, NULL);
    vTaskDelay(1100 / portTICK_PERIOD_MS);
    gettimeofday(&now, NULL);
    t = time(NULL);
    settimeofday(&old, NULL);

    gmtime_r(&t, &tm);
    strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S", &tm);
    CHECK(now.tv_sec == 4102444800LL && !strcmp(text, "2100-01-01 00:00:00"), "the clock runs past 2038: %s", text);

    struct tm in = {.tm_year = 2050 - 1900, .tm_mon = 5, .tm_mday = 15, .tm_hour = 12};
    t = mktime(&in);
    local = ctime(&t);
    CHECK(t == 2538907200LL && !strcmp(local, "Wed Jun 15 12:00:00 2050\n"), "mktime() and ctime() in 2050: %s", local);
}

void test_system(void)
{
    test_time64();
    errno = 0;
    int fd = open("/no/such/file", O_RDONLY);
    CHECK(fd == -1 && errno == ENOENT, "opening a missing file sets errno: %d", errno);
#ifdef CONFIG_FREERTOS_ENABLE_REENT
    test_reent();
#endif
    pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, once_routine);
    pthread_once(&once, once_routine);
    CHECK(s_once_runs == 1, "pthread_once() runs the routine once: %d", s_once_runs);

    s_len = 0;
    s_capture = true;
    ets_printf("[%.*s][%.2s][%5s][%-4s][%s][%*d][%08x]", 3, "abcdef", "xyz", "ab", "ab", "plain", 4, 7, 0x1234);
    s_capture = false;
    CHECK(!strcmp(s_text, "[abc][xy][   ab][ab  ][plain][   7][00001234]"), "ets_printf formats: %s", s_text);

    s_len = 0;
    esp_log_level_set("*", ESP_LOG_INFO);
    putchar_like_t old = esp_log_set_putchar(log_putchar);
    ESP_LOG_BUFFER_HEXDUMP("t", "ESP8266 hexdump test", 20, ESP_LOG_INFO);
    ESP_LOG_BUFFER_HEX("t", "ab", 2);
    ESP_LOG_BUFFER_CHAR("t", "text", 4);
    esp_log_set_putchar(old);
    esp_log_level_set("*", ESP_LOG_NONE);
    CHECK(strstr(s_text, "45 53 50 38 32 36 36 20  68 65") && strstr(s_text, "|ESP8266 hexdump |") && strstr(s_text, "|test|")
          && strstr(s_text, "61 62") && strstr(s_text, ": text"), "ESP_LOG_BUFFER functions print the data");
    CHECK(esp_log_timestamp() > 0, "esp_log_timestamp() exists");

    esp_http_auth_data_t auth = {
        .method = "GET", .algorithm = "MD5", .uri = "/x", .realm = "r", .nonce = "n",
        .qop = "auth", .opaque = "o", .cnonce = 0x0123456789abcdefULL, .nc = 1,
    };
    char *digest = http_auth_digest("u", "p", &auth);
    /* md5(md5("u:r:p") ":n:00000001:0123456789abcdef:auth:" md5("GET:/x")) */
    CHECK(digest && strstr(digest, "9eb674e3a593b52837b90b2dae59460a") && strstr(digest, "\"0123456789abcdef\""), "HTTP digest login response");
    free(digest);
}
