#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Host test of PointerMap (app/src/dev/idroid/panel/PointerMap.java): a pointer received by
# this view must cross the whole external display, not only the part of this view that the
# display's rectangle covers. Needs a JDK; skips where there is none (the device).
#   scripts/test-host.sh   (or: sh tests/host/pointermaptest.sh)
set -eu
cd "$(dirname "$0")/../.."
if ! command -v javac >/dev/null 2>&1 || ! command -v java >/dev/null 2>&1; then
  echo "pointermaptest: no javac/java, skipped"
  exit 0
fi
classes=$(mktemp -d)
trap 'rm -rf "$classes"' EXIT INT TERM
javac --release 8 -Xlint:-options -d "$classes" \
  app/src/dev/idroid/panel/PointerMap.java tests/host/PointerMapTest.java
java -cp "$classes" dev.idroid.panel.PointerMapTest
