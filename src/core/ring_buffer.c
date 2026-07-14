#include "core/ring_buffer.h"

#include <stdlib.h>

int sl_ring_buffer_init(SlRingBuffer *buffer, size_t capacity) {
    if (buffer == NULL || capacity < 2) {
        return -1;
    }

    buffer->data = malloc(capacity);
    if (buffer->data == NULL) {
        return -1;
    }

    buffer->capacity = capacity;
    atomic_init(&buffer->head, 0);
    atomic_init(&buffer->tail, 0);
    atomic_init(&buffer->dropped, 0);
    return 0;
}

void sl_ring_buffer_destroy(SlRingBuffer *buffer) {
    if (buffer == NULL) {
        return;
    }

    free(buffer->data);
    buffer->data = NULL;
    buffer->capacity = 0;
}

size_t sl_ring_buffer_size(const SlRingBuffer *buffer) {
    const size_t head = atomic_load_explicit(&buffer->head, memory_order_acquire);
    const size_t tail = atomic_load_explicit(&buffer->tail, memory_order_acquire);
    return head >= tail ? head - tail : buffer->capacity - tail + head;
}

size_t sl_ring_buffer_write(SlRingBuffer *buffer, const uint8_t *data, size_t length) {
    size_t head = atomic_load_explicit(&buffer->head, memory_order_relaxed);
    const size_t tail = atomic_load_explicit(&buffer->tail, memory_order_acquire);
    const size_t used = head >= tail ? head - tail : buffer->capacity - tail + head;
    const size_t available = buffer->capacity - used - 1;
    const size_t accepted = length < available ? length : available;

    for (size_t i = 0; i < accepted; ++i) {
        buffer->data[head] = data[i];
        head = (head + 1) % buffer->capacity;
    }

    atomic_store_explicit(&buffer->head, head, memory_order_release);
    if (accepted < length) {
        atomic_fetch_add_explicit(&buffer->dropped, length - accepted, memory_order_relaxed);
    }
    return accepted;
}

size_t sl_ring_buffer_read(SlRingBuffer *buffer, uint8_t *output, size_t length) {
    const size_t head = atomic_load_explicit(&buffer->head, memory_order_acquire);
    size_t tail = atomic_load_explicit(&buffer->tail, memory_order_relaxed);
    const size_t used = head >= tail ? head - tail : buffer->capacity - tail + head;
    const size_t count = length < used ? length : used;

    for (size_t i = 0; i < count; ++i) {
        output[i] = buffer->data[tail];
        tail = (tail + 1) % buffer->capacity;
    }

    atomic_store_explicit(&buffer->tail, tail, memory_order_release);
    return count;
}

size_t sl_ring_buffer_dropped(const SlRingBuffer *buffer) {
    return atomic_load_explicit(&buffer->dropped, memory_order_relaxed);
}
