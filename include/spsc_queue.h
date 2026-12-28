#pragma once

/**
 * @file spsc_queue.h
 * @brief Lock-free, allocation-free Single-Producer Single-Consumer (SPSC) ring buffer.
 *
 * Replaces FreeRTOS `QueueHandle_t` for UI -> Audio command passing so the exact same
 * wait-free queue works identically on ESP32-S3 (dual-core) and Linux (desktop / Cardputer Zero).
 */

#include <atomic>
#include <stddef.h>
#include <stdint.h>

namespace pond {

template <typename T, size_t Capacity>
class SpscQueue {
    static_assert((Capacity & (Capacity - 1)) == 0, "SpscQueue Capacity must be a power of 2");
    static_assert(Capacity >= 2, "SpscQueue Capacity must be at least 2");

public:
    /** @brief Resets indices (call only before producer/consumer threads start). */
    void clear() {
        _head.store(0, std::memory_order_relaxed);
        _tail.store(0, std::memory_order_relaxed);
    }

    /** @brief Non-blocking push from the producer thread (UI core). Returns false if full. */
    bool push(const T& item) {
        const size_t head = _head.load(std::memory_order_relaxed);
        const size_t next = (head + 1U) & MASK;
        if (next == _tail.load(std::memory_order_acquire)) {
            return false; // Full
        }
        _buf[head] = item;
        _head.store(next, std::memory_order_release);
        return true;
    }

    /** @brief Non-blocking pop from the consumer thread (Audio core/callback). Returns false if empty. */
    bool pop(T& out) {
        const size_t tail = _tail.load(std::memory_order_relaxed);
        if (tail == _head.load(std::memory_order_acquire)) {
            return false; // Empty
        }
        out = _buf[tail];
        _tail.store((tail + 1U) & MASK, std::memory_order_release);
        return true;
    }

    /** @brief Items waiting, as seen by the producer thread (the consumer may already have taken some). */
    size_t size() const {
        return (_head.load(std::memory_order_relaxed) - _tail.load(std::memory_order_acquire)) & MASK;
    }

private:
    static constexpr size_t MASK = Capacity - 1U;
    T _buf[Capacity] = {};
    std::atomic<size_t> _head{0};
    std::atomic<size_t> _tail{0};
};

} // namespace pond
