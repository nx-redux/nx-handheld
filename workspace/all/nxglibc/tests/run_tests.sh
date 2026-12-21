#!/bin/sh
# Host-side unit tests for nxglibc/. No cross toolchain: the ELF files it
# patches are written by the test.
set -eu
cd "$(dirname "$0")"
# Compile and run on separate lines: set -e ignores a failure on the left of &&, so a test that
# fails to compile would otherwise be skipped silently.
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_nxglibc test_nxglibc.c
/tmp/nx_test_nxglibc
