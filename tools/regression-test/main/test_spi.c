/*
 * SPI slave. The same board is the master too, it moves other pins by software.
 * Needs four wires: D1-D5 (clock), D4-D7 (MOSI), D0-D6 (MISO), D2-D8 (chip select).
 */
#include "test.h"

#include "driver/gpio.h"
#include "driver/spi.h"
#include "esp_libc.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "rom/ets_sys.h"

#define M_CLK GPIO_NUM_5
#define M_MOSI GPIO_NUM_2
#define M_MISO GPIO_NUM_16
#define M_CS GPIO_NUM_4

#define S_CLK GPIO_NUM_14
#define S_MOSI GPIO_NUM_13
#define S_MISO GPIO_NUM_12
#define S_CS GPIO_NUM_15

/* Commands of the slave hardware */
#define CMD_WRITE_BUFFER 2
#define CMD_READ_BUFFER 3

#define MAX_LEN 64
#define GUARD 0xa5

static volatile uint32_t s_events;
static SemaphoreHandle_t s_done;

static void IRAM_ATTR slave_event(int event, void *arg)
{
    BaseType_t woken = pdFALSE;

    if (event == SPI_TRANS_DONE_EVENT) {
        s_events |= *(uint32_t *)arg;
        xSemaphoreGiveFromISR(s_done, &woken);
        if (woken)
            portYIELD_FROM_ISR();
    }
}

/* SPI mode 0, about 100 kHz */
static uint8_t master_byte(uint8_t out)
{
    uint8_t in = 0;

    for (int bit = 7; bit >= 0; bit--) {
        gpio_set_level(M_MOSI, (out >> bit) & 1);
        os_delay_us(4);
        /* The slave reads MOSI when the clock goes up, and changes MISO 33 to 50 ns later. That is fine for a master in
           hardware, which reads at the edge, but this one is slower and has to read before it. */
        in = in << 1 | gpio_get_level(M_MISO);
        gpio_set_level(M_CLK, 1);
        os_delay_us(2);
        gpio_set_level(M_MOSI, !((out >> bit) & 1)); /* a slave that reads when the clock goes down gets this */
        os_delay_us(2);
        gpio_set_level(M_CLK, 0);
    }
    return in;
}

/* One transfer. Returns the events that the slave reported. */
static uint32_t master_transfer(uint8_t cmd, uint8_t addr, const uint8_t *out, uint8_t *in, int len)
{
    s_events = 0;
    xSemaphoreTake(s_done, 0);
    /* After 64 bytes the slave's interrupt comes at once, and it waits until chip select is high. The master is on the
       same CPU, so it has to finish first. */
    portENTER_CRITICAL();
    gpio_set_level(M_CS, 0);
    os_delay_us(10);
    master_byte(cmd);
    master_byte(addr);
    for (int i = 0; i < len; i++) {
        uint8_t byte = master_byte(out ? out[i] : 0);
        if (in)
            in[i] = byte;
    }
    os_delay_us(10);
    gpio_set_level(M_CS, 1);
    portEXIT_CRITICAL();
    xSemaphoreTake(s_done, pdMS_TO_TICKS(100));
    return s_events;
}

static bool wire(gpio_num_t from, gpio_num_t to)
{
    bool ok = true;

    gpio_set_direction(to, GPIO_MODE_INPUT);
    gpio_set_direction(from, GPIO_MODE_OUTPUT);
    for (int i = 0; i < 6; i++) {
        gpio_set_level(from, i & 1);
        os_delay_us(20);
        ok = ok && gpio_get_level(to) == (i & 1);
    }
    gpio_set_direction(from, GPIO_MODE_INPUT);
    return ok;
}

static void slave_trans(uint16_t *cmd, uint32_t *addr, void *mosi, void *miso, int len)
{
    spi_trans_t trans = {.cmd = cmd, .addr = addr, .mosi = mosi, .miso = miso};

    trans.bits.cmd = 8;
    trans.bits.addr = 8;
    trans.bits.mosi = mosi ? len * 8 : 0;
    trans.bits.miso = miso ? len * 8 : 0;
    spi_trans(HSPI_HOST, &trans);
}

static void test_receive(int offset)
{
    static uint32_t memory[MAX_LEN / 4 + 3];
    uint8_t *buf = (uint8_t *)memory + offset;
    uint8_t data[MAX_LEN];
    int bad_data = 0, overwritten = 0, bad_header = 0, no_event = 0;

    for (int len = 1; len <= MAX_LEN; len++) {
        uint16_t cmd = 0;
        uint32_t addr = 0;

        for (int i = 0; i < len; i++)
            data[i] = i * 37 + len;
        memset(memory, GUARD, sizeof(memory));
        if (!(master_transfer(CMD_WRITE_BUFFER, 0, data, NULL, len) & SPI_SLV_WR_BUF_DONE))
            no_event++;
        slave_trans(&cmd, &addr, buf, NULL, len);
        if ((cmd & 0xff) != CMD_WRITE_BUFFER)
            bad_header++;
        if (memcmp(buf, data, len) != 0)
            bad_data++;
        for (uint8_t *p = buf + len; p < (uint8_t *)memory + sizeof(memory); p++) {
            if (*p != GUARD) {
                overwritten++;
                break;
            }
        }
    }
    CHECK(!no_event && !bad_header && !bad_data, "SPI slave receives 1 to 64 bytes, buffer offset %d (wrong: %d events, %d commands, %d data)",
          offset, no_event, bad_header, bad_data);
    CHECK(!overwritten, "SPI slave does not write after the buffer, offset %d (%d lengths did)", offset, overwritten);
}

static void test_send(int offset)
{
    static uint32_t memory[MAX_LEN / 4 + 1];
    uint8_t *buf = (uint8_t *)memory + offset;
    uint8_t in[MAX_LEN];
    int bad_data = 0, no_event = 0;

    for (int len = 1; len <= MAX_LEN; len++) {
        for (int i = 0; i < len; i++)
            buf[i] = i * 73 + len;
        slave_trans(NULL, NULL, NULL, buf, len);
        if (!(master_transfer(CMD_READ_BUFFER, 0, NULL, in, len) & SPI_SLV_RD_BUF_DONE))
            no_event++;
        if (memcmp(buf, in, len) != 0)
            bad_data++;
    }
    CHECK(!no_event && !bad_data, "SPI slave sends 1 to 64 bytes, buffer offset %d (wrong: %d events, %d data)", offset, no_event, bad_data);
}

void test_spi(void)
{
    bool clk = wire(M_CLK, S_CLK), mosi = wire(M_MOSI, S_MOSI), miso = wire(S_MISO, M_MISO), cs = wire(M_CS, S_CS);

    if (!clk || !mosi || !miso || !cs) {
        printf("SKIP SPI slave, needs wires: D1-D5 %s, D4-D7 %s, D0-D6 %s, D2-D8 %s\n", clk ? "ok" : "missing", mosi ? "ok" : "missing",
               miso ? "ok" : "missing", cs ? "ok" : "missing");
        return;
    }

    gpio_set_level(M_CS, 1);
    gpio_set_level(M_CLK, 0);
    gpio_set_direction(M_CS, GPIO_MODE_OUTPUT);
    gpio_set_direction(M_CLK, GPIO_MODE_OUTPUT);
    gpio_set_direction(M_MOSI, GPIO_MODE_OUTPUT);

    esp_log_level_set("spi", ESP_LOG_NONE); /* a warning for every unaligned buffer */
    s_done = xSemaphoreCreateBinary();
    spi_config_t config = {
        .interface.val = SPI_DEFAULT_INTERFACE,
        .intr_enable.val = SPI_SLAVE_DEFAULT_INTR_ENABLE,
        .event_cb = slave_event,
        .mode = SPI_SLAVE_MODE,
        .clk_div = SPI_2MHz_DIV,
    };
    esp_err_t err = spi_init(HSPI_HOST, &config);
    CHECK(err == ESP_OK, "SPI slave starts");
    if (err == ESP_OK) {
        slave_trans(NULL, NULL, NULL, NULL, 0); /* sets the length of the command and the address */
        test_receive(0);
        test_receive(1);
        test_send(0);
        test_send(1);
        CHECK(spi_deinit(HSPI_HOST) == ESP_OK, "SPI slave stops");
        CHECK(spi_init(HSPI_HOST, &config) == ESP_OK, "SPI slave starts again");
        slave_trans(NULL, NULL, NULL, NULL, 0);
        test_receive(0);
        test_send(0);
        spi_deinit(HSPI_HOST);
    }

    static const gpio_num_t pins[] = {M_CLK, M_MOSI, M_CS, S_CLK, S_MOSI, S_MISO, S_CS};
    for (int i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
        gpio_config_t input = {.pin_bit_mask = 1 << pins[i], .mode = GPIO_MODE_INPUT};
        gpio_config(&input);
    }
    vSemaphoreDelete(s_done);
}
