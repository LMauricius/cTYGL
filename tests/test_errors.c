/* test_errors.c - failure cases and corners, all parsed straight from memory. */

#include "CTYGL/ctygl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int condition, const char *what)
{
    if (!condition) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

/* Parses text that must fail, and checks with what and where. */
static void expect_error(const char *text, CTYGLStatus status, uint32_t line,
                         const char *what)
{
    CTYGLError error;
    CTYGLDocument *document = ctygl_parse_memory(text, strlen(text), NULL, &error);

    if (document) {
        printf("FAIL: %s was accepted\n", what);
        ctygl_document_free(document);
        failures++;
        return;
    }

    if (error.status != status || error.line != line) {
        printf("FAIL: %s gave %s at line %u, expected %s at line %u\n", what,
               ctygl_status_string(error.status), error.line,
               ctygl_status_string(status), line);
        failures++;
    }
}

/* Parses text that must succeed. */
static CTYGLDocument *expect_ok(const char *text, const char *what)
{
    CTYGLError error;
    CTYGLDocument *document = ctygl_parse_memory(text, strlen(text), NULL, &error);

    if (!document) {
        printf("FAIL: %s: %u:%u: %s\n", what, error.line, error.column, error.message);
        failures++;
    }

    return document;
}

/* ---------------------------------------------------------------- errors */

static void test_errors(void)
{
    expect_error("Key: {\n    Inner: 1\n", CTYGL_ERROR_SYNTAX, 3, "unclosed dictionary");
    expect_error("Key: [\n    1\n", CTYGL_ERROR_SYNTAX, 3, "unclosed list");
    expect_error("Key: 1\n}\n", CTYGL_ERROR_SYNTAX, 2, "stray closing brace");
    expect_error("Key: 1\n]\n", CTYGL_ERROR_SYNTAX, 2, "stray closing bracket");
    expect_error("Key 1\n", CTYGL_ERROR_SYNTAX, 1, "field without a colon");
    expect_error("  : 1\n", CTYGL_ERROR_SYNTAX, 1, "field without a name");
    expect_error("Key: 1\nKey: 2\n", CTYGL_ERROR_DUPLICATE_KEY, 2, "duplicate field name");
    expect_error("Key: {\n a: 1\n}\nKey: 2\n", CTYGL_ERROR_DUPLICATE_KEY, 4,
                 "dictionary merged with a number");
    expect_error("Key: \"a\\q\"\n", CTYGL_ERROR_ESCAPE, 1, "unknown escape sequence");
    expect_error("Key: \"\\u12\"\n", CTYGL_ERROR_ESCAPE, 1, "short unicode escape");
    expect_error("Key: \"unfinished\n", CTYGL_ERROR_SYNTAX, 1, "string cut by a newline");
    expect_error("Key: 1\"two\"\n", CTYGL_ERROR_SYNTAX, 1, "values without a space");
    expect_error("Key: 1(note)2\n", CTYGL_ERROR_SYNTAX, 1, "values parted by a comment alone");
    expect_error("Key: 1 (open\nB: 2\n", CTYGL_ERROR_SYNTAX, 1, "comment cut by a newline");
    expect_error("Key: 1 ( \n  text\n)\n", CTYGL_ERROR_SYNTAX, 1,
                 "blank after a multiline comment's parenthesis");
    expect_error("Key: 1 (\n  (text)\n", CTYGL_ERROR_SYNTAX, 1, "unterminated comment");
    expect_error("Key: 1 )\n", CTYGL_ERROR_SYNTAX, 1, "stray closing parenthesis");
    expect_error("A: 1\nKey) x: 1\n", CTYGL_ERROR_SYNTAX, 2, "closing parenthesis in a name");
    expect_error("A: 1 (\n\n) 2\nB 3\n", CTYGL_ERROR_SYNTAX, 4,
                 "lines are counted through a multiline comment");
    expect_error("Key: 0x\n", CTYGL_ERROR_NUMBER, 1, "hexadecimal without digits");
    expect_error("Key: 1_+\n", CTYGL_ERROR_NUMBER, 1, "exponent without digits");
    expect_error("Key: \"\n      aligned\n     wrong\n     \"\n", CTYGL_ERROR_INDENT, 3,
                 "misaligned raw string line");
}

/* --------------------------------------------------------------- corners */

static void test_corners(void)
{
    CTYGLDocument *document;
    const CTYGLDict *root;

    /* An empty document is an empty dictionary. */
    document = expect_ok("", "empty document");
    if (document) {
        check(ctygl_dict_count(ctygl_document_root(document)) == 0, "empty root");
        ctygl_document_free(document);
    }

    /* Comments only, no trailing newline. */
    document = expect_ok("(nothing here)", "comment only document");
    if (document) {
        check(ctygl_dict_count(ctygl_document_root(document)) == 0, "commented out root");
        ctygl_document_free(document);
    }

    /* Carriage returns, and a last line without its newline. */
    document = expect_ok("A: 1\r\nB: 2", "carriage returns");
    if (document) {
        root = ctygl_document_root(document);
        check(ctygl_dict_count(root) == 2, "both fields of the CRLF document");
        check(ctygl_value_int(ctygl_dict_value(root, "B"), 0) == 2, "the last field");
        ctygl_document_free(document);
    }

    /* Empty containers. */
    document = expect_ok("D: {}\nL: []\nE:\n", "empty containers");
    if (document) {
        const CTYGLTuple *tuple;

        root = ctygl_document_root(document);
        check(ctygl_dict_count(ctygl_value_dict(ctygl_dict_value(root, "D"))) == 0,
              "empty dictionary");
        check(ctygl_list_count(ctygl_value_list(ctygl_dict_value(root, "L"))) == 0,
              "empty list");
        tuple = ctygl_dict_find_cstr(root, "E");
        check(tuple && tuple->count == 0, "empty tuple");
        ctygl_document_free(document);
    }

    /* Blank runs in a name collapse; a colon inside a comment is not the name's end. */
    document = expect_ok("Many \t  spaces (unit: kg) here : 1\n", "collapsed field name");
    if (document) {
        root = ctygl_document_root(document);
        check(ctygl_dict_find_cstr(root, "Many spaces here") != NULL, "collapsed name is found");
        ctygl_document_free(document);
    }

    /* Escapes in field names, including the space and the colon. */
    document = expect_ok("\\_odd\\:name\\_: 1\n", "escaped field name");
    if (document) {
        root = ctygl_document_root(document);
        check(ctygl_dict_find_cstr(root, " odd:name ") != NULL, "escaped name is found");
        ctygl_document_free(document);
    }

    /* Past the threshold a dictionary is looked up through its index. */
    {
        char text[4096];
        size_t length = 0;
        int i;

        for (i = 0; i < 200; i++)
            length += (size_t)snprintf(text + length, sizeof(text) - length, "Key %d: %d\n",
                                       i, i);

        document = expect_ok(text, "indexed dictionary");
        if (document) {
            int found = 0;

            root = ctygl_document_root(document);
            check(ctygl_dict_count(root) == 200, "every field is kept");
            for (i = 0; i < 200; i++) {
                char key[32];

                snprintf(key, sizeof(key), "Key %d", i);
                found += ctygl_value_int(ctygl_dict_value(root, key), -1) == i;
            }
            check(found == 200, "every field is found through the index");
            check(ctygl_dict_find_cstr(root, "Key 200") == NULL, "a missing key is not found");
            ctygl_document_free(document);
        }
    }

    /* A duplicate in an indexed dictionary is still caught. */
    {
        char text[4096];
        size_t length = 0;
        int i;

        for (i = 0; i < 40; i++)
            length += (size_t)snprintf(text + length, sizeof(text) - length, "Key %d: %d\n",
                                       i, i);
        snprintf(text + length, sizeof(text) - length, "Key 7: 7\n");

        expect_error(text, CTYGL_ERROR_DUPLICATE_KEY, 41, "duplicate in an indexed dictionary");
    }

    /* Whitespace only lines are empty lines, however short they are. */
    document = expect_ok("Key: \"\n      first\n\n  \n      last\n     \"\n",
                         "empty lines in a raw string");
    if (document) {
        const CTYGLValue *value = ctygl_dict_value(ctygl_document_root(document), "Key");

        check(value && ctygl_is_string(value) &&
                  ctygl_string_equals(ctygl_value_text(value), "first\n\n\nlast"),
              "the blank lines are kept as empty ones");
        ctygl_document_free(document);
    }

    /* An empty line before the closing quote ends the string with a newline. */
    document = expect_ok("Key: \"\n      only\n\n     \"\n", "trailing empty line");
    if (document) {
        const CTYGLValue *value = ctygl_dict_value(ctygl_document_root(document), "Key");

        check(value && ctygl_string_equals(ctygl_value_text(value), "only\n"),
              "the trailing empty line is kept");
        ctygl_document_free(document);
    }

    /* Merging nests as deep as the dictionaries do. */
    document = expect_ok("A: {\n B: {\n  C: {\n   x: 1\n  }\n }\n}\n"
                         "A: {\n B: {\n  C: {\n   y: 2\n  }\n }\n}\n",
                         "deep merge");
    if (document) {
        static const char *const path[] = {"A", "B", "C", "y"};
        const CTYGLTuple *tuple;

        root = ctygl_document_root(document);
        tuple = ctygl_dict_find_path(root, path, 4);
        check(tuple && tuple->count == 1 && ctygl_value_int(&tuple->values[0], 0) == 2,
              "the deep merge keeps the second branch");
        ctygl_document_free(document);
    }

    /* The path walk stops where there is no dictionary. */
    document = expect_ok("A: 1\n", "path walk");
    if (document) {
        static const char *const path[] = {"A", "B"};

        root = ctygl_document_root(document);
        check(ctygl_dict_find_path(root, path, 2) == NULL, "no path through a number");
        ctygl_document_free(document);
    }
}

/* ------------------------------------------------------------- allocator */

/* Hands out blocks until its budget runs out, and counts what is still live. */
typedef struct Budget {
    int allowed;
    int taken;
    size_t live;
} Budget;

static void *budget_alloc(void *user_data, size_t size)
{
    Budget *budget = (Budget *)user_data;
    void *block;

    if (budget->taken >= budget->allowed)
        return NULL;

    block = malloc(size);
    if (!block)
        return NULL;

    budget->taken++;
    budget->live += size;
    return block;
}

static void budget_free(void *user_data, void *pointer, size_t size)
{
    Budget *budget = (Budget *)user_data;

    if (pointer) {
        budget->live -= size;
        free(pointer);
    }
}

/*
 * Every allocation the parser makes is denied in turn. Whatever the budget, the
 * parse either succeeds or reports running out of memory, and nothing stays
 * allocated once the document is released.
 */
static void test_allocator(void)
{
    static const char text[] = "A: {\n B: [\n  1 two \"three\"\n ]\n}\n"
                               "A: {\n C: \"\n     line\n    \"\n}\n";
    int allowed;

    for (allowed = 0; allowed < 24; allowed++) {
        Budget budget;
        CTYGLAllocator allocator;
        CTYGLError error;
        CTYGLDocument *document;

        budget.allowed = allowed;
        budget.taken = 0;
        budget.live = 0;
        allocator.alloc = budget_alloc;
        allocator.free = budget_free;
        allocator.user_data = &budget;

        document = ctygl_parse_memory(text, sizeof(text) - 1, &allocator, &error);
        if (document) {
            check(ctygl_dict_count(ctygl_document_root(document)) == 1,
                  "the document parsed under a budget is whole");
            ctygl_document_free(document);
        } else {
            check(error.status == CTYGL_ERROR_MEMORY, "a tight budget reports the memory");
        }

        check(budget.live == 0, "nothing is left allocated");
    }
}

int main(void)
{
    test_errors();
    test_corners();
    test_allocator();

    if (failures)
        printf("%d check(s) failed\n", failures);
    else
        printf("all checks passed\n");

    return failures ? 1 : 0;
}
