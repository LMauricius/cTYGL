# Known issues: parser behind the TYGL specification

The `TYGL-spec` submodule moved from `00d2ad8` to `4a11cac`. Comments, identifier
collapsing and comments inside identifiers are implemented. The rest of that update
is not yet supported by the parser.

- **Commas.** Fields and list items can be separated by `,`. A comma ends a tuple,
  and doubled, leading or trailing commas on a line are errors. `,` is not yet a
  special character, and `\,` is not a known escape sequence.
- **Empty tuples.** A blank tuple is now an error; an empty one is written as `-`,
  which must be the only value in its tuple. The parser still accepts `Key:` and
  reads `-` as a simple string. `\-` is not a known escape sequence.
  `tests/data/features.tygl` (`Empty:`) and `tests/test_errors.c` (`E:`) rely on
  the old rule.
- **Numbers.** `.5` and `-.25` are numbers now. A dot followed by a non-digit
  starts the suffix (`5.` is 5 with the suffix `.`). Prefixed numbers can have a
  fractional part (`0x1.8`). A prefix without digits (`0xg`) makes the whole value a
  simple string instead of a number error.
- **Line continuation.** A backslash right before the line end always ends the
  value before it, so `a\` followed by a newline must split there. Simple strings
  and suffixes still read it as an escape. Inside a normal string it must be an
  error.
