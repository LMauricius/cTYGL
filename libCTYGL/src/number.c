/* number.c - numbers with signs, bases, digit separators, exponents and units. */

#include "internal.h"

/* Powers of ten that a double holds exactly, for the common decimal case. */
static const double POWERS_OF_TEN[] = {
    1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
    1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};

#define POWERS_OF_TEN_COUNT ((int32_t)(sizeof(POWERS_OF_TEN) / sizeof(POWERS_OF_TEN[0])))

/* Value of a digit character in the given base, or -1 when it is not one. */
static int digit_value(char c, int base)
{
    int value;

    if (c >= '0' && c <= '9')
        value = c - '0';
    else if (c >= 'a' && c <= 'f')
        value = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F')
        value = c - 'A' + 10;
    else
        return -1;

    return value < base ? value : -1;
}

/*
 * Multiplies by base raised to exponent.
 * Small decimal exponents take the table, where both operands are exact and the
 * result is correctly rounded. Everything else is squared up, which is exact
 * for the binary bases and off by an ulp at worst for the rest.
 */
static double scale_by_power(double value, int base, int32_t exponent)
{
    double power = 1.0;
    double factor = (double)base;
    uint32_t remaining;

    if (base == 10 && exponent > -POWERS_OF_TEN_COUNT && exponent < POWERS_OF_TEN_COUNT)
        return exponent >= 0 ? value * POWERS_OF_TEN[exponent]
                             : value / POWERS_OF_TEN[-exponent];

    remaining = exponent >= 0 ? (uint32_t)exponent : (uint32_t)(-exponent);
    while (remaining) {
        if (remaining & 1)
            power *= factor;
        factor *= factor;
        remaining >>= 1;
    }

    return exponent >= 0 ? value * power : value / power;
}

int ctygl_scan_number(CTYGLParser *parser, CTYGLNumber *out)
{
    const char *start = parser->cursor;
    const char *c = start;
    const char *end = parser->end;
    int negative = 0;
    int base = 10;
    uint64_t mantissa = 0;
    uint64_t integer;
    double real = 0.0;
    int inexact = 0;   /* the mantissa no longer fits into 64 bits */
    int is_integer;
    int32_t exponent = 0;
    int32_t fraction_digits = 0;
    int32_t scale;
    int in_fraction = 0;
    int digits = 0;

    if (*c == '+' || *c == '-') {
        negative = *c == '-';
        c++;
    }

    /* A bare 0 is not an octal prefix, only 0o is. */
    if (c + 1 < end && *c == '0') {
        if (c[1] == 'x')
            base = 16;
        else if (c[1] == 'b')
            base = 2;
        else if (c[1] == 'o')
            base = 8;
        if (base != 10)
            c += 2;
    }

    /* Significand, with underscores separating groups of digits. */
    while (c < end) {
        int value;

        if (*c == '_') {
            /* An underscore before a sign introduces the exponent, one between
               digits is only spacing, anything else starts the suffix. */
            if (c + 1 < end && (c[1] == '+' || c[1] == '-'))
                break;
            if (c + 1 < end && digit_value(c[1], base) >= 0) {
                c++;
                continue;
            }
            break;
        }

        if (*c == '.') {
            if (in_fraction || c + 1 >= end || digit_value(c[1], base) < 0)
                break;
            in_fraction = 1;
            c++;
            continue;
        }

        value = digit_value(*c, base);
        if (value < 0)
            break;

        if (!inexact && mantissa <= (UINT64_MAX - (uint64_t)value) / (uint64_t)base)
            mantissa = mantissa * (uint64_t)base + (uint64_t)value;
        else
            inexact = 1;

        real = real * base + value;
        fraction_digits += in_fraction;
        digits++;
        c++;
    }

    if (!digits)
        return ctygl_fail(parser, CTYGL_ERROR_NUMBER, start, "number has no digits");

    /* Exponent: an underscore, a mandatory sign and decimal digits. */
    if (c + 1 < end && *c == '_' && (c[1] == '+' || c[1] == '-')) {
        int exponent_negative = c[1] == '-';
        int exponent_digits = 0;

        c += 2;
        while (c < end && ctygl_is_digit(*c)) {
            if (exponent < 1000000)
                exponent = exponent * 10 + (*c - '0');
            c++;
            exponent_digits++;
        }

        if (!exponent_digits)
            return ctygl_fail(parser, CTYGL_ERROR_NUMBER, c, "exponent has no digits");
        if (exponent_negative)
            exponent = -exponent;
    }

    /* The fraction digits shift the significand down in its own base. */
    scale = exponent - fraction_digits;

    integer = mantissa;
    is_integer = !inexact;
    while (is_integer && scale > 0) {
        if (integer > UINT64_MAX / (uint64_t)base)
            is_integer = 0;
        else {
            integer *= (uint64_t)base;
            scale--;
        }
    }
    while (is_integer && scale < 0) {
        if (integer % (uint64_t)base)
            is_integer = 0;
        else {
            integer /= (uint64_t)base;
            scale++;
        }
    }
    if (is_integer && integer > (uint64_t)INT64_MAX)
        is_integer = 0;

    out->base = (uint8_t)base;
    out->exponent = exponent;
    out->is_integer = (uint8_t)is_integer;
    out->integer = is_integer ? (negative ? -(int64_t)integer : (int64_t)integer) : 0;

    real = scale_by_power(real, base, exponent - fraction_digits);
    out->real = negative ? -real : real;

    out->suffix.data = NULL;
    out->suffix.size = 0;
    parser->cursor = c;

    /* Whatever follows the number without a separator is its unit. */
    if (c < end && ctygl_starts_text(*c))
        return ctygl_scan_simple(parser, &out->suffix);

    return 1;
}
