##############################################################################
# Host-runnable unit tests.  Standalone: doesn't need a configured build.
# Each test #includes the engine/driver source it exercises.
#
#   make test                  build and run all tests
#   make test SANITIZE=1       same, with AddressSanitizer + UBSan
#   make clean
#
# pc98-vertical-copy.c is a real-mode ELKS test that must be run by hand on
# PC-98 hardware; see the comment at the top of that file.
# Makefile.rules deliberately leaves this directory out of the normal build.
##############################################################################

# Own variable names: src/Makefile.rules exports LDFLAGS (and a config may set
# a cross CC), which must not leak into these host-only tests.
TEST_CC ?= cc
TEST_CFLAGS ?= -O1 -g
TEST_CFLAGS += -Wall -I../include -I../drivers -I../engine
TEST_LDFLAGS ?=
ifdef SANITIZE
TEST_CFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined
TEST_LDFLAGS += -fsanitize=address,undefined
endif

TESTS = wheel-driver-test region-test

.PHONY: all test clean
all: $(TESTS)

wheel-driver-test: wheel-driver-test.c ../drivers/mou_ser.c
region-test: region-test.c ../engine/devrgn.c ../engine/devclip2.c

$(TESTS):
	$(TEST_CC) $(TEST_CFLAGS) -o $@ $< $(TEST_LDFLAGS)

test: $(TESTS)
	@set -e; for t in $(TESTS); do echo "== $$t"; ./$$t; done

clean:
	rm -rf $(TESTS) *.dSYM
