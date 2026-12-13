//////////////////////////////////////////////////////////////////////////////////
//
//   Buddy-system memory allocator
//
//   Manages a caller-supplied arena as power-of-two blocks. Each block starts
//   with a Node header; free blocks are kept in one address-ordered,
//   doubly linked list. Allocation picks the best-fitting free block and splits
//   it in half until it is the smallest power of two that fits; freeing merges
//   a block with its buddy (offset XOR size) for as long as the buddy is free.
//
//////////////////////////////////////////////////////////////////////////////////

#include "buddy.h"

#include <cstddef>

typedef unsigned char byte;

// Header stored at the start of every block.
struct Node
{
    long long int size; // usable bytes after the header
    int alloc;          // 1 if allocated, 0 if free
    Node *next;         // free-list links (only meaningful while free)
    Node *previous;
};

/////////////////////////////////////////////////////////////////////////////////

static Node *freeList = NULL;
static bool buddyInitialised = false;
static long long int managedMemorySize = 0;
static byte *arenaStart = NULL;
static long long int arenaSize = 0;

static const long long int MIN_BLOCK_SIZE = 64;

static long long int blockSize(const Node *node)
{
    return node->size + (long long int)sizeof(Node);
}

static long long int nextPowerOfTwo(long long int value)
{
    long long int power = 1;
    while (power < value)
    {
        power <<= 1;
    }
    return power;
}

static void detach(Node *node)
{
    if (node == NULL)
    {
        return;
    }

    if (node->previous != NULL)
    {
        node->previous->next = node->next;
    }
    else if (freeList == node)
    {
        freeList = node->next;
    }

    if (node->next != NULL)
    {
        node->next->previous = node->previous;
    }

    node->next = NULL;
    node->previous = NULL;
}

static void insertSorted(Node *node)
{
    node->alloc = 0;
    node->next = NULL;
    node->previous = NULL;

    if (freeList == NULL)
    {
        freeList = node;
        return;
    }

    Node *current = freeList;
    Node *previous = NULL;

    while (current != NULL && current < node)
    {
        previous = current;
        current = current->next;
    }

    node->previous = previous;
    node->next = current;

    if (previous != NULL)
    {
        previous->next = node;
    }
    else
    {
        freeList = node;
    }

    if (current != NULL)
    {
        current->previous = node;
    }
}

static Node *findFreeBlock(long long int requestedBlockSize)
{
    Node *current = freeList;
    Node *best = NULL;

    while (current != NULL)
    {
        if (blockSize(current) >= requestedBlockSize &&
            (best == NULL || blockSize(current) < blockSize(best)))
        {
            best = current;
        }
        current = current->next;
    }

    return best;
}

static Node *findFreeBlockAt(byte *address, long long int requiredBlockSize)
{
    Node *current = freeList;

    while (current != NULL)
    {
        if ((byte *)current == address && blockSize(current) == requiredBlockSize)
        {
            return current;
        }
        current = current->next;
    }

    return NULL;
}

static void initialiseBuddySystem()
{
    if (buddyInitialised || arenaStart == NULL || arenaSize <= 0)
    {
        return;
    }

    managedMemorySize = arenaSize;
    if (managedMemorySize < MIN_BLOCK_SIZE)
    {
        managedMemorySize = 0;
        return;
    }

    freeList = NULL;
    long long int offset = 0;
    long long int remaining = managedMemorySize;

    while (remaining >= MIN_BLOCK_SIZE)
    {
        long long int chunkSize = 1;
        while ((chunkSize << 1) > 0 && (chunkSize << 1) <= remaining)
        {
            chunkSize <<= 1;
        }

        Node *block = (Node *)(arenaStart + offset);
        block->size = chunkSize - (long long int)sizeof(Node);
        block->alloc = 0;
        block->next = NULL;
        block->previous = NULL;
        insertSorted(block);

        offset += chunkSize;
        remaining -= chunkSize;
    }

    buddyInitialised = true;
}

bool buddyInit(void *memory, long long int size)
{
    arenaStart = (byte *)memory;
    arenaSize = size;
    freeList = NULL;
    managedMemorySize = 0;
    buddyInitialised = false;

    initialiseBuddySystem();
    return buddyInitialised;
}

void *buddyMalloc(int request_memory)
{
    if (request_memory <= 0)
    {
        return NULL;
    }

    initialiseBuddySystem();
    if (!buddyInitialised)
    {
        return NULL;
    }

    long long int requestedBlockSize =
        nextPowerOfTwo((long long int)request_memory + (long long int)sizeof(Node));

    if (requestedBlockSize < MIN_BLOCK_SIZE)
    {
        requestedBlockSize = MIN_BLOCK_SIZE;
    }

    if (requestedBlockSize > managedMemorySize)
    {
        return NULL;
    }

    Node *block = findFreeBlock(requestedBlockSize);
    if (block == NULL)
    {
        return NULL;
    }

    detach(block);

    while (blockSize(block) / 2 >= requestedBlockSize &&
           blockSize(block) / 2 >= MIN_BLOCK_SIZE)
    {
        long long int halfBlockSize = blockSize(block) / 2;
        Node *rightBuddy = (Node *)((byte *)block + halfBlockSize);

        block->size = halfBlockSize - (long long int)sizeof(Node);
        block->alloc = 0;
        block->next = NULL;
        block->previous = NULL;

        rightBuddy->size = halfBlockSize - (long long int)sizeof(Node);
        rightBuddy->alloc = 0;
        rightBuddy->next = NULL;
        rightBuddy->previous = NULL;

        insertSorted(rightBuddy);
    }

    block->alloc = 1;
    block->next = NULL;
    block->previous = NULL;

    return (void *)((byte *)block + sizeof(Node));
}

int buddyFree(void *p)
{
    if (p == NULL)
    {
        return 0;
    }

    initialiseBuddySystem();
    if (!buddyInitialised)
    {
        return 0;
    }

    byte *memoryStart = arenaStart;
    byte *memoryEnd = memoryStart + managedMemorySize;
    byte *blockAddress = (byte *)p - sizeof(Node);

    if (blockAddress < memoryStart || blockAddress >= memoryEnd)
    {
        return 0;
    }

    Node *block = (Node *)blockAddress;
    if (block->alloc != 1)
    {
        return 0;
    }

    block->alloc = 0;
    block->next = NULL;
    block->previous = NULL;

    while (blockSize(block) < managedMemorySize)
    {
        long long int currentBlockSize = blockSize(block);
        long long int offset = (long long int)(blockAddress - memoryStart);
        byte *buddyAddress = memoryStart + (offset ^ currentBlockSize);

        Node *buddy = findFreeBlockAt(buddyAddress, currentBlockSize);
        if (buddy == NULL || buddy->alloc != 0)
        {
            break;
        }

        detach(buddy);

        if (buddyAddress < blockAddress)
        {
            block = buddy;
            blockAddress = buddyAddress;
        }

        block->size = (currentBlockSize * 2) - (long long int)sizeof(Node);
        block->alloc = 0;
        block->next = NULL;
        block->previous = NULL;
    }

    insertSorted(block);

    return 1;
}
