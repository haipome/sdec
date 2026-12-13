# sdec

int64 上的定点小数，C 语言，两个文件（`sdec.h`、`sdec.c`），只依赖 libc。给交易所、记账这类场景用：金额和价格要精确，舍入要可控，又要快。

```c
dec_t price, amount, quote;
dec_from_str(&price, "50000.12");
dec_from_str(&amount, "1.234567");
dec_mul(&quote, price, amount, 8, DEC_ROUND_DOWN);     /* 61728.49814804 */
printf("quote %s\n", dec_str(quote));
```

## 特点

- **值类型：** `dec_t` 是两个 int64（系数 `coef` 和小数位数 `scale`），16 字节，没有指针，不分配内存，可以直接复制、嵌进结构体、原样存盘或发送。
- **数值：** 值等于 `coef / 10^scale`，`scale` 取 0 到 18。
- **加减精确：** 结果的小数位数取两边较大的那个。
- **乘除和改精度：** 由调用方指定结果的小数位数和舍入方式，中间结果用 128 位计算，不会因为中间溢出而出错。
- **出错不改输出：** 所有函数成功返回 0（转字符串返回长度），失败返回负的错误码，输出参数保持原样。溢出、除零、非法参数都会报出来，不会静默回绕（例外是 scale 不合法时的少数函数，见下面 `dec_valid()`）。
- **字符串往返保留精度：** `"1.50"` 读进来是 `{150, 2}`，写出去还是 `"1.50"`。
- **线程安全：** 没有全局状态；`dec_str` 用的是线程局部缓冲区。
- **快：** 常用运算都在几纳秒（见下面的性能）。

需要 GCC 或 Clang（用到 `__int128` 和 `__builtin_*_overflow`）。在 x86_64 上，128 位除以 64 位用一条 `divq` 指令；其它平台，或者定义了 `DEC_PLAIN_C` 时，走纯 C 实现，结果相同。头文件可以在 C++ 里用。

## 范围

`coef` 是 int64，所以能表示的最大值取决于小数位数：

| scale | 最大值约为 | 例子 |
|---|---|---|
| 0 | 9.22 × 10^18 | 整数计数 |
| 2 | 9.22 × 10^16 | 法币金额 |
| 8 | 9.22 × 10^10（922 亿） | 加密货币数量、价格 |
| 18 | 9.22 | 费率这类很小的数 |

超出范围的结果返回 `DEC_EOVERFLOW`。选每种资产的精度时要算一下上限够不够用。

## 用法

直接把 `sdec.h`、`sdec.c` 拷进项目，或者编译成静态库：

```
make            # libsdec.a
```

### 构造和读取

```c
dec_t fee = DEC_INIT(2, 3);                 /* 0.002，静态初始化 */
dec_t a;
dec_make(&a, 150, 2);                       /* 1.50；scale 不在 0..18 时返回 DEC_EINVAL */
dec_from_str(&a, "-0.005");                 /* {-5, 3} */
dec_from_strn(&a, buf, len);                /* 不要求 NUL 结尾 */
```

字符串格式是 `[+-]数字[.数字]`：不支持指数、不支持空格，`.5`、`5.` 可以。整数部分和小数部分合起来超过 int64 返回 `DEC_EOVERFLOW`；小数超过 18 位返回 `DEC_EPRECISION`（末尾多出来的 0 不算，`"1.0000000000000000000"` 读成 scale 18）。

从文件、网络、共享内存读进来的 `dec_t`，先用 `dec_valid()` 检查 scale 是否合法。`dec_mul`、`dec_div`、`dec_rescale`、`dec_to_str` 遇到不合法的 scale 返回 `DEC_EINVAL`；`dec_add`、`dec_sub`、`dec_cmp` 在两边 scale 相同时（内联快速路径）和 `dec_normalize` 为了速度不检查，结果没有意义，但不会越界访问内存。

### 运算

```c
int dec_add(dec_t *r, dec_t a, dec_t b);                        /* 精确 */
int dec_sub(dec_t *r, dec_t a, dec_t b);                        /* 精确 */
int dec_mul(dec_t *r, dec_t a, dec_t b, int scale, int round);
int dec_div(dec_t *r, dec_t a, dec_t b, int scale, int round);
int dec_rescale(dec_t *r, dec_t a, int scale, int round);       /* 改小数位数 */

int dec_cmp(dec_t a, dec_t b);          /* 按数值比较：1.5 == 1.50，返回 -1、0、1 */
int dec_sign(dec_t a);
int dec_is_zero(dec_t a);
dec_t dec_normalize(dec_t a);           /* 去掉末尾的 0：1.500 -> 1.5 */
```

`dec_add`、`dec_sub`、`dec_cmp` 在两边小数位数相同时是内联的快速路径。

### 舍入

| 模式 | 含义 | 0.125 → 2 位 | -0.125 → 2 位 | 0.135 → 2 位 |
|---|---|---|---|---|
| `DEC_ROUND_DOWN` | 向零截断 | 0.12 | -0.12 | 0.13 |
| `DEC_ROUND_UP` | 远离零进位 | 0.13 | -0.13 | 0.14 |
| `DEC_ROUND_HALF_UP` | 四舍五入，0.5 远离零 | 0.13 | -0.13 | 0.14 |
| `DEC_ROUND_HALF_EVEN` | 四舍六入五成双（银行家舍入） | 0.12 | -0.12 | 0.14 |

交易所里的常见用法（exchange_server 就是这样）：下单冻结的金额向上进位（`UP`），保证冻结的够付；成交额和手续费向下截断（`DOWN`），两边按同一个截断后的成交额结算。

### 转字符串

```c
char buf[DEC_STR_SIZE];                         /* 24 字节，够放任何 dec_t */
int len = dec_to_str(buf, sizeof(buf), a);      /* 总是写出 scale 位小数；缓冲区不够返回 DEC_ESIZE */

log_info("price %s amount %s", dec_str(price), dec_str(amount));
```

`dec_str` 返回线程局部缓冲区里的字符串，每个线程有 `DEC_STR_RING`（8）个缓冲区轮流使用，所以一次 printf 的参数里可以调用最多 8 次。第 9 次会覆盖第 1 次的结果，需要长期保存的字符串要自己复制。scale 不合法时返回 `"(invalid)"`。

### 错误码

| 错误码 | 值 | 含义 |
|---|---|---|
| `DEC_OK` | 0 | 成功 |
| `DEC_EOVERFLOW` | -1 | 结果超出 int64 |
| `DEC_EDIVZERO` | -2 | 除数为 0 |
| `DEC_EINVAL` | -3 | 参数不合法（scale、舍入模式），或者字符串格式不对 |
| `DEC_EPRECISION` | -4 | 字符串的小数超过 18 位（末尾的 0 不算） |
| `DEC_ESIZE` | -5 | 缓冲区太小 |

`dec_strerror(err)` 返回错误码对应的文字说明。

## 测试

```
make test
```

都在 ASan 和 UBSan 下跑：

- **`test/test_sdec.c`：** 每个函数、每种舍入方式、每种错误，期望值都是手算的；也检查了出错时输出参数不变。
- **`test/test_ref.c`：** 随机输入，和 `test/ref_dec.c` 逐项对拍，比较结果、错误码、出错时的输出，包括随机变形的字符串。`ref_dec.c` 是优化之前的朴素实现。默认路径跑 300 万轮（约 2400 万项检查）；`DEC_PLAIN_C` 纯 C 路径再跑 100 万轮。
- **`test/test_str.c`：** `dec_str` 的缓冲区轮换，以及 8 个线程同时调用；另外在 TSan 下跑一遍。
- **`test/gen_pow10.py`：** 生成 `sdec.c` 里除以 10^k 用的倒数表，并和真正的除法对照验证。

## 性能

```
make bench
```

Intel Xeon 2.30GHz（云主机），GCC，-O2，每次运算的耗时：

| 运算 | 耗时 |
|---|---|
| 加法，小数位数相同 | 1.0 ns |
| 比较，小数位数相同 | 1.0 ns |
| 加法，小数位数 2 和 6 | 2.2 ns |
| 乘法 价格(2) × 数量(6) → 8 位，精确 | 2.9 ns |
| 乘法 成交额(8) × 费率(4) → 8 位，UP | 4.6 ns |
| 除法 成交额(8) / 数量(6) → 2 位 | 4.4 ns |
| 除法 成交额(8) / 数量(6) → 8 位 | 7.2 ns |
| 改精度 8 → 2 位 | 2.9 ns |
| 转字符串（8 位小数） | 12.9 ns |
| 从字符串读（8 位小数） | 18.1 ns |

## 为什么不用 double 或任意精度库

- **double：** 0.1 都表示不准，金额会出现 0.30000000000000004 这样的误差，累加和对账时问题更大。
- **任意精度库（GMP、mpdecimal 等）：** 精确，但要分配内存，比 int64 运算慢得多，值也不能直接存盘、发送。
- **sdec：** 金额和价格的精度在业务上本来就是固定的（每种资产几位小数），int64 加上 0 到 18 位小数足够用，换来值类型和纳秒级的速度。

## 来源

从 [exchange_server](https://github.com/haipome/exchange_server) 的 `utils/ut_dec` 拆出来，作为独立的库。撮合引擎的余额、订单、成交都用它计算。

## 许可证

MIT，见 [LICENSE](LICENSE)。
