#include "test.h"

#include "esp_task_wdt.h" /* must be usable from C++ */

void test_cxx(void)
{
    esp_task_wdt_reset();
    CHECK(true, "esp_task_wdt.h links from C++");
}
