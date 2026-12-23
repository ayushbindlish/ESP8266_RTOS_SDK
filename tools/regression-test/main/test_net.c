/* Network tests over the loopback address. They need no Wi-Fi network. */
#include "test.h"

#include <stdlib.h>

#include "esp_http_server.h"
#include "esp_system.h"
#include "esp_transport.h"
#include "esp_transport_tcp.h"
#include "esp_transport_ws.h"
#include "esp_wifi.h"
#include "lwip/sockets.h"
#include "mdns.h"
#include "mqtt_client.h"

#define WS_HANDSHAKE                                    \
    "GET /ws HTTP/1.1\r\nHost: a\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n" \
    "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"

static volatile int s_ws_len, s_ws_err, s_ws_good;

static esp_err_t get_handler(httpd_req_t *req)
{
    return httpd_resp_send(req, "ok", 2);
}

/* Counts the letters "A" and sends the message back */
static esp_err_t ws_handler(httpd_req_t *req)
{
    uint8_t data[64] = {0};
    httpd_ws_frame_t frame = {.type = HTTPD_WS_TYPE_TEXT, .payload = data};

    if (req->method == HTTP_GET)
        return ESP_OK;

    int good = 0;
    s_ws_err = httpd_ws_recv_frame(req, &frame, sizeof(data) - 1);
    for (int i = 0; i < sizeof(data); i++)
        good += data[i] == 'A';
    s_ws_good = good;
    s_ws_len = frame.len;
    return s_ws_err ? s_ws_err : httpd_ws_send_frame(req, &frame);
}

static void test_ws_server(void)
{
    char reply[256] = {0};
    int s = test_connect(80);

    send(s, WS_HANDSHAKE "Sec-WebSocket-Protocol: chatXYZ\r\n\r\n", strlen(WS_HANDSHAKE "Sec-WebSocket-Protocol: chatXYZ\r\n\r\n"), 0);
    recv(s, reply, sizeof(reply) - 1, 0);
    CHECK(strstr(reply, " 101 ") && !strstr(reply, "Sec-WebSocket-Protocol: chat"), "WebSocket server does not accept \"chatXYZ\" as \"chat\"");

    uint8_t frame[46] = {0x81, 0x80 | 40, 1, 2, 3, 4};
    for (int i = 0; i < 40; i++)
        frame[6 + i] = 'A' ^ frame[2 + i % 4];

    send(s, frame, sizeof(frame), 0);
    DELAY_MS(300);
    CHECK(s_ws_err == 0 && s_ws_len == 40 && s_ws_good == 40, "WebSocket frame in one packet: err %d, %d good bytes", s_ws_err, s_ws_good);

    s_ws_good = 0;
    send(s, frame, 16, 0);
    DELAY_MS(300);
    send(s, frame + 16, sizeof(frame) - 16, 0);
    DELAY_MS(300);
    CHECK(s_ws_err == 0 && s_ws_len == 40 && s_ws_good == 40, "WebSocket frame in two packets: err %d, %d good bytes", s_ws_err, s_ws_good);
    close(s);
}

static int ws_client(int port, char *reply, int len)
{
    char message[] = "ping-pong"; /* the client changes it while sending, so it must be in RAM */
    esp_transport_handle_t tcp = esp_transport_tcp_init();
    esp_transport_handle_t ws = esp_transport_ws_init(tcp);

    esp_transport_ws_set_path(ws, "/ws");
    int ret = esp_transport_connect(ws, "127.0.0.1", port, 3000);
    if (ret == 0) {
        esp_transport_ws_send_raw(ws, WS_TRANSPORT_OPCODES_TEXT, message, strlen(message), 2000);
        esp_transport_read(ws, reply, len, 3000);
    }
    esp_transport_close(ws);
    esp_transport_destroy(ws);
    esp_transport_destroy(tcp);
    return ret;
}

/* Answers a WebSocket handshake with 2000 bytes and no end of header */
static void long_header_server(void *arg)
{
    char data[200];
    int listener = test_listen(8080);
    int s = accept(listener, NULL, NULL);

    recv(s, data, sizeof(data), 0);
    memset(data, 'h', sizeof(data));
    for (int i = 0; i < 10; i++)
        send(s, data, sizeof(data), 0);
    DELAY_MS(500);
    close(s);
    close(listener);
    vTaskDelete(NULL);
}

static void test_http(void)
{
    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    httpd_uri_t get = {.uri = "/", .method = HTTP_GET, .handler = get_handler};
    httpd_uri_t ws = {.uri = "/ws", .method = HTTP_GET, .handler = ws_handler, .is_websocket = true, .supported_subprotocol = "chat"};
    char reply[64] = {0};

    config.max_open_sockets = 3;
    httpd_start(&server, &config);
    httpd_register_uri_handler(server, &get);
    httpd_register_uri_handler(server, &ws);

    int s = test_connect(80);
    send(s, "GET / HTTP/1.1\r\nHost: a\r\n\r\n", 27, 0);
    recv(s, reply, sizeof(reply) - 1, 0);
    close(s);
    CHECK(strstr(reply, "200 OK"), "HTTP server answers");

    test_ws_server();

    memset(reply, 0, sizeof(reply));
    int ret = ws_client(80, reply, sizeof(reply) - 1);
    CHECK(ret == 0 && !strcmp(reply, "ping-pong"), "WebSocket client gets its message back: %s", reply);
    httpd_stop(server);

    xTaskCreate(long_header_server, "long", 2048, NULL, 5, NULL);
    DELAY_MS(50);
    ret = ws_client(8080, reply, sizeof(reply) - 1);
    CHECK(ret != 0, "WebSocket client survives a header that is too long");
}

static int recv_all(int s, uint8_t *data, int len)
{
    int got = 0;

    while (got < len) {
        int n = recv(s, data + got, len - got, 0);
        if (n <= 0)
            return -1;
        got += n;
    }
    return got;
}

/* A very small MQTT broker: one client, and every message is sent back at QoS 0 */
static void broker_task(void *arg)
{
    int listener = test_listen(1883);
    int s = accept(listener, NULL, NULL);
    uint8_t *data = malloc(1024);
    uint8_t type;

    while (recv_all(s, &type, 1) == 1 && type >> 4 != 14) {
        uint8_t byte, head[4], *ack;
        int len = 0, shift = 0, n = 0;

        do {
            if (recv_all(s, &byte, 1) != 1)
                goto end;
            len |= (byte & 127) << shift;
            shift += 7;
        } while (byte & 128);
        if (len > 1024 || recv_all(s, data, len) != len)
            break;

        switch (type >> 4) {
        case 1: /* CONNECT */
            send(s, "\x20\x02\x00\x00", 4, 0);
            break;
        case 8: /* SUBSCRIBE */
            ack = (uint8_t[]){0x90, 3, data[0], data[1], 1};
            send(s, ack, 5, 0);
            break;
        case 12: /* PING */
            send(s, "\xd0\x00", 2, 0);
            break;
        case 3: { /* PUBLISH */
            int topic = 2 + (data[0] << 8 | data[1]);
            int id = type & 6 ? 2 : 0;
            if (id) {
                ack = (uint8_t[]){0x40, 2, data[topic], data[topic + 1]};
                send(s, ack, 4, 0);
            }
            head[n++] = 0x30;
            for (int left = len - id; ; left >>= 7) {
                head[n++] = (left & 127) | (left > 127 ? 128 : 0);
                if (left <= 127)
                    break;
            }
            send(s, head, n, 0);
            send(s, data, topic, 0);
            send(s, data + topic + id, len - topic - id, 0);
            break;
        }
        }
    }
end:
    free(data);
    close(s);
    close(listener);
    vTaskDelete(NULL);
}

static volatile int s_mqtt_connected, s_mqtt_subscribed, s_mqtt_acks, s_mqtt_messages, s_mqtt_good;

static esp_err_t mqtt_event(esp_mqtt_event_handle_t event)
{
    switch (event->event_id) {
    case MQTT_EVENT_CONNECTED:
        s_mqtt_connected++;
        break;
    case MQTT_EVENT_SUBSCRIBED:
        s_mqtt_subscribed++;
        break;
    case MQTT_EVENT_PUBLISHED:
        s_mqtt_acks++;
        break;
    case MQTT_EVENT_DATA:
        s_mqtt_messages++;
        for (int i = 0; i < event->data_len; i++)
            s_mqtt_good += event->data[i] == 'm';
        break;
    default:
        break;
    }
    return ESP_OK;
}

static void test_mqtt(void)
{
    static char message[600];
    esp_mqtt_client_config_t config = {.host = "127.0.0.1", .port = 1883, .event_handle = mqtt_event};

    memset(message, 'm', sizeof(message));
    xTaskCreate(broker_task, "broker", 3072, NULL, 6, NULL);
    DELAY_MS(50);

    esp_mqtt_client_handle_t client = esp_mqtt_client_init(&config);
    esp_mqtt_client_start(client);
    for (int i = 0; i < 50 && !s_mqtt_connected; i++)
        DELAY_MS(100);
    esp_mqtt_client_subscribe(client, "t", 1);
    for (int i = 0; i < 30 && !s_mqtt_subscribed; i++)
        DELAY_MS(100);
    for (int i = 0; i < 10; i++) /* 20 bytes at QoS 0, 600 bytes at QoS 1 */
        esp_mqtt_client_publish(client, "t", message, i % 2 ? 600 : 20, i % 2, 0);
    int waited = 0;
    while (waited < 15000 && (s_mqtt_acks < 5 || s_mqtt_messages < 10)) {
        DELAY_MS(50);
        waited += 50;
    }

    CHECK(s_mqtt_connected == 1 && s_mqtt_subscribed == 1, "MQTT connects and subscribes");
    /* QoS 1 is "at least once", the client sends a 600 byte message again if the answer takes more than a second */
    int again = s_mqtt_messages - 10;
    CHECK(s_mqtt_acks >= 5 && again >= 0 && again <= 5 && s_mqtt_good == 3100 + 600 * again,
          "MQTT messages come back: %d acks, %d messages, %d good bytes, %d ms", s_mqtt_acks, s_mqtt_messages, s_mqtt_good, waited);
    esp_mqtt_client_stop(client);
    esp_mqtt_client_destroy(client);
}

void test_net(void)
{
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t first = esp_wifi_init(&init), deinit = esp_wifi_deinit(), again = esp_wifi_init(&init);

    CHECK(!first && !deinit && !again, "esp_wifi_init() works again after deinit");
    CHECK(mdns_init() == ESP_OK && mdns_hostname_set("test") == ESP_OK && mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0) == ESP_OK, "mDNS starts");
    test_http();
    test_mqtt();
    mdns_free();
    esp_wifi_deinit();
}
