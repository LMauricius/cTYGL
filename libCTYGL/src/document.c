/* document.c - the default allocator, parsing entry points and document lifetime. */

#include "internal.h"

#include <stdlib.h>

/*
 * The document lives in its own arena, so releasing the arena releases the
 * document together with the whole tree. Only the source block, when we read it
 * ourselves, is freed separately.
 */
struct CTYGLDocument {
    CTYGLArena arena;
    CTYGLAllocator allocator;
    char *source;      /* NULL when the caller owns the buffer */
    size_t source_block;
    size_t source_size;
    CTYGLDict root;
};

/* ---------------------------------------------------------- the allocator */

static void *default_alloc(void *user_data, size_t size)
{
    (void)user_data;
    return malloc(size);
}

static void default_free(void *user_data, void *pointer, size_t size)
{
    (void)user_data;
    (void)size;
    free(pointer);
}

const CTYGLAllocator *ctygl_default_allocator(void)
{
    static const CTYGLAllocator allocator = {default_alloc, default_free, NULL};

    return &allocator;
}

/* -------------------------------------------------------------- parsing */

/*
 * Runs the parser over the buffer and, when it succeeds, moves the arena into a
 * document placed in that same arena. @p owned is the source block to free with
 * the document, or NULL when the caller owns the buffer.
 */
static CTYGLDocument *parse_buffer(const char *data, size_t size, char *owned,
                                   size_t owned_block, const CTYGLAllocator *allocator,
                                   CTYGLError *error)
{
    CTYGLParser parser;
    CTYGLDocument *document = NULL;
    CTYGLDict root;
    int ok;

    memset(&parser, 0, sizeof(parser));
    parser.begin = data;
    parser.cursor = data;
    parser.end = data + size;
    parser.line_begin = data;
    parser.line = 1;
    parser.allocator = *allocator;
    parser.error.message = "";
    ctygl_arena_init(&parser.arena, allocator);
    ctygl_stack_init(&parser.values, sizeof(CTYGLValue));
    ctygl_stack_init(&parser.tuples, sizeof(CTYGLTuple));
    ctygl_stack_init(&parser.fields, sizeof(CTYGLBuildField));

    ok = ctygl_parse_root(&parser, &root);

    if (ok) {
        document = (CTYGLDocument *)ctygl_arena_alloc(&parser.arena, sizeof(CTYGLDocument),
                                                      CTYGL_ALIGN);
        if (!document)
            ok = ctygl_fail_memory(&parser);
    }

    ctygl_stack_release(&parser.values, allocator);
    ctygl_stack_release(&parser.tuples, allocator);
    ctygl_stack_release(&parser.fields, allocator);

    if (!ok) {
        if (error)
            *error = parser.error;
        ctygl_arena_release(&parser.arena);
        if (owned)
            allocator->free(allocator->user_data, owned, owned_block);
        return NULL;
    }

    /* The arena keeps working out of the copy: no block is allocated after this. */
    document->arena = parser.arena;
    document->allocator = *allocator;
    document->source = owned;
    document->source_block = owned_block;
    document->source_size = size;
    document->root = root;
    return document;
}

CTYGLDocument *ctygl_parse_memory(const void *data, size_t size,
                                  const CTYGLAllocator *allocator, CTYGLError *error)
{
    if (!allocator)
        allocator = ctygl_default_allocator();
    if (error)
        memset(error, 0, sizeof(*error));

    return parse_buffer((const char *)data, size, NULL, 0, allocator, error);
}

CTYGLDocument *ctygl_parse_file(const char *path, const CTYGLAllocator *allocator,
                                CTYGLError *error)
{
    char *data;
    size_t size;
    size_t block;

    if (!allocator)
        allocator = ctygl_default_allocator();
    if (error)
        memset(error, 0, sizeof(*error));

    if (!ctygl_read_file(path, allocator, &data, &size, &block, error))
        return NULL;

    return parse_buffer(data, size, data, block, allocator, error);
}

void ctygl_document_free(CTYGLDocument *document)
{
    CTYGLArena arena;
    CTYGLAllocator allocator;
    char *source;
    size_t source_block;

    if (!document)
        return;

    /* The document itself sits in the arena, so everything it needs is copied
       out before the blocks go away. */
    arena = document->arena;
    allocator = document->allocator;
    source = document->source;
    source_block = document->source_block;

    ctygl_arena_release(&arena);

    if (source)
        allocator.free(allocator.user_data, source, source_block);
}

const CTYGLDict *ctygl_document_root(const CTYGLDocument *document)
{
    return &document->root;
}

size_t ctygl_document_memory(const CTYGLDocument *document)
{
    return document->arena.total + document->source_block;
}

const char *ctygl_status_string(CTYGLStatus status)
{
    switch (status) {
    case CTYGL_OK: return "no error";
    case CTYGL_ERROR_IO: return "input error";
    case CTYGL_ERROR_MEMORY: return "out of memory";
    case CTYGL_ERROR_SYNTAX: return "syntax error";
    case CTYGL_ERROR_DUPLICATE_KEY: return "duplicate field name";
    case CTYGL_ERROR_ESCAPE: return "invalid escape sequence";
    case CTYGL_ERROR_NUMBER: return "invalid number";
    case CTYGL_ERROR_INDENT: return "misaligned raw string";
    }

    return "unknown error";
}
