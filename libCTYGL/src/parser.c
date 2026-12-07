/* parser.c - recursive descent straight over the source bytes. */

#include "internal.h"

/* ---------------------------------------------------------------- errors */

int ctygl_fail(CTYGLParser *parser, CTYGLStatus status, const char *position,
               const char *message)
{
    const char *c;
    const char *line_begin;
    uint32_t line = 1;

    if (position < parser->begin)
        position = parser->begin;
    if (position > parser->end)
        position = parser->end;

    /* The place of the error is not always the place the cursor stands on, so
       the line is counted from the start. Only failing documents pay for it. */
    line_begin = parser->begin;
    for (c = parser->begin; c < position; c++) {
        if (*c == '\n' || (*c == '\r' && (c + 1 >= position || c[1] != '\n'))) {
            line++;
            line_begin = c + 1;
        }
    }

    parser->error.status = status;
    parser->error.offset = (size_t)(position - parser->begin);
    parser->error.line = line;
    parser->error.column = (uint32_t)(position - line_begin) + 1;
    parser->error.message = message;
    return 0;
}

int ctygl_fail_memory(CTYGLParser *parser)
{
    return ctygl_fail(parser, CTYGL_ERROR_MEMORY, parser->cursor, "out of memory");
}

/* ------------------------------------------------------------- whitespace */

static void skip_blanks(CTYGLParser *parser)
{
    while (parser->cursor < parser->end && ctygl_is_blank(*parser->cursor))
        parser->cursor++;
}

/* Moves past a line terminator, which may be CR, LF or CRLF. */
static void consume_newline(CTYGLParser *parser)
{
    if (parser->cursor < parser->end && *parser->cursor == '\r')
        parser->cursor++;
    if (parser->cursor < parser->end && *parser->cursor == '\n')
        parser->cursor++;
    ctygl_count_line(parser);
}

/* Moves to the next byte that carries content, over blanks, comments and empty lines.
   0 on a malformed comment. */
static int skip_to_content(CTYGLParser *parser)
{
    for (;;) {
        skip_blanks(parser);
        if (parser->cursor >= parser->end)
            return 1;
        if (*parser->cursor == '(') {
            if (!ctygl_skip_comment(parser))
                return 0;
            continue;
        }
        if (ctygl_is_newline(*parser->cursor)) {
            consume_newline(parser);
            continue;
        }
        return 1;
    }
}

/* True at a backslash that ends its line, which continues the tuple below. */
static int at_continuation(const CTYGLParser *parser)
{
    return *parser->cursor == '\\' && parser->cursor + 1 < parser->end &&
           ctygl_is_newline(parser->cursor[1]);
}

/* --------------------------------------------------------------- values */

static int parse_dict_body(CTYGLParser *parser, int is_root, CTYGLDict *out);
static int parse_list_body(CTYGLParser *parser, CTYGLList *out);
static int parse_tuple(CTYGLParser *parser, CTYGLTuple *out);

/* Reads the string that opens at the cursor, raw or normal. */
static int parse_string(CTYGLParser *parser, CTYGLString *out)
{
    const char *quote = parser->cursor;

    /* A double quote that ends its line opens a raw string, and the lines below
       it are indented relative to the quote, so its column is needed. */
    if (*quote == '"' && quote + 1 < parser->end && ctygl_is_newline(quote[1])) {
        const char *line = parser->line_begin;
        const char *text = line;
        CTYGLString indent;

        while (text < quote && ctygl_is_blank(*text))
            text++;

        indent.data = line;
        indent.size = (size_t)(text - line);
        return ctygl_scan_raw(parser, indent, (size_t)(quote - text), out);
    }

    return ctygl_scan_quoted(parser, out);
}

/* Parses one value at the cursor and pushes it onto the value stack. */
static int parse_value(CTYGLParser *parser)
{
    CTYGLValue value;
    char c = *parser->cursor;

    switch (c) {
    case '{': {
        CTYGLDict *dict = (CTYGLDict *)ctygl_arena_alloc(&parser->arena, sizeof(CTYGLDict),
                                                         CTYGL_ALIGN);

        if (!dict)
            return ctygl_fail_memory(parser);
        parser->cursor++;
        if (!parse_dict_body(parser, 0, dict))
            return 0;

        value.type = CTYGL_TYPE_DICT;
        value.as.dict = dict;
        break;
    }
    case '[': {
        CTYGLList *list = (CTYGLList *)ctygl_arena_alloc(&parser->arena, sizeof(CTYGLList),
                                                         CTYGL_ALIGN);

        if (!list)
            return ctygl_fail_memory(parser);
        parser->cursor++;
        if (!parse_list_body(parser, list))
            return 0;

        value.type = CTYGL_TYPE_LIST;
        value.as.list = list;
        break;
    }
    case '"':
    case '\'':
        if (!parse_string(parser, &value.as.string))
            return 0;
        value.type = CTYGL_TYPE_STRING;
        break;
    default:
        /* A digit starts a number, and so does a sign that a digit follows. */
        if (ctygl_is_digit(c) || ((c == '+' || c == '-') && parser->cursor + 1 < parser->end &&
                                  ctygl_is_digit(parser->cursor[1]))) {
            if (!ctygl_scan_number(parser, &value.as.number))
                return 0;
            value.type = CTYGL_TYPE_NUMBER;
        } else {
            if (!ctygl_scan_simple(parser, &value.as.string))
                return 0;
            value.type = CTYGL_TYPE_STRING;
        }
        break;
    }

    if (!ctygl_stack_push(&parser->values, &parser->allocator, &value))
        return ctygl_fail_memory(parser);

    return 1;
}

/*
 * Parses a tuple: values separated by whitespace, ending with the line unless a
 * backslash continues it below. Comments sit anywhere but never end the line.
 * The values are gathered on the value stack and moved into the arena as one run.
 */
static int parse_tuple(CTYGLParser *parser, CTYGLTuple *out)
{
    size_t base = parser->values.count;
    uint32_t count;
    CTYGLValue *values;
    int spaced = 1; /* a blank or continuation since the last value; comments don't count */

    for (;;) {
        const char *before = parser->cursor;

        skip_blanks(parser);
        spaced |= parser->cursor != before;
        if (parser->cursor >= parser->end)
            break;

        if (at_continuation(parser)) {
            parser->cursor++;
            consume_newline(parser);
            spaced = 1;
            continue;
        }
        if (*parser->cursor == '(') {
            if (!ctygl_skip_comment(parser))
                return 0;
            continue;
        }
        if (ctygl_is_newline(*parser->cursor) || *parser->cursor == '}' ||
            *parser->cursor == ']')
            break;
        if (*parser->cursor == ')')
            return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, parser->cursor,
                              "')' without an open comment");

        /* The separating space is part of the syntax, and a comment alone is not one. */
        if (!spaced)
            return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, parser->cursor,
                              "values of a tuple are separated by a space");

        if (!parse_value(parser))
            return 0;
        spaced = 0;
    }

    count = (uint32_t)(parser->values.count - base);
    values = NULL;
    if (count) {
        values = (CTYGLValue *)ctygl_arena_copy(&parser->arena,
                                                ctygl_stack_at(&parser->values, base),
                                                count * sizeof(CTYGLValue), CTYGL_ALIGN);
        if (!values)
            return ctygl_fail_memory(parser);
    }

    parser->values.count = base;
    out->values = values;
    out->count = count;
    return 1;
}

/*
 * Parses the fields of a dictionary, up to its '}' or, for the file itself, up
 * to the end of the input. Every field is pushed on the field stack and the
 * whole run becomes a dictionary once the body ends.
 */
static int parse_dict_body(CTYGLParser *parser, int is_root, CTYGLDict *out)
{
    size_t base = parser->fields.count;
    int ok;

    for (;;) {
        CTYGLBuildField entry;

        if (!skip_to_content(parser))
            return 0;

        if (parser->cursor >= parser->end) {
            if (!is_root)
                return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, parser->cursor,
                                  "dictionary is missing its '}'");
            break;
        }
        if (*parser->cursor == '}') {
            if (is_root)
                return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, parser->cursor,
                                  "'}' without an open dictionary");
            parser->cursor++;
            break;
        }
        if (*parser->cursor == ']')
            return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, parser->cursor,
                              "']' without an open list");

        entry.position = parser->cursor;
        if (!ctygl_scan_identifier(parser, &entry.field.key))
            return 0;
        entry.field.hash = ctygl_hash_bytes(entry.field.key.data, entry.field.key.size);

        if (!parse_tuple(parser, &entry.field.value))
            return 0;
        if (!ctygl_stack_push(&parser->fields, &parser->allocator, &entry))
            return ctygl_fail_memory(parser);
    }

    ok = ctygl_dict_build(parser, base, out);
    parser->fields.count = base;
    return ok;
}

/* Parses the items of a list, one tuple per line, up to its ']'. */
static int parse_list_body(CTYGLParser *parser, CTYGLList *out)
{
    size_t base = parser->tuples.count;
    uint32_t count;
    CTYGLTuple *items;

    for (;;) {
        CTYGLTuple item;

        if (!skip_to_content(parser))
            return 0;

        if (parser->cursor >= parser->end)
            return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, parser->cursor,
                              "list is missing its ']'");
        if (*parser->cursor == ']') {
            parser->cursor++;
            break;
        }
        if (*parser->cursor == '}')
            return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, parser->cursor,
                              "'}' without an open dictionary");

        if (!parse_tuple(parser, &item))
            return 0;
        if (!ctygl_stack_push(&parser->tuples, &parser->allocator, &item))
            return ctygl_fail_memory(parser);
    }

    count = (uint32_t)(parser->tuples.count - base);
    items = NULL;
    if (count) {
        items = (CTYGLTuple *)ctygl_arena_copy(&parser->arena,
                                               ctygl_stack_at(&parser->tuples, base),
                                               count * sizeof(CTYGLTuple), CTYGL_ALIGN);
        if (!items)
            return ctygl_fail_memory(parser);
    }

    parser->tuples.count = base;
    out->items = items;
    out->count = count;
    return 1;
}

int ctygl_parse_root(CTYGLParser *parser, CTYGLDict *root)
{
    /* A byte order mark is not part of the document. */
    if (parser->end - parser->cursor >= 3 && (unsigned char)parser->cursor[0] == 0xEF &&
        (unsigned char)parser->cursor[1] == 0xBB && (unsigned char)parser->cursor[2] == 0xBF) {
        parser->cursor += 3;
        parser->line_begin = parser->cursor;
    }

    return parse_dict_body(parser, 1, root);
}
