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

#define PIN_A 4
#define PIN_B 5
#define PIN_IR 14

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

    ir_rx_init(&config);
    gpio_set_direction(PIN_IR, GPIO_MODE_OUTPUT); /* the test drives its own input */
    gpio_set_level(PIN_IR, 1);

    for (uint32_t code = 1; code <= 4; code++) {
        DELAY_MS(200);
        ir_low_then_high(9000, 4500);
        for (int bit = 0; bit < 32; bit++)
            ir_low_then_high(560, (code * 0x01020304 >> bit) & 1 ? 1690 : 560);
        ir_low_then_high(560, 560);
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

    test_ir_rx();
    test_uart_without_tx_buffer();
    test_ledc(); /* last: the ledc task cannot be stopped */
}
