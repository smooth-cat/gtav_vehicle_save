#pragma once
#include <windows.h>
#include <atomic>

// 键盘事件环（主线程键盘 hook 生产 → 脚本线程消费）
struct KeyRing {
    static constexpr size_t N = 64;
    DWORD buf[N] = {};
    std::atomic<size_t> head{ 0 };
    std::atomic<size_t> tail{ 0 };

    bool push(DWORD vk) {
        size_t h = head.load(std::memory_order_relaxed);
        size_t t = tail.load(std::memory_order_acquire);
        if (h - t >= N) return false; // 满则丢弃
        buf[h % N] = vk;
        head.store(h + 1, std::memory_order_release);
        return true;
    }
    bool pop(DWORD& out) {
        size_t t = tail.load(std::memory_order_relaxed);
        size_t h = head.load(std::memory_order_acquire);
        if (t == h) return false;
        out = buf[t % N];
        tail.store(t + 1, std::memory_order_release);
        return true;
    }
};

extern KeyRing g_keys;
