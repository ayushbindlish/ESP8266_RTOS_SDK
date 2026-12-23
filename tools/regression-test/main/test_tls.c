/* TLS client and server on the same board. The keys in certs/ are only for this test. */
#include "test.h"

#include "esp_system.h"
#include "esp_tls.h"
#include "lwip/sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/version.h"
#ifdef CONFIG_MBEDTLS_SSL_PROTO_TLS1_3
#include "psa/crypto.h"
#endif

extern const char ca_pem[] asm("_binary_ca_pem_start");
extern const char other_ca_pem[] asm("_binary_other_ca_pem_start");
extern const char server_pem[] asm("_binary_server_pem_start");
extern const char server_key[] asm("_binary_server_key_start");

static int random_bytes(void *ctx, unsigned char *buf, size_t len)
{
    esp_fill_random(buf, len);
    return 0;
}

static int bio_send(void *ctx, const unsigned char *buf, size_t len)
{
    int n = send(*(int *)ctx, buf, len, 0);
    return n < 0 ? -1 : n;
}

static int bio_recv(void *ctx, unsigned char *buf, size_t len)
{
    int n = recv(*(int *)ctx, buf, len, 0);
    return n <= 0 ? -1 : n;
}

static void server_task(void *arg)
{
    static mbedtls_ssl_config conf;
    static mbedtls_x509_crt cert;
    static mbedtls_pk_context key;
    struct timeval timeout = {.tv_sec = 15};
    int listener = test_listen(4433);

    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&cert);
    mbedtls_pk_init(&key);
    mbedtls_x509_crt_parse(&cert, (const unsigned char *)server_pem, strlen(server_pem) + 1);
#ifdef CONFIG_MBEDTLS_V3
    mbedtls_pk_parse_key(&key, (const unsigned char *)server_key, strlen(server_key) + 1, NULL, 0, random_bytes, NULL);
#else
    mbedtls_pk_parse_key(&key, (const unsigned char *)server_key, strlen(server_key) + 1, NULL, 0);
#endif
    mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    mbedtls_ssl_conf_rng(&conf, random_bytes, NULL);
    mbedtls_ssl_conf_own_cert(&conf, &cert, &key);

    while (1) {
        mbedtls_ssl_context ssl;
        unsigned char buf[32];
        int s = accept(listener, NULL, NULL);

        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        mbedtls_ssl_init(&ssl);
        if (mbedtls_ssl_setup(&ssl, &conf) == 0) {
            mbedtls_ssl_set_bio(&ssl, &s, bio_send, bio_recv, NULL);
            if (mbedtls_ssl_handshake(&ssl) == 0 && mbedtls_ssl_read(&ssl, buf, sizeof(buf)) > 0)
                mbedtls_ssl_write(&ssl, (const unsigned char *)"hello", 5);
        }
        mbedtls_ssl_free(&ssl);
        close(s);
    }
}

static void try_connect(const char *ca, const char *name, bool expected, const char *what)
{
    esp_tls_cfg_t cfg = {
        .cacert_buf = (const unsigned char *)ca, .cacert_bytes = strlen(ca) + 1, .common_name = name, .timeout_ms = 20000,
    };
    char reply[8] = {0};
    const char *version = "";
    TickType_t start = xTaskGetTickCount();

    esp_tls_t *tls = esp_tls_init();
    bool connected = esp_tls_conn_new_sync("127.0.0.1", 9, 4433, &cfg, tls) == 1;
    if (connected) {
        version = mbedtls_ssl_get_version(&tls->ssl);
        esp_tls_conn_write(tls, "hi", 2);
        esp_tls_conn_read(tls, reply, sizeof(reply) - 1);
    }
    bool ok = expected ? connected && !strcmp(reply, "hello") : !connected;
    CHECK(ok, "TLS %s: %s %s, %d ms", what, connected ? "connected" : "refused", version,
          (int)((xTaskGetTickCount() - start) * portTICK_PERIOD_MS));
    esp_tls_conn_delete(tls);
    DELAY_MS(300);
}

void test_tls(void)
{
    printf("mbedTLS %s\n", MBEDTLS_VERSION_STRING);
#ifdef CONFIG_MBEDTLS_SSL_PROTO_TLS1_3
    psa_crypto_init();
#endif
    TaskHandle_t server = NULL;
    xTaskCreate(server_task, "tls_server", 7168, NULL, 5, &server);
    DELAY_MS(100);
    try_connect(ca_pem, "board.test", true, "with the right certificate");
    try_connect(other_ca_pem, "board.test", false, "with an unknown CA");
    try_connect(ca_pem, "other.test", false, "with another host name");
    try_connect(ca_pem, "board.test", true, "after two refused connections");
    printf("lowest free heap %d\n", (int)esp_get_minimum_free_heap_size());
    vTaskDelete(server);
}
