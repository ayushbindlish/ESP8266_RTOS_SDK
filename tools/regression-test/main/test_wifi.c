/* Needs a 2.4 GHz network with internet access. run.py sends the name and password when it has them. */
#include "test.h"

#include "esp_event.h"
#include "esp_system.h"
#include "esp_tls.h"
#include "esp_wifi.h"

#define HOST "valid-isrgrootx1.letsencrypt.org"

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

static int https_get(const char *ca, const char **version)
{
    static char reply[256];
    esp_tls_cfg_t cfg = {.cacert_buf = (const unsigned char *)ca, .cacert_bytes = strlen(ca) + 1, .timeout_ms = 20000};
    esp_tls_t *tls = esp_tls_init();
    int status = -1;

    if (esp_tls_conn_new_sync(HOST, strlen(HOST), 443, &cfg, tls) == 1) {
        static const char request[] = "GET / HTTP/1.0\r\nHost: " HOST "\r\n\r\n";
        *version = mbedtls_ssl_get_version(&tls->ssl);
        esp_tls_conn_write(tls, request, strlen(request));
        memset(reply, 0, sizeof(reply));
        esp_tls_conn_read(tls, reply, sizeof(reply) - 1);
        if (!strncmp(reply, "HTTP/1.", 7))
            status = atoi(reply + 9);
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

    int status = https_get(isrg_root_x1_pem, &version);
    CHECK(status == 200, "HTTPS from the internet: status %d %s, free heap %d", status, version, (int)esp_get_free_heap_size());
    status = https_get(other_ca_pem, &version);
    CHECK(status == -1, "HTTPS refuses an unknown CA");

    esp_wifi_disconnect();
    DELAY_MS(200);
    CHECK(wait_for_ip(), "Wi-Fi reconnects");
    status = https_get(isrg_root_x1_pem, &version);
    CHECK(status == 200, "HTTPS after reconnecting: status %d", status);
    esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event);
    esp_wifi_stop();
    esp_wifi_deinit();
}
