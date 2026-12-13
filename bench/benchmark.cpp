// Benchmark: the buddy allocator against the C library's malloc/free.
//
// Both allocators replay the same deterministic workload: a table of pointer
// slots where each round picks a slot, frees whatever lives there (after
// checking its first and last byte), and allocates a new block of random size.
// The benchmark then binary-searches for the smallest arena in which the buddy
// allocator completes the workload without a single failed allocation.
//
// Usage: ./benchmark [rounds] [slots]

#include "buddy.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace
{

const long long PAGE = 4096;

struct Rng // xorshift32: tiny, fast and identical on every platform
{
    explicit Rng(uint32_t seed) : state(seed) {}
    uint32_t next()
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
    uint32_t state;
};

// Mostly small objects, some medium ones, and a few large buffers.
int randomSize(Rng &rng)
{
    const uint32_t bucket = rng.next() % 100;
    if (bucket < 70)
        return 8 + static_cast<int>(rng.next() % 249);    // 8 B .. 256 B
    if (bucket < 95)
        return 257 + static_cast<int>(rng.next() % 3840); // 257 B .. 4 KiB
    return 4097 + static_cast<int>(rng.next() % 61440);   // 4 KiB .. 64 KiB
}

struct Result
{
    double milliseconds = 0;
    long long failures = 0;
    long long corrupted = 0;
    long long peakLiveBytes = 0;
};

template <typename Alloc, typename Free>
Result replay(int rounds, int slots, Alloc alloc, Free release)
{
    Rng rng(0x9E3779B9u);
    std::vector<unsigned char *> ptr(static_cast<size_t>(slots), nullptr);
    std::vector<int> size(static_cast<size_t>(slots), 0);
    Result result;
    long long live = 0;

    const auto start = std::chrono::steady_clock::now();
    for (int round = 0; round < rounds; ++round)
    {
        const int k = static_cast<int>(rng.next() % static_cast<uint32_t>(slots));
        const unsigned char tag = static_cast<unsigned char>(k);
        if (ptr[k])
        {
            if (ptr[k][0] != tag || ptr[k][size[k] - 1] != tag)
                ++result.corrupted;
            release(ptr[k]);
            live -= size[k];
            ptr[k] = nullptr;
        }
        size[k] = randomSize(rng);
        ptr[k] = static_cast<unsigned char *>(alloc(size[k]));
        if (ptr[k] == nullptr)
        {
            ++result.failures;
            continue;
        }
        ptr[k][0] = tag;
        ptr[k][size[k] - 1] = tag;
        live += size[k];
        if (live > result.peakLiveBytes)
            result.peakLiveBytes = live;
    }
    for (int k = 0; k < slots; ++k)
        if (ptr[k])
            release(ptr[k]);
    const auto stop = std::chrono::steady_clock::now();
    result.milliseconds = std::chrono::duration<double, std::milli>(stop - start).count();
    return result;
}

Result runMalloc(int rounds, int slots)
{
    return replay(rounds, slots, [](int n) { return std::malloc(static_cast<size_t>(n)); },
                  [](void *p) { std::free(p); });
}

Result runBuddy(int rounds, int slots, std::vector<unsigned char> &arena, long long arenaBytes)
{
    if (!buddyInit(arena.data(), arenaBytes))
    {
        Result r;
        r.failures = rounds;
        return r;
    }
    return replay(rounds, slots, [](int n) { return buddyMalloc(n); }, [](void *p) { buddyFree(p); });
}

void printRow(const char *name, const Result &r, int rounds)
{
    std::printf("  %-26s %10.1f %10.1f %10lld %10lld\n", name, r.milliseconds,
                r.milliseconds * 1e6 / rounds, r.failures, r.corrupted);
}

double mib(long long bytes) { return static_cast<double>(bytes) / (1024.0 * 1024.0); }

} // namespace

int main(int argc, char *argv[])
{
    const int rounds = argc > 1 ? std::atoi(argv[1]) : 1000000;
    const int slots = argc > 2 ? std::atoi(argv[2]) : 1000;
    if (rounds <= 0 || slots <= 0)
    {
        std::fprintf(stderr, "usage: %s [rounds] [slots]\n", argv[0]);
        return 1;
    }

    std::printf("Workload: %d rounds over %d pointer slots, sizes 8 B .. 64 KiB\n\n", rounds, slots);
    std::printf("  %-26s %10s %10s %10s %10s\n", "allocator", "total ms", "ns/round", "failed", "corrupted");

    const Result baseline = runMalloc(rounds, slots);
    printRow("malloc / free", baseline, rounds);

    long long arenaBytes = 64 * 1024 * 1024;
    std::vector<unsigned char> arena;
    for (;;)
    {
        arena.assign(static_cast<size_t>(arenaBytes), 0);
        if (runBuddy(rounds, slots, arena, arenaBytes).failures == 0)
            break;
        arenaBytes *= 2;
    }
    const Result buddy = runBuddy(rounds, slots, arena, arenaBytes);
    char label[64];
    std::snprintf(label, sizeof(label), "buddy (%.0f MiB arena)", mib(arenaBytes));
    printRow(label, buddy, rounds);

    // Smallest arena (in 4 KiB pages) that completes the workload with no failures.
    long long lo = (baseline.peakLiveBytes + PAGE - 1) / PAGE, hi = arenaBytes / PAGE;
    while (lo < hi)
    {
        const long long mid = lo + (hi - lo) / 2;
        if (runBuddy(rounds, slots, arena, mid * PAGE).failures == 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    std::printf("\nPeak live data requested:  %8.2f MiB\n", mib(baseline.peakLiveBytes));
    std::printf("Smallest arena that works: %8.2f MiB (%lld pages of 4 KiB), %.2fx the peak\n",
                mib(lo * PAGE), lo, static_cast<double>(lo * PAGE) / baseline.peakLiveBytes);
    return (baseline.corrupted || buddy.corrupted) ? 1 : 0;
}
