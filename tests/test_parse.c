/* test_parse.c - parses the sample documents and checks what they hold. */

#include "CTYGL/ctygl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

/* ---------------------------------------------------------------- checks */

static void check(int condition, const char *what)
{
    if (!condition) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

/* The single value of a field, or NULL. */
static const CTYGLValue *value_of(const CTYGLDict *dict, const char *key)
{
    return ctygl_dict_value(dict, key);
}

static void check_text(const CTYGLDict *dict, const char *key, const char *expected)
{
    const CTYGLValue *value = value_of(dict, key);

    if (!value || !ctygl_is_string(value)) {
        printf("FAIL: %s is not a string\n", key);
        failures++;
        return;
    }

    if (!ctygl_string_equals(ctygl_value_text(value), expected)) {
        printf("FAIL: %s is \"" CTYGL_STR_FMT "\", expected \"%s\"\n", key,
               CTYGL_STR_ARG(ctygl_value_text(value)), expected);
        failures++;
    }
}

static void check_int(const CTYGLDict *dict, const char *key, int64_t expected)
{
    const CTYGLValue *value = value_of(dict, key);

    if (!value || !ctygl_is_number(value) || !ctygl_value_number(value)->is_integer) {
        printf("FAIL: %s is not an exact integer\n", key);
        failures++;
        return;
    }

    if (ctygl_value_int(value, 0) != expected) {
        printf("FAIL: %s is %lld, expected %lld\n", key,
               (long long)ctygl_value_int(value, 0), (long long)expected);
        failures++;
    }
}

static void check_real(const CTYGLDict *dict, const char *key, double expected)
{
    const CTYGLValue *value = value_of(dict, key);
    double got;
    double tolerance;

    if (!value || !ctygl_is_number(value)) {
        printf("FAIL: %s is not a number\n", key);
        failures++;
        return;
    }

    got = ctygl_value_double(value, 0.0);
    tolerance = (expected < 0 ? -expected : expected) * 1e-12;
    if (got - expected > tolerance || expected - got > tolerance) {
        printf("FAIL: %s is %g, expected %g\n", key, got, expected);
        failures++;
    }
}

/* ------------------------------------------------------------- documents */

static void check_users(const CTYGLDict *root)
{
    const CTYGLTuple *date = ctygl_dict_find_cstr(root, "Metadata");
    const CTYGLValue *users = value_of(root, "Users");
    const CTYGLDict *metadata;
    const CTYGLList *list;
    const CTYGLDict *john;
    const CTYGLValue *weight;
    const CTYGLValue *remark;
    const CTYGLTuple *duration;
    const CTYGLValue *scores;

    check_text(root, "Record title", "Users that visited us on this beautiful day");

    check(date && date->count == 1, "Metadata holds one value");
    metadata = ctygl_value_dict(ctygl_tuple_at(date, 0));
    check(metadata != NULL, "Metadata is a dictionary");

    date = ctygl_dict_find_cstr(metadata, "Date");
    check(date && date->count == 4, "Date is a tuple of four values");
    if (date && date->count == 4) {
        check(ctygl_string_equals(ctygl_value_text(ctygl_tuple_at(date, 0)), "YMD"),
              "Date starts with the YMD format");
        check(ctygl_value_int(ctygl_tuple_at(date, 1), 0) == 2025, "Date year is 2025");
        check(ctygl_value_int(ctygl_tuple_at(date, 3), 0) == 14, "Date day is 14");
    }

    check(users && ctygl_is_list(users), "Users is a list");
    list = ctygl_value_list(users);
    check(list && ctygl_list_count(list) == 2, "Users holds two entries");
    if (!list || ctygl_list_count(list) != 2)
        return;

    john = ctygl_value_dict(ctygl_tuple_at(ctygl_list_at(list, 0), 0));
    check(john != NULL, "the first user is a dictionary");
    if (!john)
        return;

    check_text(john, "Name", "John Smith");
    check_real(john, "Math result", 6.02e23);

    weight = value_of(john, "Weight");
    check(weight && ctygl_is_number(weight), "Weight is a number");
    if (weight && ctygl_is_number(weight)) {
        check(ctygl_value_int(weight, 0) == 75, "Weight is 75");
        check(ctygl_string_equals(ctygl_value_number(weight)->suffix, "kg"),
              "Weight is in kg");
    }

    duration = ctygl_dict_find_cstr(john, "Duration");
    check(duration && duration->count == 3, "Duration has three parts");
    if (duration && duration->count == 3) {
        check(ctygl_value_int(ctygl_tuple_at(duration, 1), 0) == 6, "Duration has 6 minutes");
        check(ctygl_string_equals(ctygl_value_number(ctygl_tuple_at(duration, 1))->suffix,
                                  "min"),
              "the minutes carry the min unit");
    }

    scores = value_of(john, "Scores");
    check(scores && ctygl_is_list(scores), "Scores is a list");
    if (scores && ctygl_is_list(scores)) {
        const CTYGLList *values = ctygl_value_list(scores);

        check(ctygl_list_count(values) == 3, "Scores holds three values");
        if (ctygl_list_count(values) == 3)
            check(ctygl_value_double(ctygl_tuple_at(ctygl_list_at(values, 0), 0), 0.0) == 9.8,
                  "the first score is 9.8");
    }

    remark = value_of(john, "Remark");
    check(remark && ctygl_is_string(remark), "Remark is a string");
    if (remark && ctygl_is_string(remark))
        check(ctygl_string_equals(ctygl_value_text(remark),
                                  "Was fun.\nWould do it again."),
              "Remark keeps both of its lines");
}

static void check_features(const CTYGLDict *root)
{
    const CTYGLValue *value;
    const CTYGLDict *numbers = ctygl_value_dict(value_of(root, "Numbers"));
    const CTYGLDict *strings = ctygl_value_dict(value_of(root, "Strings"));
    const CTYGLDict *tuples = ctygl_value_dict(value_of(root, "Tuples"));
    const CTYGLDict *raw = ctygl_value_dict(value_of(root, "Raw"));
    const CTYGLDict *comments = ctygl_value_dict(value_of(root, "Comments"));
    const CTYGLDict *user = ctygl_value_dict(value_of(root, "User"));
    const CTYGLTuple *tuple;

    check(numbers && strings && tuples && raw && comments && user,
          "every section is a dictionary");
    if (!numbers || !strings || !tuples || !raw || !comments || !user)
        return;

    check_int(numbers, "Plain", 1000000);
    check_int(numbers, "Negative", -42);
    check_int(numbers, "Signed", 7);
    check_real(numbers, "Fraction", 3.14);
    check_real(numbers, "Science", 6.02e23);
    check_int(numbers, "Binary", 0x2C5);
    check_int(numbers, "Binary exponent", 512);
    check_int(numbers, "Octal", 493);
    check_int(numbers, "Hexadecimal", 255);
    check_int(numbers, "Small", 1);
    check_real(numbers, "United", 5.5);
    check(ctygl_string_equals(ctygl_value_number(value_of(numbers, "United"))->suffix, "km"),
          "5.5km is in km");

    check_text(strings, "Simple", "AB+");
    check_text(strings, "Quoted", "John said \"Hello world!\"");
    check_text(strings, "Apostrophes", "a \"quoted\" word");
    check_text(strings, "Escaped", "tab\there\nand a line");
    check_text(strings, "Unicode", "\xC3\xA9\xF0\x9F\x98\x80");
    check_text(strings, "Hash inside", "not#a#comment");

    tuple = ctygl_dict_find_cstr(comments, "Glued");
    check(tuple && tuple->count == 2, "a glued comment is a space");
    tuple = ctygl_dict_find_cstr(comments, "Nested");
    check(tuple && tuple->count == 2, "nested parentheses stay in the comment");
    tuple = ctygl_dict_find_cstr(comments, "Spanning");
    check(tuple && tuple->count == 2, "a multiline comment continues the tuple");
    check(ctygl_dict_find_cstr(comments, "Weight") != NULL, "a comment is trimmed off a name");
    check(ctygl_dict_find_cstr(comments, "Mass of Earth") != NULL,
          "a comment inside a name collapses into one space");
    check(ctygl_dict_count(comments) == 5, "a comment line holds no field");

    tuple = ctygl_dict_find_cstr(tuples, "Color");
    check(tuple && tuple->count == 4, "Color is a tuple of four values");
    tuple = ctygl_dict_find_cstr(tuples, "Empty");
    check(tuple && tuple->count == 0, "Empty holds no values");
    tuple = ctygl_dict_find_cstr(tuples, "Multiline");
    check(tuple && tuple->count == 5, "the continued tuple holds five values");
    if (tuple && tuple->count == 5)
        check(ctygl_value_int(ctygl_tuple_at(tuple, 3), 0) == 4, "0b1_+2 is 4");

    check_text(raw, "Inline",
               "Enjoyed the scenic route.\nPlanning to bring friends next time.");
    check_text(raw, "On its own line", "First line.\nSecond line.");

    /* The two User dictionaries and their two Status dictionaries are merged. */
    check_text(user, "Name", "John");
    check_text(user, "Quote", "I'm the best!");
    value = value_of(user, "Status");
    check(value && ctygl_is_dict(value), "Status survives the merge as a dictionary");
    if (value && ctygl_is_dict(value)) {
        const CTYGLDict *status = ctygl_value_dict(value);

        check_int(status, "Attempts", 3);
        tuple = ctygl_dict_find_cstr(status, "Playtime");
        check(tuple && tuple->count == 2, "Playtime keeps both of its parts");
    }
}

/* Parses a file and hands the root to a checker. */
static void run(const char *directory, const char *name, void (*checker)(const CTYGLDict *))
{
    char path[512];
    CTYGLError error;
    CTYGLDocument *document;

    snprintf(path, sizeof(path), "%s/tests/data/%s", directory, name);
    document = ctygl_parse_file(path, NULL, &error);

    if (!document) {
        printf("FAIL: %s:%u:%u: %s (%s)\n", path, error.line, error.column, error.message,
               ctygl_status_string(error.status));
        failures++;
        return;
    }

    checker(ctygl_document_root(document));
    ctygl_document_free(document);
}

int main(void)
{
    const char *directory = getenv("srcdir");

    if (!directory || !*directory)
        directory = ".";

    run(directory, "users.tygl", check_users);
    run(directory, "features.tygl", check_features);

    if (failures)
        printf("%d check(s) failed\n", failures);
    else
        printf("all checks passed\n");

    return failures ? 1 : 0;
}
