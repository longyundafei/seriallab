#ifndef SERIALLAB_RING_BUFFER_H
#define SERIALLAB_RING_BUFFER_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *data;
    size_t capacity;
    atomic_size_t head;
    atomic_size_t tail;
    atomic_size_t dropped;
} SlRingBuffer;

int sl_ring_buffer_init(SlRingBuffer *buffer, size_t capacity);
void sl_ring_buffer_destroy(SlRingBuffer *buffer);
size_t sl_ring_buffer_write(SlRingBuffer *buffer, const uint8_t *data, size_t length);
size_t sl_ring_buffer_read(SlRingBuffer *buffer, uint8_t *output, size_t length);
size_t sl_ring_buffer_size(const SlRingBuffer *buffer);
size_t sl_ring_buffer_dropped(const SlRingBuffer *buffer);

#endif
