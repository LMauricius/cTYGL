/* string.c - escape sequences and the three string syntaxes. */

#include "internal.h"

/* ------------------------------------------------------------- utilities */

/* Value of a hexadecimal digit, or -1. */
static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* Reads exactly count hexadecimal digits into *value. 0 when there are fewer. */
static int read_hex(const char **cursor, const char *end, int count, uint32_t *value)
{
    const char *c = *cursor;
    uint32_t result = 0;
    int i;

    if (end - c < count)
        return 0;

    for (i = 0; i < count; i++) {
        int digit = hex_value(c[i]);

        if (digit < 0)
            return 0;
        result = result * 16 + (uint32_t)digit;
    }

    *cursor = c + count;
    *value = result;
    return 1;
}

/*
 * Finds the end of the comment opening at c, without side effects, so the
 * identifier scanner can walk the same comment twice (measure, then copy).
 * Returns the byte past the matching ')', or NULL with *bad and *why set.
 */
static const char *match_comment(const char *c, const char *end, const char **bad,
                                 const char **why)
{
    const char *open = c;
    const char *t;
    size_t depth = 1;
    int multiline;

    /* Only '(' glued to the line end opens a multiline comment; blanks between are an error. */
    for (t = ++c; t < end && ctygl_is_blank(*t); t++)
        ;
    if (t > c && t < end && ctygl_is_newline(*t)) {
        *bad = c;
        *why = "whitespace between a multiline comment's '(' and the line end";
        return NULL;
    }
    multiline = c < end && ctygl_is_newline(*c);

    while (c < end) {
        /* An escape hides the next character, but a backslash before a line end means nothing. */
        if (*c == '\\') {
            c += c + 1 < end && !ctygl_is_newline(c[1]) ? 2 : 1;
            continue;
        }
        if (*c == '(') {
            depth++;
        } else if (*c == ')') {
            if (--depth == 0)
                return c + 1;
        } else if (!multiline && ctygl_is_newline(*c)) {
            *bad = c;
            *why = "comment ends with the line";
            return NULL;
        }
        c++;
    }

    *bad = open;
    *why = "unterminated comment";
    return NULL;
}

size_t ctygl_utf8_encode(uint32_t code_point, char *out)
{
    if (code_point < 0x80) {
        out[0] = (char)code_point;
        return 1;
    }
    if (code_point < 0x800) {
        out[0] = (char)(0xC0 | (code_point >> 6));
        out[1] = (char)(0x80 | (code_point & 0x3F));
        return 2;
    }
    if (code_point < 0x10000) {
        out[0] = (char)(0xE0 | (code_point >> 12));
        out[1] = (char)(0x80 | ((code_point >> 6) & 0x3F));
        out[2] = (char)(0x80 | (code_point & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (code_point >> 18));
    out[1] = (char)(0x80 | ((code_point >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((code_point >> 6) & 0x3F));
    out[3] = (char)(0x80 | (code_point & 0x3F));
    return 4;
}

int ctygl_escape_decode(CTYGLParser *parser, const char **cursor, const char *end,
                        char **out)
{
    const char *start = *cursor;
    const char *c = start + 1; /* past the backslash */
    char *o = *out;
    uint32_t code_point;
    char plain;

    if (c >= end)
        return ctygl_fail(parser, CTYGL_ERROR_ESCAPE, start, "unfinished escape sequence");

    switch (*c++) {
    case 'n': plain = '\n'; break;
    case 't': plain = '\t'; break;
    case 'v': plain = '\v'; break;
    case 'r': plain = '\r'; break;
    case 'b': plain = '\b'; break;
    case 'a': plain = '\a'; break;
    case 'f': plain = '\f'; break;
    case 'e': plain = 0x1B; break;
    case '0': plain = '\0'; break;
    case '_': plain = ' '; break;
    case ':': plain = ':'; break;
    case '\'': plain = '\''; break;
    case '"': plain = '"'; break;
    case '(': plain = '('; break;
    case ')': plain = ')'; break;
    case '[': plain = '['; break;
    case ']': plain = ']'; break;
    case '{': plain = '{'; break;
    case '}': plain = '}'; break;
    case '\\': plain = '\\'; break; /* not in the specification, but a backslash
                                       is unwritable without it */
    case 'x':
        if (!read_hex(&c, end, 2, &code_point))
            return ctygl_fail(parser, CTYGL_ERROR_ESCAPE, start,
                              "\\x needs two hexadecimal digits");
        plain = (char)(unsigned char)code_point;
        break;
    case 'u':
    case 'U': {
        int digits = c[-1] == 'u' ? 4 : 8;

        if (!read_hex(&c, end, digits, &code_point))
            return ctygl_fail(parser, CTYGL_ERROR_ESCAPE, start,
                              "\\u needs four and \\U eight hexadecimal digits");
        if (code_point > 0x10FFFF)
            return ctygl_fail(parser, CTYGL_ERROR_ESCAPE, start,
                              "code point is outside the Unicode range");
        *cursor = c;
        *out = o + ctygl_utf8_encode(code_point, o);
        return 1;
    }
    default:
        return ctygl_fail(parser, CTYGL_ERROR_ESCAPE, start, "unknown escape sequence");
    }

    *o++ = plain;
    *cursor = c;
    *out = o;
    return 1;
}

/*
 * Turns a raw span into the final string.
 * Without escapes the span points straight into the source and nothing is
 * copied. With escapes it is decoded into the arena: the decoded text is never
 * longer than the raw one, so the range is reserved at the raw size and the
 * unused tail is handed back by the commit.
 */
static int finish_span(CTYGLParser *parser, const char *start, const char *end,
                       int has_escape, CTYGLString *out)
{
    char *buffer;
    char *o;
    const char *c;

    if (!has_escape) {
        out->data = start;
        out->size = (size_t)(end - start);
        return 1;
    }

    buffer = (char *)ctygl_arena_reserve(&parser->arena, (size_t)(end - start), 1);
    if (!buffer)
        return ctygl_fail_memory(parser);

    o = buffer;
    c = start;
    while (c < end) {
        if (*c == '\\') {
            if (!ctygl_escape_decode(parser, &c, end, &o))
                return 0;
        } else {
            *o++ = *c++;
        }
    }

    ctygl_arena_commit(&parser->arena, buffer, (size_t)(o - buffer));
    out->data = buffer;
    out->size = (size_t)(o - buffer);
    return 1;
}

/* ------------------------------------------------------------- scanners */

int ctygl_skip_comment(CTYGLParser *parser)
{
    const char *c = parser->cursor;
    const char *bad;
    const char *why;
    const char *stop = match_comment(c, parser->end, &bad, &why);

    if (!stop)
        return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, bad, why);

    /* A multiline comment carries the cursor across lines, the counters follow it. */
    for (; c < stop; c++) {
        if (*c == '\n' || (*c == '\r' && c[1] != '\n')) { /* c + 1 < stop: ')' ends it */
            parser->line++;
            parser->line_begin = c + 1;
        }
    }

    parser->cursor = stop;
    return 1;
}

/*
 * Copies an identifier into the arena, normalized: escapes decoded, every run of
 * blanks and comments collapsed into one space, outer runs dropped. Comments and
 * collapsing only shrink the text, so the raw size is enough to reserve.
 */
static int finish_identifier(CTYGLParser *parser, const char *start, const char *stop,
                             CTYGLString *out)
{
    char *buffer = (char *)ctygl_arena_reserve(&parser->arena, (size_t)(stop - start), 1);
    char *o = buffer;
    const char *c = start;
    const char *bad;
    const char *why;
    int gap = 0;

    if (!buffer)
        return ctygl_fail_memory(parser);

    while (c < stop) {
        if (ctygl_is_blank(*c) || *c == '(') {
            c = *c == '(' ? match_comment(c, stop, &bad, &why) : c + 1; /* validated already */
            gap = o != buffer;
            continue;
        }
        if (gap) {
            *o++ = ' ';
            gap = 0;
        }
        if (*c == '\\') {
            if (!ctygl_escape_decode(parser, &c, stop, &o))
                return 0;
        } else {
            *o++ = *c++;
        }
    }

    if (o == buffer)
        return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, start, "field name is empty");

    ctygl_arena_commit(&parser->arena, buffer, (size_t)(o - buffer));
    out->data = buffer;
    out->size = (size_t)(o - buffer);
    return 1;
}

int ctygl_scan_identifier(CTYGLParser *parser, CTYGLString *out)
{
    const char *start = parser->cursor;
    const char *c = start;
    const char *end = parser->end;
    const char *trim_begin;
    const char *trim_end;
    int rewrite = 0; /* escapes, comments or blanks to collapse: the source span won't do */

    /* An identifier holds anything but a newline, up to its colon. */
    while (c < end && *c != ':' && !ctygl_is_newline(*c)) {
        if (*c == '\\') {
            rewrite = 1;
            c += 2;
        } else if (*c == '(') {
            rewrite = 1;
            parser->cursor = c;
            if (!ctygl_skip_comment(parser))
                return 0;
            c = parser->cursor;
        } else if (*c == ')') {
            return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, c, "')' without an open comment");
        } else {
            if (*c == '\t' || (*c == ' ' && c + 1 < end && ctygl_is_blank(c[1])))
                rewrite = 1;
            c++;
        }
    }

    if (c >= end || *c != ':')
        return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, c < end ? c : end,
                          "field name is missing its ':'");

    parser->cursor = c + 1; /* past the colon */
    if (rewrite)
        return finish_identifier(parser, start, c, out);

    /* Single spaces at most: only the outer ones go, the span stays in the source. */
    trim_begin = start;
    trim_end = c;
    while (trim_begin < trim_end && *trim_begin == ' ')
        trim_begin++;
    while (trim_end > trim_begin && trim_end[-1] == ' ')
        trim_end--;

    if (trim_begin == trim_end)
        return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, start, "field name is empty");

    out->data = trim_begin;
    out->size = (size_t)(trim_end - trim_begin);
    return 1;
}

int ctygl_scan_simple(CTYGLParser *parser, CTYGLString *out)
{
    const char *start = parser->cursor;
    const char *c = start;
    const char *end = parser->end;
    int has_escape = 0;

    while (c < end) {
        if (*c == '\\') {
            has_escape = 1;
            c += 2;
            continue;
        }
        if (ctygl_is_special(*c))
            break;
        c++;
    }

    if (c > end)
        c = end;
    if (c == start)
        return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, start, "expected a value");

    parser->cursor = c;
    return finish_span(parser, start, c, has_escape, out);
}

int ctygl_scan_quoted(CTYGLParser *parser, CTYGLString *out)
{
    const char *quote = parser->cursor;
    const char *c = quote + 1;
    const char *end = parser->end;
    int has_escape = 0;

    /* The other quote character is ordinary text inside. */
    while (c < end && *c != *quote) {
        if (ctygl_is_newline(*c))
            return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, c, "string ends with the line");
        if (*c == '\\') {
            has_escape = 1;
            c += 2;
            continue;
        }
        c++;
    }

    if (c >= end)
        return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, quote, "unterminated string");

    parser->cursor = c + 1;
    return finish_span(parser, quote + 1, c, has_escape, out);
}

/*
 * A line that holds nothing but whitespace counts as an empty line of the
 * string, even when it is shorter than the prefix. Its content is empty, so the
 * cursor is left at its terminator.
 */
static int match_blank_line(const char *start, const char *end, const char **cursor)
{
    const char *c = start;

    while (c < end && ctygl_is_blank(*c))
        c++;

    if (c < end && !ctygl_is_newline(*c))
        return 0;

    *cursor = c;
    return 1;
}

/*
 * Matches the prefix that every line of a raw string carries: the indentation
 * of the opening line, then as many spaces as there were characters before the
 * opening quote, then one whitespace for a content line or the closing quote.
 * Returns 1 for a content line, 0 for the closing line, -1 for a mismatch, and
 * leaves *cursor after the prefix (after the quote for the closing line).
 */
static int match_raw_prefix(const char **cursor, const char *end, CTYGLString indent,
                            size_t quote_column)
{
    const char *start = *cursor;
    const char *c = start;
    size_t i;

    if ((size_t)(end - c) < indent.size || memcmp(c, indent.data, indent.size) != 0)
        return match_blank_line(start, end, cursor) ? 1 : -1;
    c += indent.size;

    for (i = 0; i < quote_column; i++) {
        if (c >= end || *c != ' ')
            return match_blank_line(start, end, cursor) ? 1 : -1;
        c++;
    }

    if (c < end && *c == '"') {
        *cursor = c + 1;
        return 0;
    }
    if (c < end && ctygl_is_blank(*c)) {
        *cursor = c + 1;
        return 1;
    }

    return match_blank_line(start, end, cursor) ? 1 : -1;
}

/* Moves past the line terminator at c, if any. */
static const char *skip_line_end(const char *c, const char *end)
{
    if (c < end && *c == '\r')
        c++;
    if (c < end && *c == '\n')
        c++;
    return c;
}

int ctygl_scan_raw(CTYGLParser *parser, CTYGLString indent, size_t quote_column,
                   CTYGLString *out)
{
    const char *end = parser->end;
    const char *first_line;
    const char *c;
    size_t size = 0;
    uint32_t lines = 0;
    char *buffer;
    char *o;

    parser->cursor = skip_line_end(parser->cursor + 1, end); /* quote and newline */
    ctygl_count_line(parser);
    first_line = parser->cursor;

    /* First pass: measure the text and find the closing quote. */
    for (c = first_line;;) {
        const char *content = c;
        int kind = match_raw_prefix(&content, end, indent, quote_column);
        const char *line_end;

        if (kind < 0) {
            parser->cursor = content;
            parser->line_begin = content;
            return ctygl_fail(parser, CTYGL_ERROR_INDENT, content,
                              "raw string line is not aligned with the opening quote");
        }
        if (kind == 0)
            break;

        line_end = content;
        while (line_end < end && !ctygl_is_newline(*line_end))
            line_end++;

        if (lines)
            size++; /* the newline joining it to the previous line */
        size += (size_t)(line_end - content);
        lines++;

        if (line_end >= end) {
            parser->cursor = line_end;
            return ctygl_fail(parser, CTYGL_ERROR_SYNTAX, line_end, "unterminated raw string");
        }
        c = skip_line_end(line_end, end);
        parser->line++;
    }

    buffer = (char *)ctygl_arena_alloc(&parser->arena, size ? size : 1, 1);
    if (!buffer)
        return ctygl_fail_memory(parser);

    /* Second pass: copy the lines, joined by newlines. */
    o = buffer;
    for (c = first_line;;) {
        const char *content = c;
        int kind = match_raw_prefix(&content, end, indent, quote_column);
        const char *line_end;

        if (kind == 0) {
            parser->cursor = content;
            parser->line_begin = c;
            break;
        }

        line_end = content;
        while (line_end < end && !ctygl_is_newline(*line_end))
            line_end++;

        if (o != buffer)
            *o++ = '\n';
        memcpy(o, content, (size_t)(line_end - content));
        o += line_end - content;

        c = skip_line_end(line_end, end);
    }

    out->data = buffer;
    out->size = size;
    return 1;
}

/* ------------------------------------------------------- public helpers */

int ctygl_string_equals(CTYGLString string, const char *text)
{
    size_t length = strlen(text);

    return string.size == length && memcmp(string.data, text, length) == 0;
}

size_t ctygl_string_copy(CTYGLString string, char *buffer, size_t buffer_size)
{
    if (buffer_size) {
        size_t copied = string.size < buffer_size - 1 ? string.size : buffer_size - 1;

        memcpy(buffer, string.data, copied);
        buffer[copied] = '\0';
    }

    return string.size;
}
