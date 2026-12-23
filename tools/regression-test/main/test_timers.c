#include "test.h"

#include <sys/time.h>

#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"

static esp_timer_handle_t s_once, s_victim, s_killer, s_self;
static volatile int s_once_runs, s_victim_runs, s_killer_runs, s_self_runs;

static void once_cb(void *arg)
{
    if (++s_once_runs < 5)
        esp_timer_start_once(s_once, 20000);
}

static void victim_cb(void *arg)
{
    s_victim_runs++;
}

static void killer_cb(void *arg)
{
    if (++s_killer_runs == 1)
        esp_timer_delete(s_victim);
}

static void self_cb(void *arg)
{
    if (++s_self_runs == 3)
        esp_timer_delete(s_self);
}

static esp_timer_handle_t create(esp_timer_cb_t cb)
{
    esp_timer_create_args_t args = {.callback = cb, .name = "test"};
    esp_timer_handle_t timer = NULL;

    esp_timer_create(&args, &timer);
    return timer;
}

static void test_light_sleep(int ms)
{
    struct timeval tv1, tv2;

    esp_sleep_enable_timer_wakeup(ms * 1000);
    vTaskDelay(1);
    int64_t us = esp_timer_get_time();
    TickType_t ticks = xTaskGetTickCount();
    gettimeofday(&tv1, NULL);

    esp_light_sleep_start();

    int timer_ms = (esp_timer_get_time() - us) / 1000;
    int tick_ms = (xTaskGetTickCount() - ticks) * portTICK_PERIOD_MS;
    gettimeofday(&tv2, NULL);
    int tod_ms = (tv2.tv_sec - tv1.tv_sec) * 1000 + (tv2.tv_usec - tv1.tv_usec) / 1000;
    int limit = ms / 50 + 20;

    CHECK(abs(timer_ms - ms) < limit && abs(tick_ms - ms) < limit && abs(tod_ms - ms) < limit,
          "clock counts a %d ms light sleep: esp_timer %d, ticks %d, gettimeofday %d", ms, timer_ms, tick_ms, tod_ms);
}

void test_timers(void)
{
    s_once = create(once_cb);
    s_victim = create(victim_cb);
    s_killer = create(killer_cb);
    s_self = create(self_cb);

    esp_timer_start_once(s_victim, 300000);
    esp_timer_start_periodic(s_killer, 50000);
    esp_timer_start_periodic(s_self, 30000);
    esp_timer_start_once(s_once, 20000);
    DELAY_MS(600);
    esp_timer_stop(s_killer);

    CHECK(s_once_runs == 5, "one-shot timer restarts from its own callback: %d of 5", s_once_runs);
    CHECK(s_victim_runs == 0, "timer deleted from another callback does not run: %d", s_victim_runs);
    CHECK(s_self_runs == 3, "periodic timer deletes itself: %d of 3", s_self_runs);
    CHECK(s_killer_runs >= 10, "periodic timer keeps running: %d", s_killer_runs);
    esp_timer_delete(s_once);
    esp_timer_delete(s_killer);

    test_light_sleep(1000);
    test_light_sleep(5000);
}
