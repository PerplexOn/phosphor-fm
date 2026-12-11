#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Build Phosphor FM for the FM-1: build/phosphor.fwsc. Needs JIELI_TOOLCHAIN and AC79_SDK (see BUILDING.md).
set -e
cd "$(dirname "$0")"
exec python3 tools/build.py "$@"
