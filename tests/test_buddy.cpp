// Unit tests for the buddy allocator. Build and run with `make test`.

#include "buddy.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

static int failures = 0;

#define CHECK(cond)                                                              \
    do                                                                           \
    {                                                                            \
        if (!(cond))                                                             \
        {                                                                        \
            std::printf("    FAILED: %s (line %d)\n", #cond, __LINE__);          \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

static const long long KiB = 1024, MiB = 1024 * KiB;
static const int HEADER = 32; // sizeof(Node) on 64-bit platforms

// A 64-byte aligned arena that frees itself.
struct Arena
{
    explicit Arena(long long size) : raw(static_cast<size_t>(size) + 64), base(nullptr)
    {
        uintptr_t p = reinterpret_cast<uintptr_t>(raw.data());
        base = reinterpret_cast<unsigned char *>((p + 63) & ~static_cast<uintptr_t>(63));
    }
    std::vector<unsigned char> raw;
    unsigned char *base;
};

static void testRejectsTinyArena()
{
    Arena arena(1 * KiB);
    CHECK(!buddyInit(arena.base, 32));
    CHECK(buddyMalloc(1) == nullptr);
}

static void testBasicAllocateAndFree()
{
    Arena arena(1 * MiB);
    CHECK(buddyInit(arena.base, 1 * MiB));
    unsigned char *p = static_cast<unsigned char *>(buddyMalloc(100));
    CHECK(p != nullptr);
    CHECK(p >= arena.base && p + 100 <= arena.base + 1 * MiB);
    CHECK(reinterpret_cast<uintptr_t>(p) % 16 == 0);
    for (int i = 0; i < 100; ++i)
        p[i] = static_cast<unsigned char>(i);
    CHECK(buddyFree(p) == 1);
}

static void testInvalidRequests()
{
    Arena arena(1 * MiB);
    CHECK(buddyInit(arena.base, 1 * MiB));
    CHECK(buddyMalloc(0) == nullptr);
    CHECK(buddyMalloc(-5) == nullptr);
    CHECK(buddyMalloc(static_cast<int>(2 * MiB)) == nullptr);
    CHECK(buddyMalloc(static_cast<int>(1 * MiB)) == nullptr); // no room for the header
}

static void testInvalidFrees()
{
    Arena arena(1 * MiB);
    CHECK(buddyInit(arena.base, 1 * MiB));
    int outside = 0;
    CHECK(buddyFree(nullptr) == 0);
    CHECK(buddyFree(&outside) == 0);
    void *p = buddyMalloc(64);
    CHECK(buddyFree(p) == 1);
    CHECK(buddyFree(p) == 0); // double free is detected
}

static void testSmallestBlockIsSixtyFourBytes()
{
    Arena arena(1 * MiB);
    CHECK(buddyInit(arena.base, 1 * MiB));
    unsigned char *a = static_cast<unsigned char *>(buddyMalloc(1));
    unsigned char *b = static_cast<unsigned char *>(buddyMalloc(1));
    CHECK(a != nullptr && b != nullptr);
    CHECK(b - a == 64); // the two halves of the smallest split are buddies
}

static void testPowerOfTwoRounding()
{
    Arena arena(8 * KiB);
    CHECK(buddyInit(arena.base, 8 * KiB));
    // Exactly 4 KiB including the header: two of them fit.
    CHECK(buddyMalloc(4096 - HEADER) != nullptr);
    CHECK(buddyMalloc(4096 - HEADER) != nullptr);
    CHECK(buddyMalloc(1) == nullptr);

    // One byte more rounds up to 8 KiB and takes the whole arena.
    CHECK(buddyInit(arena.base, 8 * KiB));
    CHECK(buddyMalloc(4096 - HEADER + 1) != nullptr);
    CHECK(buddyMalloc(1) == nullptr);
}

static void testFreeingEverythingRestoresTheWholeArena()
{
    Arena arena(1 * MiB);
    CHECK(buddyInit(arena.base, 1 * MiB));
    std::mt19937 rng(7);
    std::uniform_int_distribution<int> size(1, 6000);
    std::vector<void *> blocks;
    for (void *p; blocks.size() < 300 && (p = buddyMalloc(size(rng))) != nullptr;)
        blocks.push_back(p);
    CHECK(blocks.size() > 50);
    CHECK(buddyMalloc(static_cast<int>(1 * MiB - HEADER)) == nullptr);

    std::shuffle(blocks.begin(), blocks.end(), rng);
    for (void *p : blocks)
        CHECK(buddyFree(p) == 1);
    // Every buddy pair merged back, so the full arena is one block again.
    CHECK(buddyMalloc(static_cast<int>(1 * MiB - HEADER)) != nullptr);
}

static void testNonPowerOfTwoArena()
{
    // 3 MiB is managed as a 2 MiB block followed by a 1 MiB block.
    Arena arena(3 * MiB);
    CHECK(buddyInit(arena.base, 3 * MiB));
    for (int round = 0; round < 2; ++round)
    {
        void *big = buddyMalloc(static_cast<int>(2 * MiB - HEADER));
        void *small = buddyMalloc(static_cast<int>(1 * MiB - HEADER));
        CHECK(big != nullptr && small != nullptr);
        CHECK(buddyMalloc(1) == nullptr);
        CHECK(buddyFree(small) == 1);
        CHECK(buddyFree(big) == 1);
    }
    // The two top-level blocks are not buddies and must never merge.
    CHECK(buddyMalloc(static_cast<int>(3 * MiB - HEADER)) == nullptr);
}

static void testReinitResetsState()
{
    Arena arena(256 * KiB);
    CHECK(buddyInit(arena.base, 256 * KiB));
    CHECK(buddyMalloc(100 * 1024) != nullptr);
    CHECK(buddyInit(arena.base, 256 * KiB));
    CHECK(buddyMalloc(static_cast<int>(256 * KiB - HEADER)) != nullptr);
}

static void testNoOverlapUnderRandomLoad()
{
    const int slots = 512;
    Arena arena(8 * MiB);
    CHECK(buddyInit(arena.base, 8 * MiB));
    std::mt19937 rng(42);
    std::uniform_int_distribution<int> pick(0, slots - 1), size(1, 8192);
    std::vector<unsigned char *> ptr(slots, nullptr);
    std::vector<int> len(slots, 0);
    int corrupted = 0;

    auto verify = [&](int k) {
        const unsigned char tag = static_cast<unsigned char>(k * 31 + len[k]);
        for (int i = 0; i < len[k]; ++i)
            if (ptr[k][i] != tag)
                return false;
        return true;
    };

    for (int step = 0; step < 50000; ++step)
    {
        const int k = pick(rng);
        if (ptr[k])
        {
            if (!verify(k))
                ++corrupted;
            CHECK(buddyFree(ptr[k]) == 1);
            ptr[k] = nullptr;
        }
        len[k] = size(rng);
        ptr[k] = static_cast<unsigned char *>(buddyMalloc(len[k]));
        if (ptr[k])
            std::fill(ptr[k], ptr[k] + len[k], static_cast<unsigned char>(k * 31 + len[k]));
    }
    for (int k = 0; k < slots; ++k)
        if (ptr[k] && !verify(k))
            ++corrupted;
    CHECK(corrupted == 0);
}

int main()
{
    struct Test
    {
        const char *name;
        void (*run)();
    } tests[] = {
        {"rejects an arena smaller than one block", testRejectsTinyArena},
        {"allocates aligned memory and frees it", testBasicAllocateAndFree},
        {"rejects zero, negative and oversized requests", testInvalidRequests},
        {"ignores NULL, foreign and double frees", testInvalidFrees},
        {"smallest block is 64 bytes", testSmallestBlockIsSixtyFourBytes},
        {"rounds requests up to a power of two", testPowerOfTwoRounding},
        {"freeing everything restores the whole arena", testFreeingEverythingRestoresTheWholeArena},
        {"handles arenas that are not a power of two", testNonPowerOfTwoArena},
        {"re-initialising resets the allocator", testReinitResetsState},
        {"live blocks never overlap under random load", testNoOverlapUnderRandomLoad},
    };

    for (const Test &t : tests)
    {
        const int before = failures;
        t.run();
        std::printf("  [%s] %s\n", failures == before ? "PASS" : "FAIL", t.name);
    }
    std::printf("\n%s\n", failures == 0 ? "All tests passed" : "Some tests failed");
    return failures == 0 ? 0 : 1;
}
