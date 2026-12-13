#ifndef BUDDY_H
#define BUDDY_H

// Buddy-system allocator over a caller-supplied arena.
//
// The allocator never asks the operating system for memory: buddyInit() hands
// it one contiguous region, and every allocation is carved out of that region.

// Prepares `size` bytes starting at `memory` for allocation and forgets any
// previous arena. `memory` should be at least 16-byte aligned. Returns false
// if the region is too small to hold a single block.
bool buddyInit(void *memory, long long int size);

// Same contract as malloc(): returns a block of at least `request_memory`
// bytes, or NULL if the request cannot be satisfied.
void *buddyMalloc(int request_memory);

// Same role as free(). Returns 1 if the block was released, and 0 for NULL,
// pointers outside the arena, or blocks that are not currently allocated.
int buddyFree(void *p);

#endif
