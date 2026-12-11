#!/bin/sh
# host simulator build; strict warnings
set -e
cd "$(dirname "$0")"
${CC:-clang} ${CFLAGS:--O2 -g} -std=gnu99 -Wall -Wextra -Wshadow -Wdouble-promotion -Werror -fno-builtin \
    -Wno-error=unused-function -I../app -o sim sim.c ../app/pf_core.c ../app/pf_splash.c ../app/pf_synth.c ../app/pl_gfx.c -lm
