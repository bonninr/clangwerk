#!/bin/bash
# Keeps a program for Windows instead of running it, as the CWK_RUN of the tests in bench/
#
# Usage: record.sh PROGRAM
# Environment: RECORD (output folder), NAME (of the test), REFERENCE (the Clang command to compare with)
#
# Each folder in RECORD gets the program of the normal Clang as ref.exe and those of cwk next to it.
set -euo pipefail
program=$1; [ -f "$program" ] || program=$program.exe
base=${1##*/}; last=$(find "$RECORD" -mindepth 1 -maxdepth 1 -name "$NAME-*" | sort | tail -1)
next() { local n=${last##*-}; last=$RECORD/$NAME-$(printf %03d $((10#${n:-0} + 1))); mkdir -p "$last"; }
case $base in
  ref) next; cp "$program" "$last/ref.exe" ;;
  app.o) next; cp "$program" "$last/edit.exe"; $REFERENCE -O0 -std=c++20 -w a.cc b.cc -o "$last/ref.exe"; cp a.cc "$last" ;; # 26-part-cases.py
  *) cp "$program" "$last/${base#app.}-$(find "$last" -name '*.exe' | wc -l).exe" ;;
esac
