/*
 * internal.h - shared internals of libCTYGL.
 *
 * Memory plan of a parse:
 *   - one block holds the source bytes (owned only when we read the file)
 *   - one arena holds the final tree, filled bottom up as nested values close
 *   - three growable stacks hold the values, tuples and fields of the
 *     containers that are still open; a container copies its run off the stack
 *     into the arena when it closes, so the final tree is contiguous and in
 *     file order
 */

#ifndef CTYGL_INTERNAL_H
#define CTYGL_INTERNAL_H

#include "CTYGL/ctygl.h"

#include <string.h>

#define CTYGL_ARENA_MIN_BLOCK 16384
#define CTYGL_ARENA_MAX_BLOCK (1024 * 1024)
#define CTYGL_DICT_INDEX_THRESHOLD 12 /* fields, below this a scan beats a table */
#define CTYGL_ALIGN 8                 /* every node type is at most 8 aligned */
#define CTYGL_INDEX_EMPTY 0xFFFFFFFFu /* free slot of a dictionary index */

/* ======================================================================
 * Arena
 * ====================================================================== */

typedef struct CTYGLArenaBlock CTYGLArenaBlock;

/** Bump allocator over a chain of allocator blocks, freed only as a whole. */
typedef struct CTYGLArena {
    CTYGLArenaBlock *head;
    char *cursor;
    char *limit;
    size_t next_size; /* size of the next block, doubling up to the maximum */
    size_t total;     /* bytes taken from the allocator */
    CTYGLAllocator allocator;
} CTYGLArena;

void ctygl_arena_init(CTYGLArena *arena, const CTYGLAllocator *allocator);

/** Reserves @p size bytes aligned to @p align. NULL when the allocator fails. */
void *ctygl_arena_alloc(CTYGLArena *arena, size_t size, size_t align);

/** Copies a byte range into the arena. */
void *ctygl_arena_copy(CTYGLArena *arena, const void *data, size_t size, size_t align);

/**
 * Reserves room for at most @p max bytes without taking them.
 * The range stays valid only until the next arena call, so the caller must
 * fill it and hand the used size to ctygl_arena_commit() before allocating
 * anything else. Used where the final size is known only after decoding.
 */
void *ctygl_arena_reserve(CTYGLArena *arena, size_t max, size_t align);

/** Takes @p used bytes of the range returned by ctygl_arena_reserve(). */
void ctygl_arena_commit(CTYGLArena *arena, void *range, size_t used);

void ctygl_arena_release(CTYGLArena *arena);

/* ======================================================================
 * Stacks
 * ====================================================================== */

/** Growable array of fixed size elements, doubling on growth. */
typedef struct CTYGLStack {
    char *data;
    size_t count;
    size_t capacity; /* in elements */
    size_t element_size;
} CTYGLStack;

void ctygl_stack_init(CTYGLStack *stack, size_t element_size);

/** Makes room for @p extra more elements. 0 on failure. */
int ctygl_stack_grow(CTYGLStack *stack, const CTYGLAllocator *allocator, size_t extra);

void ctygl_stack_release(CTYGLStack *stack, const CTYGLAllocator *allocator);

static inline void *ctygl_stack_at(const CTYGLStack *stack, size_t index)
{
    return stack->data + index * stack->element_size;
}

static inline int ctygl_stack_push(CTYGLStack *stack, const CTYGLAllocator *allocator,
                                   const void *element)
{
    if (stack->count == stack->capacity && !ctygl_stack_grow(stack, allocator, 1))
        return 0;
    memcpy(stack->data + stack->count * stack->element_size, element, stack->element_size);
    stack->count++;
    return 1;
}

/* ======================================================================
 * Parser state
 * ====================================================================== */

/** A field while its dictionary is still open, carrying its place in the file. */
typedef struct CTYGLBuildField {
    CTYGLField field;
    const char *position; /* where its name starts, for duplicate key errors */
} CTYGLBuildField;

typedef struct CTYGLParser {
    const char *begin;
    const char *cursor;
    const char *end;
    const char *line_begin; /* first byte of the current line, for columns */
    uint32_t line;

    CTYGLArena arena;
    CTYGLAllocator allocator;

    CTYGLStack values; /* CTYGLValue, tuples under construction */
    CTYGLStack tuples; /* CTYGLTuple, list items */
    CTYGLStack fields; /* CTYGLBuildField, dictionaries under construction */

    CTYGLError error;
} CTYGLParser;

/** Records an error at @p position and returns 0, for `return ctygl_fail(...)`. */
int ctygl_fail(CTYGLParser *parser, CTYGLStatus status, const char *position,
               const char *message);

/** Records an allocation failure and returns 0. */
int ctygl_fail_memory(CTYGLParser *parser);

/** Parses the whole source as the body of the root dictionary. 0 on failure. */
int ctygl_parse_root(CTYGLParser *parser, CTYGLDict *root);

/** Accounts for a newline that the cursor has just moved past. */
static inline void ctygl_count_line(CTYGLParser *parser)
{
    parser->line++;
    parser->line_begin = parser->cursor;
}

/* ======================================================================
 * Characters
 * ====================================================================== */

/**
 * True for the characters that may not appear unescaped inside simple strings,
 * identifier bodies aside. '(' ends the value where a comment starts.
 */
static inline int ctygl_is_special(char c)
{
    switch (c) {
    case '(': case ')': case '[': case ']': case '{': case '}':
    case '"': case '\'': case ' ': case '\t': case '\n': case '\r': case '\\':
        return 1;
    default:
        return 0;
    }
}

/** True where a simple string or a number suffix may begin. */
static inline int ctygl_starts_text(char c) { return !ctygl_is_special(c) || c == '\\'; }

static inline int ctygl_is_blank(char c) { return c == ' ' || c == '\t'; }

static inline int ctygl_is_newline(char c) { return c == '\n' || c == '\r'; }

static inline int ctygl_is_digit(char c) { return c >= '0' && c <= '9'; }

/* ======================================================================
 * Text scanners, each leaves the cursor right after what it consumed
 * ====================================================================== */

/** Writes a code point as UTF-8, returns the number of bytes (up to 4). */
size_t ctygl_utf8_encode(uint32_t code_point, char *out);

/**
 * Decodes the escape sequence at @p cursor (pointing at the backslash) and
 * appends its bytes to @p out, advancing both. The sequence may not reach past
 * @p end, which is the end of the text it belongs to. 0 on failure.
 */
int ctygl_escape_decode(CTYGLParser *parser, const char **cursor, const char *end,
                        char **out);

/**
 * Skips the comment opening at the cursor, nested parentheses included, and
 * keeps the line counters in step. 0 on a malformed comment.
 */
int ctygl_skip_comment(CTYGLParser *parser);

/**
 * Field identifier up to its ':', which is consumed. Comments count as blanks;
 * outer blanks are trimmed and inner runs collapsed into one space.
 */
int ctygl_scan_identifier(CTYGLParser *parser, CTYGLString *out);

/** Simple (unquoted) string, also used for number suffixes. */
int ctygl_scan_simple(CTYGLParser *parser, CTYGLString *out);

/** Normal string, the cursor starts at the opening quote. */
int ctygl_scan_quoted(CTYGLParser *parser, CTYGLString *out);

/**
 * Raw string, the cursor starts at the opening quote that ends its line.
 * @p indent is the whitespace run opening that line and @p quote_column the
 * number of characters between that run and the quote.
 */
int ctygl_scan_raw(CTYGLParser *parser, CTYGLString indent, size_t quote_column,
                   CTYGLString *out);

/** Number with optional sign, base prefix, exponent and unit suffix. */
int ctygl_scan_number(CTYGLParser *parser, CTYGLNumber *out);

/* ======================================================================
 * Dictionaries
 * ====================================================================== */

uint64_t ctygl_hash_bytes(const char *data, size_t size);

/**
 * Turns the run of fields pushed at @p first and above into a finished
 * dictionary: duplicate keys are merged, the surviving fields are copied into
 * the arena in file order and the lookup index is built. The caller pops the
 * run afterwards. 0 on failure.
 */
int ctygl_dict_build(CTYGLParser *parser, size_t first, CTYGLDict *out);

/* ======================================================================
 * Input
 * ====================================================================== */

/**
 * Reads a whole file into one allocator block. The block may be larger than the
 * contents, so its size is reported separately for the free. 0 on failure.
 */
int ctygl_read_file(const char *path, const CTYGLAllocator *allocator, char **out_data,
                    size_t *out_size, size_t *out_block, CTYGLError *error);

#endif /* CTYGL_INTERNAL_H */
