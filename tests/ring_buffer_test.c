#include "core/ring_buffer.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void test_round_trip(void) {
    SlRingBuffer buffer;
    uint8_t output[8] = {0};
    const uint8_t input[] = {1, 2, 3, 4};

    assert(sl_ring_buffer_init(&buffer, 8) == 0);
    assert(sl_ring_buffer_write(&buffer, input, sizeof(input)) == sizeof(input));
    assert(sl_ring_buffer_size(&buffer) == sizeof(input));
    assert(sl_ring_buffer_read(&buffer, output, sizeof(output)) == sizeof(input));
    assert(memcmp(input, output, sizeof(input)) == 0);
    assert(sl_ring_buffer_size(&buffer) == 0);
    sl_ring_buffer_destroy(&buffer);
}

static void test_wrap_and_overflow(void) {
    SlRingBuffer buffer;
    uint8_t output[8] = {0};
    const uint8_t first[] = {1, 2, 3, 4, 5};
    const uint8_t second[] = {6, 7, 8, 9, 10};

    assert(sl_ring_buffer_init(&buffer, 8) == 0);
    assert(sl_ring_buffer_write(&buffer, first, sizeof(first)) == 5);
    assert(sl_ring_buffer_read(&buffer, output, 3) == 3);
    assert(sl_ring_buffer_write(&buffer, second, sizeof(second)) == 5);
    assert(sl_ring_buffer_size(&buffer) == 7);
    assert(sl_ring_buffer_read(&buffer, output, sizeof(output)) == 7);
    assert(output[0] == 4 && output[1] == 5 && output[6] == 10);

    assert(sl_ring_buffer_write(&buffer, second, sizeof(second)) == 5);
    assert(sl_ring_buffer_write(&buffer, first, sizeof(first)) == 2);
    assert(sl_ring_buffer_dropped(&buffer) == 3);
    sl_ring_buffer_destroy(&buffer);
}

int main(void) {
    test_round_trip();
    test_wrap_and_overflow();
    puts("ring_buffer_test: OK");
    return 0;
}
