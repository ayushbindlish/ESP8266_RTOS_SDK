/* Needs a 2.4 GHz network with internet access. run.py sends the name and password when it has them. */
#include "test.h"

#include "esp_event.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "esp_wifi.h"


#define HOST "www.howsmyssl.com" /* its certificate leads to ISRG Root X1 */

extern const char isrg_root_x1_pem[] asm("_binary_isrg_root_x1_pem_start");
extern const char other_ca_pem[] asm("_binary_other_ca_pem_start");

static volatile bool s_got_ip;
static volatile int s_reason;

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_got_ip = true;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_got_ip = false;
        s_reason = ((wifi_event_sta_disconnected_t *)data)->reason;
        esp_wifi_connect();
    }
}

static bool wait_for_ip(void)
{
    for (int i = 0; i < 200 && !s_got_ip; i++)
        DELAY_MS(100);
    return s_got_ip;
}

/* Returns the HTTP status, or -1. cert_flags is not 0 when the certificate was refused. */
static int https_get(const char *host, const char *ca, const char **version, int *cert_flags)
{
    static char reply[256];
    esp_tls_cfg_t cfg = {.cacert_buf = (const unsigned char *)ca, .cacert_bytes = strlen(ca) + 1, .timeout_ms = 20000};
    esp_tls_t *tls = esp_tls_init();
    int status = -1, code = 0;

    *cert_flags = 0;
    int64_t start = esp_timer_get_time();
    if (esp_tls_conn_new_sync(host, strlen(host), 443, &cfg, tls) == 1) {
        char request[80];
        snprintf(request, sizeof(request), "GET / HTTP/1.0\r\nHost: %s\r\n\r\n", host);
        *version = mbedtls_ssl_get_version(&tls->ssl);
        esp_tls_conn_write(tls, request, strlen(request));
        memset(reply, 0, sizeof(reply));
        int got = esp_tls_conn_read(tls, reply, sizeof(reply) - 1);
        printf("read %d bytes after %d ms\n", got, (int)((esp_timer_get_time() - start) / 1000));
        if (!strncmp(reply, "HTTP/1.", 7))
            status = atoi(reply + 9);
    } else {
        esp_err_t err = esp_tls_get_and_clear_last_error(tls->error_handle, &code, cert_flags);
        printf("no connection to %s after %d ms: error 0x%x, mbedTLS -0x%x, certificate flags 0x%x\n", host, (int)((esp_timer_get_time() - start) / 1000), err, code < 0 ? -code : code, *cert_flags);
    }
    esp_tls_conn_delete(tls);
    return status;
}

void test_wifi(void)
{
    wifi_config_t config = {0};
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    const char *version = "";

    if (!test_wifi_credentials((char *)config.sta.ssid, sizeof(config.sta.ssid), (char *)config.sta.password, sizeof(config.sta.password))) {
        printf("SKIP no Wi-Fi network given\n");
        return;
    }

    esp_wifi_init(&init);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    esp_wifi_set_storage(WIFI_STORAGE_RAM); /* do not keep the password in flash */
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_set_config(ESP_IF_WIFI_STA, &config);
    esp_wifi_start();
    esp_wifi_connect();
    bool connected = wait_for_ip();
    CHECK(connected, "Wi-Fi connects and gets an address (last disconnect reason %d)", s_reason);
    if (!connected)
        return;

    int flags;
    int status = https_get(HOST, isrg_root_x1_pem, &version, &flags);
    CHECK(status == 200, "HTTPS from the internet: status %d %s, free heap %d", status, version, (int)esp_get_free_heap_size());
    status = https_get(HOST, other_ca_pem, &version, &flags);
    CHECK(status == -1 && flags != 0, "HTTPS refuses an unknown CA");

    esp_wifi_disconnect();
    DELAY_MS(200);
    CHECK(wait_for_ip(), "Wi-Fi reconnects");
    status = https_get(HOST, isrg_root_x1_pem, &version, &flags);
    CHECK(status == 200, "HTTPS after reconnecting: status %d", status);
    esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event);
    esp_wifi_stop();
    esp_wifi_deinit();
}
