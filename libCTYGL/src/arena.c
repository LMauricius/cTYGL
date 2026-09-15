/* arena.c - the arena holding the parsed tree and the stacks used to build it. */

#include "internal.h"

/* Block header, the payload follows it directly. */
struct CTYGLArenaBlock {
    CTYGLArenaBlock *next;
    size_t size; /* whole block, header included, as it must be freed */
};

/* ------------------------------------------------------------- utilities */

/* Rounds a pointer up to an alignment boundary. */
static char *align_up(char *pointer, size_t align)
{
    uintptr_t value = (uintptr_t)pointer;
    uintptr_t mask = (uintptr_t)align - 1;
    return (char *)((value + mask) & ~mask);
}

/* Adds a block big enough for size bytes at the given alignment. 0 on failure. */
static int arena_add_block(CTYGLArena *arena, size_t size, size_t align)
{
    size_t needed = sizeof(CTYGLArenaBlock) + align + size;
    size_t block_size = arena->next_size;
    CTYGLArenaBlock *block;

    if (block_size < needed)
        block_size = needed;

    block = (CTYGLArenaBlock *)arena->allocator.alloc(arena->allocator.user_data, block_size);
    if (!block)
        return 0;

    block->next = arena->head;
    block->size = block_size;
    arena->head = block;
    arena->cursor = (char *)(block + 1);
    arena->limit = (char *)block + block_size;
    arena->total += block_size;

    /* The next block is twice as large, up to the cap: a big document ends up
       in a handful of allocations, a small one never grabs more than it needs. */
    arena->next_size = block_size < CTYGL_ARENA_MAX_BLOCK ? block_size * 2 : CTYGL_ARENA_MAX_BLOCK;
    return 1;
}

/* --------------------------------------------------------------- arena */

void ctygl_arena_init(CTYGLArena *arena, const CTYGLAllocator *allocator)
{
    memset(arena, 0, sizeof(*arena));
    arena->allocator = *allocator;
    arena->next_size = CTYGL_ARENA_MIN_BLOCK;
}

void *ctygl_arena_alloc(CTYGLArena *arena, size_t size, size_t align)
{
    char *result = align_up(arena->cursor, align);

    if (result > arena->limit || (size_t)(arena->limit - result) < size) {
        if (!arena_add_block(arena, size, align))
            return NULL;
        result = align_up(arena->cursor, align);
    }

    arena->cursor = result + size;
    return result;
}

void *ctygl_arena_copy(CTYGLArena *arena, const void *data, size_t size, size_t align)
{
    void *result = ctygl_arena_alloc(arena, size, align);

    if (result && size)
        memcpy(result, data, size);
    return result;
}

void *ctygl_arena_reserve(CTYGLArena *arena, size_t max, size_t align)
{
    char *result = align_up(arena->cursor, align);

    if (result > arena->limit || (size_t)(arena->limit - result) < max) {
        if (!arena_add_block(arena, max, align))
            return NULL;
        result = align_up(arena->cursor, align);
    }

    /* The cursor stays put: the range is taken by ctygl_arena_commit(). */
    return result;
}

void ctygl_arena_commit(CTYGLArena *arena, void *range, size_t used)
{
    arena->cursor = (char *)range + used;
}

void ctygl_arena_release(CTYGLArena *arena)
{
    CTYGLArenaBlock *block = arena->head;
    CTYGLAllocator allocator = arena->allocator;

    while (block) {
        CTYGLArenaBlock *next = block->next;

        allocator.free(allocator.user_data, block, block->size);
        block = next;
    }

    memset(arena, 0, sizeof(*arena));
}

/* --------------------------------------------------------------- stacks */

void ctygl_stack_init(CTYGLStack *stack, size_t element_size)
{
    memset(stack, 0, sizeof(*stack));
    stack->element_size = element_size;
}

int ctygl_stack_grow(CTYGLStack *stack, const CTYGLAllocator *allocator, size_t extra)
{
    size_t capacity = stack->capacity ? stack->capacity : 32;
    char *data;

    if (stack->capacity - stack->count >= extra)
        return 1;

    while (capacity - stack->count < extra)
        capacity *= 2;

    data = (char *)allocator->alloc(allocator->user_data, capacity * stack->element_size);
    if (!data)
        return 0;

    if (stack->data)
        memcpy(data, stack->data, stack->count * stack->element_size);
    if (stack->data)
        allocator->free(allocator->user_data, stack->data,
                        stack->capacity * stack->element_size);

    stack->data = data;
    stack->capacity = capacity;
    return 1;
}

void ctygl_stack_release(CTYGLStack *stack, const CTYGLAllocator *allocator)
{
    if (stack->data)
        allocator->free(allocator->user_data, stack->data,
                        stack->capacity * stack->element_size);

    stack->data = NULL;
    stack->count = 0;
    stack->capacity = 0;
}
