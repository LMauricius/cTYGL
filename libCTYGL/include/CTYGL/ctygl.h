/*
 * ctygl.h - public API of libCTYGL, a parser for TYGL (Tiny Generic Language).
 *
 * The whole document is parsed in a single pass into a compact, read-only tree
 * that lives in one arena owned by the document. After parsing, every access is
 * plain pointer arithmetic: no allocation, no copying, no lazy work.
 *
 * Strings are (pointer, size) spans and are NOT NUL-terminated. Spans without
 * escape sequences point directly into the source buffer, the rest are decoded
 * into the arena.
 */

#ifndef CTYGL_H
#define CTYGL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CTYGL_VERSION_MAJOR 0
#define CTYGL_VERSION_MINOR 1
#define CTYGL_VERSION_PATCH 0

/* ======================================================================
 * Allocator
 * ====================================================================== */

/**
 * Custom allocator. Both callbacks are required.
 * The parser asks for a handful of large blocks only (arena chunks, the file
 * buffer, the parse stacks), never for small per-node allocations.
 * @param size passed to free() is the size the block was allocated with.
 */
typedef struct CTYGLAllocator {
    void *(*alloc)(void *user_data, size_t size);
    void (*free)(void *user_data, void *ptr, size_t size);
    void *user_data;
} CTYGLAllocator;

/** The malloc()/free() based allocator, used when NULL is passed to a parse function. */
const CTYGLAllocator *ctygl_default_allocator(void);

/* ======================================================================
 * Values
 * ====================================================================== */

typedef enum CTYGLType {
    CTYGL_TYPE_DICT = 0,
    CTYGL_TYPE_LIST,
    CTYGL_TYPE_NUMBER,
    CTYGL_TYPE_STRING /* simple, normal and raw strings alike */
} CTYGLType;

/** Text span. Not NUL-terminated; print with CTYGL_STR_FMT/CTYGL_STR_ARG. */
typedef struct CTYGLString {
    const char *data;
    size_t size;
} CTYGLString;

#define CTYGL_STR_FMT "%.*s"
#define CTYGL_STR_ARG(s) (int)(s).size, (s).data

/**
 * A number, with its significand already scaled by base^exponent.
 * @c base is 2, 8, 10 or 16; @c exponent is the scientific notation exponent
 * as written (always decimal); @c suffix is the unit, empty when absent.
 */
typedef struct CTYGLNumber {
    double real;
    int64_t integer;    /* exact value, valid only when is_integer */
    CTYGLString suffix;
    int32_t exponent;
    uint8_t base;
    uint8_t is_integer; /* the value is integral and fits into int64_t */
} CTYGLNumber;

typedef struct CTYGLValue CTYGLValue;
typedef struct CTYGLTuple CTYGLTuple;
typedef struct CTYGLField CTYGLField;
typedef struct CTYGLDict CTYGLDict;
typedef struct CTYGLList CTYGLList;

/** Every field value and every list item is a tuple, possibly empty. */
struct CTYGLTuple {
    const CTYGLValue *values;
    uint32_t count;
};

struct CTYGLValue {
    uint8_t type; /* CTYGLType */
    union {
        CTYGLString string;
        CTYGLNumber number;
        const CTYGLDict *dict;
        const CTYGLList *list;
    } as;
};

struct CTYGLField {
    CTYGLString key;
    CTYGLTuple value;
    uint64_t hash; /* of the decoded key, kept for fast lookup */
};

/**
 * Dictionary. Fields keep their file order.
 * Lookup uses an open addressing table of field indices when the dictionary is
 * big enough to pay for it, and a scan over the cached hashes otherwise.
 */
struct CTYGLDict {
    const CTYGLField *fields;
    const uint32_t *index; /* NULL when the dictionary is scanned linearly */
    uint32_t count;
    uint32_t index_mask;   /* table size - 1 */
};

struct CTYGLList {
    const CTYGLTuple *items;
    uint32_t count;
};

/* ======================================================================
 * Errors
 * ====================================================================== */

typedef enum CTYGLStatus {
    CTYGL_OK = 0,
    CTYGL_ERROR_IO,
    CTYGL_ERROR_MEMORY,
    CTYGL_ERROR_SYNTAX,
    CTYGL_ERROR_DUPLICATE_KEY,
    CTYGL_ERROR_ESCAPE,
    CTYGL_ERROR_NUMBER,
    CTYGL_ERROR_INDENT /* misaligned raw string line */
} CTYGLStatus;

/** Failure description. @c line and @c column are 1 based, @c offset is in bytes. */
typedef struct CTYGLError {
    CTYGLStatus status;
    size_t offset;
    uint32_t line;
    uint32_t column;
    const char *message; /* static string, never NULL */
} CTYGLError;

/** Short static description of a status code. */
const char *ctygl_status_string(CTYGLStatus status);

/* ======================================================================
 * Documents
 * ====================================================================== */

typedef struct CTYGLDocument CTYGLDocument;

/**
 * Parses a file. The contents are read into one allocator block and kept as the
 * backing store of the document's string spans.
 * @param allocator NULL selects the default allocator.
 * @param error filled on failure, may be NULL.
 * @return the document, or NULL on failure.
 */
CTYGLDocument *ctygl_parse_file(const char *path, const CTYGLAllocator *allocator,
                                CTYGLError *error);

/**
 * Parses a buffer that the caller keeps alive and unchanged for the whole
 * lifetime of the document: string spans point into it.
 */
CTYGLDocument *ctygl_parse_memory(const void *data, size_t size,
                                  const CTYGLAllocator *allocator, CTYGLError *error);

/** Releases the document and everything reachable from it. NULL is allowed. */
void ctygl_document_free(CTYGLDocument *document);

/** The file level dictionary. Never NULL for a successfully parsed document. */
const CTYGLDict *ctygl_document_root(const CTYGLDocument *document);

/** Total number of bytes the document holds, for diagnostics. */
size_t ctygl_document_memory(const CTYGLDocument *document);

/* ======================================================================
 * Access
 * ====================================================================== */

/** Finds a field by key. Returns NULL when the key is absent. */
const CTYGLTuple *ctygl_dict_find(const CTYGLDict *dict, const char *key, size_t key_size);

/** Same as ctygl_dict_find() for a NUL terminated key. */
const CTYGLTuple *ctygl_dict_find_cstr(const CTYGLDict *dict, const char *key);

/**
 * Walks nested dictionaries, one key per path element, the tuple of the last
 * key is returned. A path element resolves further only when the field holds a
 * single dictionary. Returns NULL when the path does not exist.
 */
const CTYGLTuple *ctygl_dict_find_path(const CTYGLDict *dict, const char *const *keys,
                                       size_t key_count);

/** Convenience: the single value of a field, NULL unless the tuple has exactly one. */
const CTYGLValue *ctygl_dict_value(const CTYGLDict *dict, const char *key);

/* --- inline accessors: all of these are pure loads --- */

static inline uint32_t ctygl_dict_count(const CTYGLDict *dict) { return dict->count; }

static inline const CTYGLField *ctygl_dict_at(const CTYGLDict *dict, uint32_t i)
{
    return &dict->fields[i];
}

static inline uint32_t ctygl_list_count(const CTYGLList *list) { return list->count; }

static inline const CTYGLTuple *ctygl_list_at(const CTYGLList *list, uint32_t i)
{
    return &list->items[i];
}

static inline uint32_t ctygl_tuple_count(const CTYGLTuple *tuple) { return tuple->count; }

static inline const CTYGLValue *ctygl_tuple_at(const CTYGLTuple *tuple, uint32_t i)
{
    return &tuple->values[i];
}

/** The i-th value of a tuple, or NULL when the tuple is shorter. */
static inline const CTYGLValue *ctygl_tuple_get(const CTYGLTuple *tuple, uint32_t i)
{
    return i < tuple->count ? &tuple->values[i] : NULL;
}

static inline CTYGLType ctygl_value_type(const CTYGLValue *value)
{
    return (CTYGLType)value->type;
}

static inline int ctygl_is_dict(const CTYGLValue *v) { return v->type == CTYGL_TYPE_DICT; }
static inline int ctygl_is_list(const CTYGLValue *v) { return v->type == CTYGL_TYPE_LIST; }
static inline int ctygl_is_number(const CTYGLValue *v) { return v->type == CTYGL_TYPE_NUMBER; }
static inline int ctygl_is_string(const CTYGLValue *v) { return v->type == CTYGL_TYPE_STRING; }

/** Text of a string value, an empty span for other types. */
static inline CTYGLString ctygl_value_text(const CTYGLValue *v)
{
    CTYGLString empty = {NULL, 0};
    return v->type == CTYGL_TYPE_STRING ? v->as.string : empty;
}

static inline const CTYGLDict *ctygl_value_dict(const CTYGLValue *v)
{
    return v->type == CTYGL_TYPE_DICT ? v->as.dict : NULL;
}

static inline const CTYGLList *ctygl_value_list(const CTYGLValue *v)
{
    return v->type == CTYGL_TYPE_LIST ? v->as.list : NULL;
}

static inline const CTYGLNumber *ctygl_value_number(const CTYGLValue *v)
{
    return v->type == CTYGL_TYPE_NUMBER ? &v->as.number : NULL;
}

/** Numeric value of a number, @p fallback for any other type. */
static inline double ctygl_value_double(const CTYGLValue *v, double fallback)
{
    return v->type == CTYGL_TYPE_NUMBER ? v->as.number.real : fallback;
}

/** Exact integer value, @p fallback when the value is not an exact integer. */
static inline int64_t ctygl_value_int(const CTYGLValue *v, int64_t fallback)
{
    return (v->type == CTYGL_TYPE_NUMBER && v->as.number.is_integer) ? v->as.number.integer
                                                                    : fallback;
}

/** Compares a string span with a NUL terminated string. */
int ctygl_string_equals(CTYGLString string, const char *text);

/** Copies a span into a NUL terminated buffer, returns the needed size without the NUL. */
size_t ctygl_string_copy(CTYGLString string, char *buffer, size_t buffer_size);

#ifdef __cplusplus
}
#endif

#endif /* CTYGL_H */
