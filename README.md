# cTYGL
A C parser implementation for the TYGL language - Tiny Generic Language

The specification is always updated at the repository: [LMauricius/TYGL-spec](https://github.com/LMauricius/TYGL-spec)

## Building

The library needs a C99 compiler and a POSIX file interface. Building from a git checkout also needs the autotools.

```sh
./autogen.sh     # only needed from a git checkout
./configure
make
make check
sudo make install
```

The installation provides the library, the header `CTYGL/ctygl.h` and a pkg-config file, so a program compiles with:

```sh
cc example.c $(pkg-config --cflags --libs ctygl)
```

## Using the library

A document is parsed in one call, read through plain accessors and released in one call.

```c
#include <CTYGL/ctygl.h>
#include <stdio.h>

int main(void)
{
    CTYGLError error;
    CTYGLDocument *document = ctygl_parse_file("users.tygl", NULL, &error);
    const CTYGLDict *root;
    const CTYGLValue *title;

    if (!document) {
        fprintf(stderr, "%u:%u: %s\n", error.line, error.column, error.message);
        return 1;
    }

    root = ctygl_document_root(document);
    title = ctygl_dict_value(root, "Record title");
    if (title && ctygl_is_string(title))
        printf(CTYGL_STR_FMT "\n", CTYGL_STR_ARG(ctygl_value_text(title)));

    ctygl_document_free(document);
    return 0;
}
```

`ctygl_parse_memory()` parses a buffer that you already hold. The document then points into that buffer, so it has to stay alive and unchanged until the document is released.

## Data model

Every field of a dictionary and every item of a list holds a tuple, which is a series of values. A tuple often holds a single value, and it may hold none at all.

```mermaid
graph TD
    Document --> Root["Root dictionary"]
    Root --> Field
    Field --> Name
    Field --> Tuple
    Tuple --> Value
    Value --> Dictionary
    Value --> List
    Value --> Number
    Value --> String
    List --> Item["Item tuple"]
    Item --> Value
    Dictionary --> Field
```

Simple, normal and raw strings are three syntaxes of the same value type, so `Format: rgb` and `Format: "rgb"` are read the same way.

A number carries everything the file said about it: the value as a `double`, the exact value as an `int64_t` when it is integral, the base it was written in, its exponent and its unit suffix.

```c
const CTYGLValue *weight = ctygl_dict_value(user, "Weight");
const CTYGLNumber *number = ctygl_value_number(weight);

if (number && ctygl_string_equals(number->suffix, "kg"))
    printf("%g kilograms\n", number->real);
```

Fields keep the order they had in the file, so a document can also be walked instead of searched:

```c
uint32_t i;

for (i = 0; i < ctygl_dict_count(root); i++) {
    const CTYGLField *field = ctygl_dict_at(root, i);

    printf(CTYGL_STR_FMT ": %u value(s)\n", CTYGL_STR_ARG(field->key), field->value.count);
}
```

## Strings

A `CTYGLString` is a pointer and a size, and it is not terminated by a null character. Most of them point straight into the source, which is what keeps parsing cheap. Print one with the `CTYGL_STR_FMT` and `CTYGL_STR_ARG` macros, compare it with `ctygl_string_equals()`, and use `ctygl_string_copy()` when a real C string is needed.

## Memory and allocators

A parse takes a handful of large blocks and nothing else: one for the file, a few for the arena that holds the tree, and a few for the stacks that are released as soon as parsing ends. Every block is requested from the allocator you pass, which receives the block size again when the block is freed, so pool and arena allocators fit without a wrapper.

```c
static void *pool_alloc(void *user_data, size_t size);
static void pool_free(void *user_data, void *pointer, size_t size);

CTYGLAllocator allocator = {pool_alloc, pool_free, &pool};
CTYGLDocument *document = ctygl_parse_file(path, &allocator, &error);
```

Passing `NULL` instead selects `malloc()` and `free()`. Releasing the document releases the whole tree with it, and every string and value it ever handed out becomes invalid at that moment.

## Errors

A failed parse reports the status, the message, the byte offset and the line and column of the offending character. The message is a static string and needs no freeing.

```c
if (!document)
    fprintf(stderr, "%s at %u:%u: %s\n", ctygl_status_string(error.status), error.line,
            error.column, error.message);
```

## Performance

The parser runs in one pass and builds the tree bottom up, so no node is ever revisited or reallocated. Strings that hold no escape sequences are not copied at all, dictionaries carry a hash for every field, and dictionaries above a dozen fields also carry an open addressing index. The accessors are inline and read the structures directly.

As a rough measure, a 15 MB document parses in about 60 ms on a desktop machine, and a lookup in a dictionary of 120000 fields takes about 50 ns including the hashing of the key. Counts are 32 bit, so a single dictionary, list or tuple holds up to about four billion entries.

## Relation to the specification

The specification leaves a few details open, and the parser resolves them as follows.

- A backslash escapes itself. The specification does not list `\\`, which would leave no way to write a backslash.
- Tabs count as whitespace wherever spaces do. They separate the values of a tuple and are trimmed around field names.
- `#` starts a comment only where a value or a field name may start. Anywhere else it is an ordinary character, so `Blood type: A#1` holds the text `A#1`.
- A closing `}` or `]` may follow a value without a space before it. Every other pair of values in a tuple needs its separating space.
- A raw string measures its lines against the indentation of the line that opens it, and a line of whitespace alone is an empty line of the string.
