/* Regression tests that run on the board. Start them with ../run.py */
#include "test.h"

#include "driver/uart.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_system.h"
#include "lwip/sockets.h"
#include "nvs_flash.h"
#include "tcpip_adapter.h"

static int s_passed, s_failed;

void test_count(bool ok)
{
    ok ? s_passed++ : s_failed++;
}

/* Print a question for run.py and read its answer, one line. Empty if nobody answers. */
static void ask(const char *question, char *line, int size)
{
    int n = 0;

    uart_driver_install(UART_NUM_0, 256, 0, 0, NULL, 0);
    printf("%s\n", question);
    fflush(stdout);
    while (n < size - 1 && uart_read_bytes(UART_NUM_0, (uint8_t *)&line[n], 1, 3000 / portTICK_PERIOD_MS) == 1 && line[n] != '\n')
        n++;
    line[n] = '\0';
    uart_driver_delete(UART_NUM_0);
}

bool test_wifi_credentials(char *ssid, size_t ssid_len, char *pass, size_t pass_len)
{
    char line[128];

    ask("WIFI?", line, sizeof(line));
    char *tab = strchr(line, '\t');
    if (!tab)
        return false;
    *tab = '\0';
    strlcpy(ssid, line, ssid_len);
    strlcpy(pass, tab + 1, pass_len);
    return true;
}

int test_listen(int port)
{
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(port)};

    bind(s, (struct sockaddr *)&addr, sizeof(addr));
    listen(s, 2);
    return s;
}

int test_connect(int port)
{
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    struct timeval timeout = {.tv_sec = 5};
    int on = 1;

    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    if (connect(s, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(s);
        return -1;
    }
    return s;
}

void app_main(void)
{
    static const struct {
        const char *name;
        void (*run)(void);
    } groups[] = {
        {"timers", test_timers}, {"pins", test_pins}, {"spi", test_spi}, {"i2c", test_i2c_device},
        {"system", test_system}, {"cxx", test_cxx},
        {"tls", test_tls}, /* before net: Wi-Fi keeps 19 KB after esp_wifi_deinit(), and mbedTLS 2 needs them */
        {"net", test_net},       {"wifi", test_wifi},
    };

    esp_log_level_set("*", ESP_LOG_NONE); /* some tests provoke errors on purpose */
    nvs_flash_init();
    tcpip_adapter_init();
    esp_event_loop_create_default();

    char only[64];
    ask("GROUPS?", only, sizeof(only));

    for (int i = 0; i < sizeof(groups) / sizeof(groups[0]); i++) {
        if (only[0] && !strstr(only, groups[i].name))
            continue;
        printf("== %s (free heap %d)\n", groups[i].name, (int)esp_get_free_heap_size());
        groups[i].run();
    }
    printf("DONE passed=%d failed=%d\n", s_passed, s_failed);
}
