/*
 * I2C with a real device: a PCF8574 or PCF8574A, 8 pins over I2C, as on the small boards for character LCDs.
 * Connect SDA to D2, SCL to D1, VCC to 3V (not 5 V) and GND to G. The board needs pull-up resistors, LCD boards have them.
 */
#include "test.h"

#include "driver/gpio.h"
#include "driver/i2c.h"
#include "freertos/semphr.h"

#define PIN_SDA GPIO_NUM_4
#define PIN_SCL GPIO_NUM_5

#define PINS 0xf7 /* P3 switches a transistor on LCD boards, so it does not read back as it was written */

static uint8_t s_addr;

/* Write len times the same byte, 0 for none, then read one byte after a repeated start if in is not NULL */
static esp_err_t transfer(uint8_t addr, uint8_t out, int len, uint8_t *in, TickType_t ticks)
{
    uint8_t data[50];
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();

    memset(data, out, sizeof(data));
    if (len || !in) {
        i2c_master_start(cmd);
        i2c_master_write_byte(cmd, addr << 1 | I2C_MASTER_WRITE, true);
        for (int n; len > 0; len -= n) {
            n = len < sizeof(data) ? len : sizeof(data);
            i2c_master_write(cmd, data, n, true);
        }
    }
    if (in) {
        i2c_master_start(cmd);
        i2c_master_write_byte(cmd, addr << 1 | I2C_MASTER_READ, true);
        i2c_master_read_byte(cmd, in, I2C_MASTER_NACK);
    }
    i2c_master_stop(cmd);
    esp_err_t err = i2c_master_cmd_begin(I2C_NUM_0, cmd, ticks);
    i2c_cmd_link_delete(cmd);
    return err;
}

/* Write every value and read it back. Returns how many were wrong. */
static int write_and_read(int rounds, int step)
{
    int bad = 0;

    for (int i = 0; i < rounds; i++) {
        uint8_t out = i * step, in = ~out;
        if (transfer(s_addr, out, 1, &in, 100) != ESP_OK || ((in ^ out) & PINS))
            bad++;
    }
    return bad;
}

typedef struct {
    int step, bad;
    SemaphoreHandle_t done;
} task_arg_t;

static void i2c_task(void *p)
{
    task_arg_t *arg = p;

    arg->bad = write_and_read(500, arg->step);
    xSemaphoreGive(arg->done);
    vTaskDelete(NULL);
}

void test_i2c_device(void)
{
    i2c_config_t config = {.mode = I2C_MODE_MASTER, .sda_io_num = PIN_SDA, .scl_io_num = PIN_SCL, .sda_pullup_en = 1, .scl_pullup_en = 1, .clk_stretch_tick = 300};
    int found = 0;
    uint8_t in = 0;

    i2c_driver_install(I2C_NUM_0, I2C_MODE_MASTER);
    i2c_param_config(I2C_NUM_0, &config);
    for (int addr = 0x08; addr < 0x78; addr++) {
        if (transfer(addr, 0, 0, NULL, 100) == ESP_OK) {
            found++;
            if ((addr & 0x78) == 0x20 || (addr & 0x78) == 0x38)
                s_addr = addr;
        }
    }
    if (!s_addr) {
        printf("SKIP I2C device, needs a PCF8574 on D2 (SDA) and D1 (SCL), %d other devices answer\n", found);
        i2c_driver_delete(I2C_NUM_0);
        return;
    }
    CHECK(found == 1, "I2C finds one device, a PCF8574 at address 0x%02x (%d answer)", s_addr, found);
    CHECK(transfer(s_addr ^ 1, 0x55, 1, NULL, 100) == ESP_FAIL, "I2C write to an address that nobody has fails");

    int bad = write_and_read(256, 1);
    CHECK(bad == 0, "I2C writes 256 values and reads them back (%d wrong)", bad);

    transfer(s_addr, 0x00, 1, NULL, 100);
    esp_err_t err = transfer(s_addr, 0xa5, 1000, &in, 1000);
    CHECK(err == ESP_OK && ((in ^ 0xa5) & PINS) == 0, "I2C writes 1000 bytes in one transfer: 0x%x, reads 0x%02x", err, in);

    err = transfer(s_addr, 0x5a, 1000, NULL, 2);
    bad = write_and_read(256, 7);
    CHECK(err == ESP_ERR_TIMEOUT && bad == 0, "I2C works again after a timeout in the middle of a transfer: 0x%x (%d wrong)", err, bad);

    task_arg_t args[2] = {{.step = 1}, {.step = 11}};
    for (int i = 0; i < 2; i++) {
        args[i].done = xSemaphoreCreateBinary();
        xTaskCreate(i2c_task, "i2c", 2048, &args[i], uxTaskPriorityGet(NULL) + 1 + i, NULL);
    }
    for (int i = 0; i < 2; i++) {
        xSemaphoreTake(args[i].done, portMAX_DELAY);
        vSemaphoreDelete(args[i].done);
    }
    CHECK(args[0].bad == 0 && args[1].bad == 0, "I2C used by two tasks at once (%d and %d wrong of 500)", args[0].bad, args[1].bad);

    transfer(s_addr, 0xff, 1, NULL, 100);
    i2c_driver_delete(I2C_NUM_0);
}
