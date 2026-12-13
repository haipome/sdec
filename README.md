# sdec

sdec is a **s**imple **dec**imal: fixed-point on int64, in C. Two files (`sdec.h`, `sdec.c`), libc only. Made for exchanges and ledgers: exact amounts and prices, controlled rounding, a few nanoseconds per operation.

```c
dec_t price, amount, quote;
dec_from_str(&price, "50000.12", 2, DEC_ROUND_DOWN);
dec_from_str(&amount, "1.234567", 6, DEC_ROUND_DOWN);
dec_mul(&quote, price, amount, 8, DEC_ROUND_DOWN);     /* 61728.49814804 */
printf("quote %s\n", dec_str(quote, false));
```

## Design

- **Value = `coef / 10^scale`**, `scale` in 0..18.
- **Plain value type.** `dec_t` is two int64, 16 bytes, no pointers, no malloc. Copy it, embed it, store or send it as is (host byte order).
- **Why `scale` is int64: alignment.** `coef` makes the struct 8-byte aligned, so a 32-bit `scale` would still take 16 bytes, 4 of them padding with undefined content. With int64 every byte is defined, so `memcmp`, hashing and storing raw bytes are safe.
- **add/sub are exact**; the result scale is the larger of the two.
- **mul/div/rescale** take the result scale and a rounding mode from the caller. Intermediates are 128-bit, so they never overflow.
- **Errors:** functions return 0 (or a length) on success and a negative `DEC_E*` code on failure; `dec_from_str` returns 1 when it had to round. The output is left untouched on failure.
- **Strings keep the scale:** `"1.50"` reads as `{150, 2}` and writes back as `"1.50"`.
- **Thread safe:** no global state.

Requires GCC or Clang (`__int128`, `__builtin_*_overflow`). Usable from C++. On x86_64 the 128/64 division is one `divq`; elsewhere, or with `-DDEC_PLAIN_C`, plain C with the same results.

## Range

| scale | max ≈ | typical use |
|---|---|---|
| 0 | 9.22 × 10^18 | counts |
| 2 | 9.22 × 10^16 | fiat |
| 8 | 9.22 × 10^10 | crypto amounts, prices |
| 18 | 9.22 | rates |

Results out of range return `DEC_EOVERFLOW`. Check the limit when you choose each asset's scale.

## API

```c
dec_t fee = DEC_INIT(2, 3);                         /* 0.002, static init */
int dec_make(dec_t *r, int64_t coef, int scale);
int dec_valid(dec_t a);                             /* scale in 0..18? */

int dec_add(dec_t *r, dec_t a, dec_t b);            /* exact */
int dec_sub(dec_t *r, dec_t a, dec_t b);            /* exact */
int dec_mul(dec_t *r, dec_t a, dec_t b, int scale, int round);
int dec_div(dec_t *r, dec_t a, dec_t b, int scale, int round);
int dec_rescale(dec_t *r, dec_t a, int scale, int round);

int dec_cmp(dec_t a, dec_t b);                      /* by value: 1.5 == 1.50 */
int dec_sign(dec_t a);
int dec_is_zero(dec_t a);
dec_t dec_normalize(dec_t a);                       /* 1.500 -> 1.5 */

int dec_from_str(dec_t *r, const char *s, int scale, int round);
int dec_from_strn(dec_t *r, const char *s, size_t len, int scale, int round);
int dec_from_str_auto(dec_t *r, const char *s);    /* scale as written, exact */
int dec_from_strn_auto(dec_t *r, const char *s, size_t len);
int dec_to_str(char *buf, size_t size, dec_t a, bool trim); /* DEC_STR_SIZE (24) fits any value */
const char *dec_str(dec_t a, bool trim);            /* for logs, see below */
const char *dec_strerror(int err);
```

`dec_add`, `dec_sub` and `dec_cmp` are inline when both scales are equal.

**Validation.** Check a `dec_t` read from a file, the network or shared memory with `dec_valid()`. `dec_mul`, `dec_div`, `dec_rescale` and `dec_to_str` return `DEC_EINVAL` on a bad scale; the same-scale inline `dec_add`/`dec_sub`/`dec_cmp` and `dec_normalize` do not check it (their result is then meaningless, but memory safe).

**Strings.** Format `[+-]digits[.digits]`, no exponent, no spaces; `.5` and `5.` are accepted. Too large for int64: `DEC_EOVERFLOW`.
The result has the scale given: missing decimals are zeros, extra ones are rounded off with `round`, usually `DEC_ROUND_DOWN`. With scale 2, `"1.5"` → `1.50`, and `"1.239"` → `1.23` (DOWN) or `1.24` (HALF_UP). It returns 1 when a nonzero decimal was rounded off (`"1.239"`, not `"1.2300"`), so input with more decimals than allowed can be rejected with `rc == 1`.
`dec_from_str_auto` is for strings whose scale is not known in advance (config, generic logs): the scale is the number of decimals written (`"1.50"` → `{150, 2}`), and it never rounds. Trailing zeros are dropped only as far as needed to fit. A nonzero decimal past the 18th is `DEC_EPRECISION`.
`dec_to_str` and `dec_str` write exactly `scale` decimals when `trim` is false (`"1.5000"`), so `dec_from_str` with that scale, or `dec_from_str_auto`, reads it back unchanged; with `trim` true they drop trailing zeros and a bare dot (`"1.5000"` → `"1.5"`, `"2.00"` → `"2"`).

**`dec_str`** returns a thread-local buffer from a ring of `DEC_STR_RING` (8), so up to 8 calls can be arguments of one `printf`. Copy the string if it must last longer. A bad scale gives `"(invalid)"`.

## Rounding

| mode | meaning | 0.125 → 2 | -0.125 → 2 | 0.135 → 2 |
|---|---|---|---|---|
| `DEC_ROUND_DOWN` | toward zero | 0.12 | -0.12 | 0.13 |
| `DEC_ROUND_UP` | away from zero | 0.13 | -0.13 | 0.14 |
| `DEC_ROUND_HALF_UP` | nearest, ties away from zero | 0.13 | -0.13 | 0.14 |
| `DEC_ROUND_HALF_EVEN` | nearest, ties to even | 0.12 | -0.12 | 0.14 |

Typical exchange use: freeze funds for an order rounding `UP`, so the frozen amount always covers it; compute trade value and fees rounding `DOWN`, and settle both sides on the same truncated value.

## Errors

| code | value | meaning |
|---|---|---|
| `DEC_OK` | 0 | success |
| `DEC_EOVERFLOW` | -1 | result does not fit in int64 |
| `DEC_EDIVZERO` | -2 | division by zero |
| `DEC_EINVAL` | -3 | bad scale, rounding mode or string |
| `DEC_EPRECISION` | -4 | `dec_from_str_auto`: nonzero decimals past the 18th |
| `DEC_ESIZE` | -5 | buffer too small |

## Build and test

```
make            # libsdec.a; or copy sdec.h and sdec.c into your project
make test       # everything under ASan/UBSan, dec_str also under TSan
make bench
```

- `test/test_sdec.c`: every function, rounding mode and error, with hand-computed results.
- `test/test_ref.c`: random inputs checked against `test/ref_dec.c`, the plain implementation before optimization: results, error codes, untouched outputs, mutated strings. 3M rounds, plus 1M on the `DEC_PLAIN_C` path.
- `test/test_str.c`: the `dec_str` ring, and 8 threads at once.
- `test/gen_pow10.py`: generates and verifies the reciprocal table used to divide by 10^k.

## Performance

Intel Xeon 2.30GHz (cloud VM), GCC -O2, per operation:

| operation | time |
|---|---|
| add, same scale | 1.0 ns |
| cmp, same scale | 1.0 ns |
| add, scales 2 and 6 | 2.2 ns |
| mul price(2) × amount(6) → 8, exact | 2.9 ns |
| mul quote(8) × rate(4) → 8, UP | 4.6 ns |
| div quote(8) / amount(6) → 2 | 4.4 ns |
| div quote(8) / amount(6) → 8 | 7.2 ns |
| rescale 8 → 2 | 2.9 ns |
| to_str (8 decimals) | 12.9 ns |
| from_str (8 decimals) | 18.1 ns |

## Why not double or arbitrary precision

- **double** cannot hold 0.1 exactly; errors pile up in sums and reconciliation.
- **GMP, mpdecimal and the like** are exact but allocate, are much slower, and their values cannot be stored or sent as is.
- **sdec**: the precision of an amount or price is fixed by the business anyway (a few decimals per asset). int64 with 0..18 decimals is enough, and buys a value type and nanosecond speed.

## License

MIT, see [LICENSE](LICENSE).
