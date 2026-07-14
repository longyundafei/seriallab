#include "core/ring_buffer.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "CHECK failed: %s (%s:%d)\n", #condition,         \
                    __FILE__, __LINE__);                                        \
            abort();                                                            \
        }                                                                       \
    } while (0)

static void test_round_trip(void) {
    SlRingBuffer buffer;
    uint8_t output[8] = {0};
    const uint8_t input[] = {1, 2, 3, 4};

    CHECK(sl_ring_buffer_init(&buffer, 8) == 0);
    CHECK(sl_ring_buffer_write(&buffer, input, sizeof(input)) == sizeof(input));
    CHECK(sl_ring_buffer_size(&buffer) == sizeof(input));
    CHECK(sl_ring_buffer_read(&buffer, output, sizeof(output)) == sizeof(input));
    CHECK(memcmp(input, output, sizeof(input)) == 0);
    CHECK(sl_ring_buffer_size(&buffer) == 0);
    sl_ring_buffer_destroy(&buffer);
}

static void test_wrap_and_overflow(void) {
    SlRingBuffer buffer;
    uint8_t output[8] = {0};
    const uint8_t first[] = {1, 2, 3, 4, 5};
    const uint8_t second[] = {6, 7, 8, 9, 10};

    CHECK(sl_ring_buffer_init(&buffer, 8) == 0);
    CHECK(sl_ring_buffer_write(&buffer, first, sizeof(first)) == 5);
    CHECK(sl_ring_buffer_read(&buffer, output, 3) == 3);
    CHECK(sl_ring_buffer_write(&buffer, second, sizeof(second)) == 5);
    CHECK(sl_ring_buffer_size(&buffer) == 7);
    CHECK(sl_ring_buffer_read(&buffer, output, sizeof(output)) == 7);
    CHECK(output[0] == 4 && output[1] == 5 && output[6] == 10);

    CHECK(sl_ring_buffer_write(&buffer, second, sizeof(second)) == 5);
    CHECK(sl_ring_buffer_write(&buffer, first, sizeof(first)) == 2);
    CHECK(sl_ring_buffer_dropped(&buffer) == 3);
    sl_ring_buffer_destroy(&buffer);
}

int main(void) {
    test_round_trip();
    test_wrap_and_overflow();
    puts("ring_buffer_test: OK");
    return 0;
}
