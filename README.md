# Buddy Memory Allocator

![C++11](https://img.shields.io/badge/C%2B%2B-11-00599C?logo=cplusplus&logoColor=white)
![Dependencies](https://img.shields.io/badge/dependencies-none-brightgreen)

A buddy-system memory allocator: `malloc`/`free`-style functions that manage one contiguous arena without ever asking the operating system for more memory. The repository includes unit tests and a benchmark that compares it against the C library's allocator and finds the smallest arena a workload needs.

```cpp
#include "buddy.h"

alignas(16) static unsigned char arena[4 << 20];   // any 16-byte aligned region
buddyInit(arena, sizeof arena);

char *name = (char *)buddyMalloc(64);              // like malloc
buddyFree(name);                                   // like free
```

## How It Works

Every block is a power of two in size and starts with a 32-byte header that records its size and state.

- **Allocate.** Round the request plus the header up to the next power of two (minimum 64 bytes). Take the smallest free block that fits. While that block is at least twice the size needed, split it in half and return the right half to the free list.
- **Free.** A block's *buddy* is found by flipping one bit of its offset: `offset XOR blockSize`. If the buddy is also free and the same size, the two merge into the parent block. Merging repeats upward until a buddy is in use.
- **Any arena size.** An arena that is not a power of two (say 3 MiB) is managed as a sequence of power-of-two blocks (2 MiB + 1 MiB). Each top-level block is aligned to its own size, so buddy arithmetic never crosses into a neighbour.

```
request 100 B → 100 + 32 B header → 256 B block, carved from a 1 MiB arena

[                              1 MiB                               ]
[             512 KiB             ][          512 KiB  free        ]
[    256 KiB     ][ 256 KiB  free ]
        ⋮  keep halving
[256 B][256 B free][512 B free][1 KiB free] … [256 KiB free]
   ↑ returned to the caller

freeing it later merges every pair back into a single 1 MiB block
```

Free blocks live in one doubly linked list ordered by address. Headers are stored inside the arena itself, so the allocator needs no memory of its own.

## API

```cpp
bool  buddyInit(void *memory, long long size);  // hand over an arena; false if it is too small
void *buddyMalloc(int bytes);                   // NULL if the request cannot be satisfied
int   buddyFree(void *p);                       // 1 on success; 0 for NULL, foreign or already-free pointers
```

## Build and Test

```bash
make            # builds ./test_buddy and ./benchmark (any C++11 compiler)
make test       # unit tests
make bench      # benchmark against malloc/free
```

The unit tests cover:
- the 64-byte minimum block and power-of-two rounding;
- full coalescing: after freeing everything in random order, the whole arena is one block again;
- arenas that are not a power of two;
- re-initialisation;
- rejection of invalid requests, `NULL`, foreign pointers and double frees;
- a 50,000-operation random load that checks every live byte for overlap.

The suite also passes under AddressSanitizer and UndefinedBehaviorSanitizer.

## Benchmark

The benchmark replays the same deterministic workload with both allocators:
- Each round picks one of 1,000 pointer slots, frees whatever is there, and allocates a new block.
- Sizes are 70 % small (8–256 B), 25 % medium (up to 4 KiB) and 5 % large (up to 64 KiB).
- It checks the first and last byte of every block before freeing it.
- It then binary-searches for the smallest arena that completes the workload with zero failed allocations.

Results on an Apple M4 (Apple clang 21, `-O2`):

```text
Workload: 1000000 rounds over 1000 pointer slots, sizes 8 B .. 64 KiB

  allocator                    total ms   ns/round     failed  corrupted
  malloc / free                    59.8       59.8          0          0
  buddy (64 MiB arena)            314.7      314.7          0          0

Peak live data requested:      3.27 MiB
Smallest arena that works:     4.71 MiB (1207 pages of 4 KiB), 1.44x the peak
```

The system allocator measured 32–60 ns per round across runs; the buddy allocator was a steady ~315 ns.

**Memory.** The workload completes in an arena only 1.44× its peak live data. That overhead comes from three sources: rounding requests up to a power of two, the 32-byte headers, and fragmentation between blocks.

**Speed.** The buddy allocator is several times slower than `malloc`, and the cause is clear: free blocks are kept in a single list, so finding a best fit, locating a buddy and re-inserting a block are each linear in the number of free blocks. The standard remedy is one free list per block size (per order). With that change, allocation and freeing take O(log N) steps, and the arena layout would not change at all.

## Team

The allocator ([`src/buddy.cpp`](src/buddy.cpp)) was designed and implemented by a team of three:

- **Jiapeng Shang**
- **Yuchen Dou**
- **Zihang Huo** ([@hamhuo-hub](https://github.com/hamhuo-hub))
