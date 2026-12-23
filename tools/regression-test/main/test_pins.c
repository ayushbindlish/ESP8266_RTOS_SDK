/* Nothing needs to be connected. Uses GPIO4, 5 and 14 (D2, D1 and D5 on a NodeMCU) and UART1 TX (GPIO2). */
#include "test.h"

#include "driver/gpio.h"
#include "driver/i2c.h"
#include "driver/ir_rx.h"
#include "driver/ledc.h"
#include "driver/pwm.h"
#include "driver/sigma_delta.h"
#include "driver/uart.h"
#include "rom/ets_sys.h"
#include "esp8266/pin_mux_register.h"
#include "esp_timer.h"

#define PIN_A 4
#define PIN_B 5
#define PIN_IR 14
#define PIN_JTAG 14 /* belongs to JTAG after reset */
#define PIN_LOW 15  /* NodeMCU boards pull it down with a resistor stronger than the pull-up in the chip */

static esp_err_t i2c_write(int len, TickType_t ticks)
{
    static uint8_t data[250];
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();

    i2c_master_start(cmd);
    for (; len > 0; len -= sizeof(data))
        i2c_master_write(cmd, data, sizeof(data), true);
    i2c_master_stop(cmd);
    esp_err_t err = i2c_master_cmd_begin(I2C_NUM_0, cmd, ticks);
    i2c_cmd_link_delete(cmd);
    return err;
}

/* There is no I2C device. A data line that is always low looks like a device that answers every byte,
 * and a clock line that is always low like a device that holds down the clock for ever. */
static void test_i2c(void)
{
    i2c_config_t answers = {.mode = I2C_MODE_MASTER, .sda_io_num = PIN_LOW, .scl_io_num = PIN_A, .scl_pullup_en = 1, .clk_stretch_tick = 300};
    i2c_config_t stuck = {.mode = I2C_MODE_MASTER, .sda_io_num = PIN_A, .scl_io_num = PIN_LOW, .sda_pullup_en = 1, .clk_stretch_tick = 300};
    i2c_config_t nobody = {.mode = I2C_MODE_MASTER, .sda_io_num = PIN_A, .scl_io_num = PIN_B, .sda_pullup_en = 1, .scl_pullup_en = 1, .clk_stretch_tick = 300};

    i2c_driver_install(I2C_NUM_0, I2C_MODE_MASTER);
    i2c_param_config(I2C_NUM_0, &answers);
    int64_t us = esp_timer_get_time();
    TickType_t ticks = xTaskGetTickCount();
    esp_err_t err = i2c_write(1000, 1000);
    ticks = xTaskGetTickCount() - ticks;
    int expected = (esp_timer_get_time() - us) / 1000 / portTICK_PERIOD_MS;
    CHECK(err == ESP_OK, "I2C write of 1000 bytes: 0x%x", err);
    CHECK(expected > 2 && abs((int)ticks - expected) <= 1, "I2C lets interrupts run: %d of %d ticks", (int)ticks, expected);
    CHECK(i2c_write(1000, 2) == ESP_ERR_TIMEOUT, "I2C transfer longer than its timeout");

    i2c_param_config(I2C_NUM_0, &stuck);
    ticks = xTaskGetTickCount();
    err = i2c_write(250, 20);
    ticks = xTaskGetTickCount() - ticks;
    CHECK(err == ESP_ERR_TIMEOUT && ticks >= 20 && ticks <= 23, "I2C clock held down: 0x%x after %d ticks", err, (int)ticks);

    i2c_param_config(I2C_NUM_0, &nobody);
    err = i2c_write(250, 20);
    CHECK(err == ESP_FAIL, "I2C without a device: 0x%x", err);
    i2c_driver_delete(I2C_NUM_0);
}

static void test_gpio_direction(void)
{
    PIN_FUNC_SELECT(PERIPHS_IO_MUX_MTMS_U, FUNC_MTMS);
    gpio_set_direction(PIN_JTAG, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_JTAG, 1);
    int high = gpio_get_level(PIN_JTAG);
    gpio_set_level(PIN_JTAG, 0);
    int low = gpio_get_level(PIN_JTAG);
    int gpio = READ_PERI_REG(PERIPHS_IO_MUX_MTMS_U) >> 4 & 3;
    gpio_set_direction(PIN_JTAG, GPIO_MODE_INPUT);
    CHECK(high == 1 && low == 0 && gpio == 3, "gpio_set_direction() makes GPIO%d a GPIO: %d %d, function %d", PIN_JTAG, high, low, gpio);
}

/* Percentage of the time that a pin is high */
static int high_percent(int pin)
{
    int high = 0;

    for (int i = 0; i < 2000; i++) {
        high += gpio_get_level(pin);
        ets_delay_us(7);
    }
    return high / 20;
}

static void ir_low_then_high(int low_us, int high_us)
{
    gpio_set_level(PIN_IR, 0);
    ets_delay_us(low_us);
    gpio_set_level(PIN_IR, 1);
    ets_delay_us(high_us);
}

static void test_ir_rx(void)
{
    ir_rx_config_t config = {.io_num = PIN_IR, .buf_len = 64};
    ir_rx_nec_data_t data[4] = {0};
    int good = 0;
    UBaseType_t priority = uxTaskPriorityGet(NULL);

    ir_rx_init(&config);
    gpio_set_direction(PIN_IR, GPIO_MODE_OUTPUT); /* the test drives its own input */
    gpio_set_level(PIN_IR, 1);

    for (uint32_t code = 1; code <= 4; code++) {
        DELAY_MS(200);
        vTaskPrioritySet(NULL, configMAX_PRIORITIES - 1); /* a pause by another task would spoil the signal */
        ir_low_then_high(9000, 4500);
        for (int bit = 0; bit < 32; bit++)
            ir_low_then_high(560, (code * 0x01020304 >> bit) & 1 ? 1690 : 560);
        ir_low_then_high(560, 560);
        vTaskPrioritySet(NULL, priority);
    }

    int count = ir_rx_recv_data(data, 4, 1000 / portTICK_PERIOD_MS);
    for (uint32_t code = 1; code <= 4; code++)
        good += data[code - 1].val == code * 0x01020304;
    CHECK(count == 4 && good == 4, "ir_rx receives 4 codes: returned %d, %d correct", count, good);
    ir_rx_deinit();
}

static volatile bool s_uart_done;

static void uart_task(void *arg)
{
    static char text[300];

    memset(text, 'U', sizeof(text));
    for (int i = 0; i < 20; i++)
        uart_write_bytes(UART_NUM_1, text, sizeof(text));
    s_uart_done = true;
    vTaskDelete(NULL);
}

static void test_uart_without_tx_buffer(void)
{
    uart_config_t config = {.baud_rate = 115200, .data_bits = UART_DATA_8_BITS, .stop_bits = UART_STOP_BITS_1};

    uart_param_config(UART_NUM_1, &config);
    uart_driver_install(UART_NUM_1, 256, 0, 0, NULL, 0);
    xTaskCreate(uart_task, "uart", 2048, NULL, 5, NULL);
    DELAY_MS(1500);
    CHECK(s_uart_done, "uart writes without a TX buffer finish");
    if (s_uart_done)
        uart_driver_delete(UART_NUM_1);
}

static void test_ledc(void)
{
    ledc_timer_config_t timer = {.duty_resolution = LEDC_TIMER_13_BIT, .freq_hz = 1000};
    ledc_channel_config_t channel = {.channel = 0, .gpio_num = PIN_A};
    int a, b;

    ledc_timer_config(&timer);
    ledc_channel_config(&channel);
    channel.channel = 1;
    channel.gpio_num = PIN_B;
    ledc_channel_config(&channel);
    ledc_fade_func_install(0);
    for (int i = 0; i < 2; i++) {
        ledc_set_duty(0, i, 4098);
        ledc_update_duty(0, i);
    }
    DELAY_MS(200);

    ledc_stop(0, 0, 0);
    DELAY_MS(200);
    a = high_percent(PIN_A);
    b = high_percent(PIN_B);
    CHECK(a == 0 && abs(b - 50) < 5, "ledc_stop(0) keeps one pin low, the other runs: %d%% %d%%", a, b);

    ledc_stop(0, 0, 1);
    DELAY_MS(200);
    a = high_percent(PIN_A);
    b = high_percent(PIN_B);
    CHECK(a == 100 && abs(b - 50) < 5, "ledc_stop(1) keeps one pin high, the other runs: %d%% %d%%", a, b);

    ledc_set_duty(0, 0, 4098);
    ledc_update_duty(0, 0);
    DELAY_MS(200);
    a = high_percent(PIN_A);
    CHECK(abs(a - 50) < 5, "ledc runs again after ledc_stop(): %d%%", a);
}

void test_pins(void)
{
    i2c_config_t i2c = {.mode = I2C_MODE_MASTER, .sda_io_num = PIN_A, .scl_io_num = PIN_B};
    uint32_t pins[] = {PIN_A}, duties[] = {500};

    CHECK(i2c_param_config(I2C_NUM_0, &i2c) != ESP_OK, "i2c_param_config() before install returns an error");

    CHECK(sigma_delta_set_output(16) != ESP_OK && sigma_delta_clear_output(17) != ESP_OK, "sigma_delta rejects bad pins");
    CHECK(sigma_delta_set_output(PIN_A) == ESP_OK && sigma_delta_clear_output(PIN_A) == ESP_OK, "sigma_delta accepts GPIO%d", PIN_A);

    pwm_init(1000, duties, 1, pins);
    pwm_start();
    DELAY_MS(50);
    int running = high_percent(PIN_A);
    pwm_deinit();
    int stopped = high_percent(PIN_A);
    CHECK(abs(running - 50) < 5 && stopped == 0, "pwm_deinit() leaves the pin low: %d%% then %d%%", running, stopped);

    test_gpio_direction();
    test_i2c();
    test_ir_rx();
    test_uart_without_tx_buffer();
    test_ledc(); /* last: the ledc task cannot be stopped */
}
