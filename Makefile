# sdec: simple decimal, fixed-point on int64.
#   make            libsdec.a
#   make test       all the tests, under ASan/UBSan; the random tests also
#                   with the plain C path (DEC_PLAIN_C), dec_str under TSan.
#                   Needs python3.
#   make bench      timings
#   make bench-mpdec  the same timings with mpdecimal (needs libmpdec)
#   make clean
CC      ?= cc
CFLAGS  ?= -O2
WARN    := -std=gnu11 -Wall -Wextra -Wno-unused-parameter
SAN     := -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all

TESTS   := test/test_sdec test/test_ref test/test_ref_plain test/test_str test/test_str_tsan \
           test/test_sdec128 test/gen128 test/gen128_plain

.PHONY: all test bench bench-mpdec clean

all: libsdec.a

sdec.o: sdec.c sdec.h
	$(CC) $(WARN) $(CFLAGS) -c sdec.c -o $@

libsdec.a: sdec.o
	ar rcs $@ $^

test: $(TESTS)
	./test/test_sdec
	./test/test_ref 3000000
	./test/test_ref_plain 1000000
	./test/test_str
	./test/test_str_tsan
	./test/test_sdec128
	./test/gen128 1000000 | python3 -I test/check128.py
	./test/gen128_plain 300000 | python3 -I test/check128.py
	python3 -I test/gen_pow10.py > /dev/null

test/test_sdec: test/test_sdec.c sdec.c sdec.h
	$(CC) $(WARN) $(SAN) -I. sdec.c test/test_sdec.c -o $@

test/test_ref: test/test_ref.c test/ref_dec.c test/ref_dec.h sdec.c sdec.h
	$(CC) $(WARN) $(SAN) -I. -Itest sdec.c test/ref_dec.c test/test_ref.c -o $@

test/test_ref_plain: test/test_ref.c test/ref_dec.c test/ref_dec.h sdec.c sdec.h
	$(CC) $(WARN) $(SAN) -DDEC_PLAIN_C -I. -Itest sdec.c test/ref_dec.c test/test_ref.c -o $@

test/test_sdec128: test/test_sdec128.c sdec.c sdec.h
	$(CC) $(WARN) $(SAN) -I. sdec.c test/test_sdec128.c -o $@

test/gen128: test/gen128.c sdec.c sdec.h
	$(CC) $(WARN) $(SAN) -I. test/gen128.c -o $@

test/gen128_plain: test/gen128.c sdec.c sdec.h
	$(CC) $(WARN) $(SAN) -DDEC_PLAIN_C -I. test/gen128.c -o $@

test/test_str: test/test_str.c sdec.c sdec.h
	$(CC) $(WARN) $(SAN) -I. sdec.c test/test_str.c -lpthread -o $@

test/test_str_tsan: test/test_str.c sdec.c sdec.h
	$(CC) $(WARN) -O1 -g -fsanitize=thread -I. sdec.c test/test_str.c -lpthread -o $@

bench: test/bench
	./test/bench

test/bench: test/bench.c sdec.c sdec.h
	$(CC) $(WARN) -O2 -I. sdec.c test/bench.c -o $@

bench-mpdec: test/bench_mpdec
	./test/bench_mpdec

test/bench_mpdec: test/bench_mpdec.c sdec.c sdec.h
	$(CC) $(WARN) -O2 -I. sdec.c test/bench_mpdec.c -lmpdec -lm -o $@

clean:
	rm -f sdec.o libsdec.a $(TESTS) test/bench test/bench_mpdec
