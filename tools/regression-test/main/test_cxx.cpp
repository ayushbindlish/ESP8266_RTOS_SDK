#include <chrono>
#include <memory>
#include <sys/time.h>
#include "test.h"

#include "esp_task_wdt.h" /* must be usable from C++ */

void test_cxx(void)
{
    esp_task_wdt_reset();
    CHECK(true, "esp_task_wdt.h links from C++");

    auto first = std::make_shared<int>(42);
    long one = first.use_count();
    {
        std::shared_ptr<int> second = first;
        CHECK(one == 1 && first.use_count() == 2 && *second == 42, "copying a shared_ptr");
    }
    CHECK(first.use_count() == 1, "destroying the copy of a shared_ptr");

    if (sizeof(time_t) >= 8) {
        timeval old, date = {(time_t)2538907200LL, 0}; /* 2050-06-15 12:00 */
        gettimeofday(&old, nullptr);
        settimeofday(&date, nullptr);
        auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        settimeofday(&old, nullptr);
        CHECK(now == 2538907200LL, "std::chrono in 2050");
    }
}
