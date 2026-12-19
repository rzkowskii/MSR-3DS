#ifndef MSR_DIAG_QUEUE_H
#define MSR_DIAG_QUEUE_H

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* Single race, protected by the diagnostic lock. Reserve an entire line before
 * publishing any of it. A slow SD write never blocks a producer holding the lock. */
#define DIAG_QUEUE_BYTES (32u * 1024u)

typedef struct {
    char data[DIAG_QUEUE_BYTES];
    size_t head, used;
} DiagQueue;

static inline bool diagQueuePush(DiagQueue *q, const char *line)
{
    const size_t length = strlen(line);
    if (length >= DIAG_QUEUE_BYTES - q->used) return false;  /* also reserve the newline */
    const size_t tail = (q->head + q->used) % DIAG_QUEUE_BYTES;
    const size_t space = DIAG_QUEUE_BYTES - tail;
    const size_t first = length < space ? length : space;
    memcpy(q->data + tail, line, first);
    if (first < length) memcpy(q->data, line + first, length - first);
    q->data[(tail + length) % DIAG_QUEUE_BYTES] = '\n';
    q->used += length + 1;
    return true;
}

/* Copy a contiguous batch before releasing the lock. The producer can reuse
 * the space immediately, including while fwrite is waiting on the filesystem. */
static inline size_t diagQueueTake(DiagQueue *q, char *out, size_t capacity)
{
    size_t count = DIAG_QUEUE_BYTES - q->head;
    if (count > q->used) count = q->used;
    if (count > capacity) count = capacity;
    if (count) {
        memcpy(out, q->data + q->head, count);
        q->head = (q->head + count) % DIAG_QUEUE_BYTES;
        q->used -= count;
    }
    return count;
}

#endif
