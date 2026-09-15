/* dict.c - field hashing, merging, the lookup index and lookups. */

#include "internal.h"

uint64_t ctygl_hash_bytes(const char *data, size_t size)
{
    /* FNV-1a, 64 bit. */
    uint64_t hash = 1469598103934665603ULL;
    size_t i;

    for (i = 0; i < size; i++) {
        hash ^= (uint64_t)(unsigned char)data[i];
        hash *= 1099511628211ULL;
    }

    return hash;
}

/* True when a field carries the given key. The hash filters almost everything. */
static int field_matches(const CTYGLField *field, uint64_t hash, const char *key, size_t size)
{
    return field->hash == hash && field->key.size == size &&
           memcmp(field->key.data, key, size) == 0;
}

/* ---------------------------------------------------------------- merging */

static int merge_dicts(CTYGLParser *parser, const CTYGLDict *first, const CTYGLDict *second,
                       CTYGLDict *out);

/*
 * Applies the rule for a key that appears twice: it is allowed only when both
 * appearances hold a single dictionary, and then the two are merged.
 */
static int merge_fields(CTYGLParser *parser, CTYGLField *existing,
                        const CTYGLBuildField *addition)
{
    CTYGLDict *merged;
    CTYGLValue *value;

    if (existing->value.count != 1 || addition->field.value.count != 1 ||
        existing->value.values[0].type != CTYGL_TYPE_DICT ||
        addition->field.value.values[0].type != CTYGL_TYPE_DICT)
        return ctygl_fail(parser, CTYGL_ERROR_DUPLICATE_KEY, addition->position,
                          "field name is used twice and does not hold only a dictionary");

    merged = (CTYGLDict *)ctygl_arena_alloc(&parser->arena, sizeof(CTYGLDict), CTYGL_ALIGN);
    value = (CTYGLValue *)ctygl_arena_alloc(&parser->arena, sizeof(CTYGLValue), CTYGL_ALIGN);
    if (!merged || !value)
        return ctygl_fail_memory(parser);

    if (!merge_dicts(parser, existing->value.values[0].as.dict,
                     addition->field.value.values[0].as.dict, merged))
        return 0;

    value->type = CTYGL_TYPE_DICT;
    value->as.dict = merged;
    existing->value.values = value;
    existing->value.count = 1;
    return 1;
}

/*
 * Merges two finished dictionaries by pushing all of their fields back onto the
 * field stack and building a new dictionary out of them, which applies the same
 * rule again to the keys they share.
 */
static int merge_dicts(CTYGLParser *parser, const CTYGLDict *first, const CTYGLDict *second,
                       CTYGLDict *out)
{
    size_t base = parser->fields.count;
    uint32_t total = first->count + second->count;
    CTYGLBuildField *slot;
    uint32_t i;
    int ok;

    if (!ctygl_stack_grow(&parser->fields, &parser->allocator, total))
        return ctygl_fail_memory(parser);

    slot = (CTYGLBuildField *)ctygl_stack_at(&parser->fields, base);
    for (i = 0; i < first->count; i++) {
        slot[i].field = first->fields[i];
        slot[i].position = parser->cursor;
    }
    for (i = 0; i < second->count; i++) {
        slot[first->count + i].field = second->fields[i];
        slot[first->count + i].position = parser->cursor;
    }
    parser->fields.count = base + total;

    ok = ctygl_dict_build(parser, base, out);
    parser->fields.count = base;
    return ok;
}

/* ---------------------------------------------------------------- building */

int ctygl_dict_build(CTYGLParser *parser, size_t first, CTYGLDict *out)
{
    uint32_t count = (uint32_t)(parser->fields.count - first);
    uint32_t *index = NULL;
    uint32_t mask = 0;
    CTYGLField *fields;
    uint32_t live = 0;
    uint32_t i;

    /* Big dictionaries earn a table, small ones are faster scanned. */
    if (count >= CTYGL_DICT_INDEX_THRESHOLD) {
        uint32_t size = 16;

        while (size < count * 2)
            size *= 2;

        index = (uint32_t *)ctygl_arena_alloc(&parser->arena, size * sizeof(uint32_t),
                                              CTYGL_ALIGN);
        if (!index)
            return ctygl_fail_memory(parser);

        memset(index, 0xFF, size * sizeof(uint32_t)); /* every slot free */
        mask = size - 1;
    }

    fields = NULL;
    if (count) {
        fields = (CTYGLField *)ctygl_arena_alloc(&parser->arena, count * sizeof(CTYGLField),
                                                 CTYGL_ALIGN);
        if (!fields)
            return ctygl_fail_memory(parser);
    }

    for (i = 0; i < count; i++) {
        /* Merging pushes onto the field stack, which may move it, so the entry
           is read afresh and by value every round. */
        CTYGLBuildField entry = *(const CTYGLBuildField *)ctygl_stack_at(&parser->fields,
                                                                        first + i);
        uint32_t found = CTYGL_INDEX_EMPTY;
        uint32_t slot = 0;

        if (index) {
            slot = (uint32_t)entry.field.hash & mask;
            while (index[slot] != CTYGL_INDEX_EMPTY) {
                if (field_matches(&fields[index[slot]], entry.field.hash, entry.field.key.data,
                                  entry.field.key.size)) {
                    found = index[slot];
                    break;
                }
                slot = (slot + 1) & mask;
            }
        } else {
            uint32_t j;

            for (j = 0; j < live; j++) {
                if (field_matches(&fields[j], entry.field.hash, entry.field.key.data,
                                  entry.field.key.size)) {
                    found = j;
                    break;
                }
            }
        }

        if (found != CTYGL_INDEX_EMPTY) {
            if (!merge_fields(parser, &fields[found], &entry))
                return 0;
            continue;
        }

        fields[live] = entry.field;
        if (index)
            index[slot] = live;
        live++;
    }

    out->fields = fields;
    out->count = live;
    out->index = index;
    out->index_mask = mask;
    return 1;
}

/* ---------------------------------------------------------------- lookups */

const CTYGLTuple *ctygl_dict_find(const CTYGLDict *dict, const char *key, size_t key_size)
{
    uint64_t hash = ctygl_hash_bytes(key, key_size);

    if (dict->index) {
        uint32_t slot = (uint32_t)hash & dict->index_mask;

        while (dict->index[slot] != CTYGL_INDEX_EMPTY) {
            const CTYGLField *field = &dict->fields[dict->index[slot]];

            if (field_matches(field, hash, key, key_size))
                return &field->value;
            slot = (slot + 1) & dict->index_mask;
        }
    } else {
        uint32_t i;

        for (i = 0; i < dict->count; i++) {
            if (field_matches(&dict->fields[i], hash, key, key_size))
                return &dict->fields[i].value;
        }
    }

    return NULL;
}

const CTYGLTuple *ctygl_dict_find_cstr(const CTYGLDict *dict, const char *key)
{
    return ctygl_dict_find(dict, key, strlen(key));
}

const CTYGLTuple *ctygl_dict_find_path(const CTYGLDict *dict, const char *const *keys,
                                       size_t key_count)
{
    const CTYGLTuple *tuple = NULL;
    size_t i;

    for (i = 0; i < key_count; i++) {
        tuple = ctygl_dict_find_cstr(dict, keys[i]);
        if (!tuple)
            return NULL;

        if (i + 1 < key_count) {
            /* Only a lone dictionary can be descended into. */
            if (tuple->count != 1 || tuple->values[0].type != CTYGL_TYPE_DICT)
                return NULL;
            dict = tuple->values[0].as.dict;
        }
    }

    return tuple;
}

const CTYGLValue *ctygl_dict_value(const CTYGLDict *dict, const char *key)
{
    const CTYGLTuple *tuple = ctygl_dict_find_cstr(dict, key);

    return (tuple && tuple->count == 1) ? &tuple->values[0] : NULL;
}
