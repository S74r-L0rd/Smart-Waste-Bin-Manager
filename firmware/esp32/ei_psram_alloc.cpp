// Strong overrides for Edge Impulse's weak malloc functions.
//
// The EI Espressif porting layer declares ei_malloc / ei_calloc / ei_free with
// __attribute__((weak)), so these definitions win at link time without touching
// any library file. All EI inference arena allocations are redirected to PSRAM
// (SPIRAM), which frees internal SRAM for the camera DMA and stack.
//
// Falls back to internal RAM if a PSRAM allocation fails, so the firmware
// still runs on boards without PSRAM (just with less headroom).

#if !defined(WOKWI_MODE) || WOKWI_MODE == false

#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include <string.h>
#include <stddef.h>

static void *psram_aligned_alloc(size_t size) {
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
    void *ptr = heap_caps_aligned_alloc(16, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!ptr) {
        ptr = heap_caps_aligned_alloc(16, size, MALLOC_CAP_DEFAULT);
    }
#else
    void *ptr = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!ptr) {
        ptr = malloc(size);
    }
#endif
    return ptr;
}

void *ei_malloc(size_t size) {
    return psram_aligned_alloc(size);
}

void *ei_calloc(size_t nitems, size_t size) {
    size_t total = nitems * size;
    void *ptr = psram_aligned_alloc(total);
    if (ptr) {
        memset(ptr, 0, total);
    }
    return ptr;
}

void ei_free(void *ptr) {
    heap_caps_free(ptr);
}

#endif // !WOKWI_MODE
