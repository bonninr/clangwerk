#!/bin/bash
# Build SQLite with Clang, FTLC and cwk, and compare what the programs print
# Usage: 32-sqlite.sh DIR
# Environment: CLANG (a C compiler), FTLC, CWK
clang=${CLANG:-clang} ftlc=${FTLC:-ftlc} cwk=${CWK:-cwk}; mkdir -p "$1" && cd "$1" || exit 1; bad=0
export CWK_CACHE=
if [ ! -f sqlite3.c ]; then
  zip=$(curl -sf https://sqlite.org/download.html | grep -oE '20[0-9]{2}/sqlite-amalgamation-[0-9]+\.zip' | head -1); echo "$zip"
  curl -sfO "https://sqlite.org/$zip" && python3 -I -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(".")' "${zip##*/}" || exit 1
  cp sqlite-amalgamation-*/*.[ch] .
fi
cp sqlite3.c original.c
F="${LEVEL:--O0} -w -DSQLITE_ENABLE_FTS5 -DSQLITE_ENABLE_RTREE -DSQLITE_ENABLE_MATH_FUNCTIONS -DSQLITE_THREADSAFE=1"
cat > test.sql <<'S'
CREATE TABLE t(id INTEGER PRIMARY KEY, a INT, b REAL, c TEXT);
WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n WHERE i < 200000)
  INSERT INTO t SELECT i, (i * 7919) % 10007, sqrt(i), printf('%05x-%d', i * 31, i % 97) FROM n;
CREATE INDEX t_a ON t(a, c);
SELECT count(*), sum(a), round(sum(b), 6), min(c), max(c) FROM t;
SELECT a % 10, count(*), group_concat(DISTINCT substr(c, 7)) FROM t WHERE a < 300 GROUP BY 1 ORDER BY 1;
SELECT id, a, rank() OVER (PARTITION BY a % 5 ORDER BY b DESC) r FROM t WHERE id < 40 ORDER BY id;
UPDATE t SET c = upper(c) WHERE a BETWEEN 100 AND 900; DELETE FROM t WHERE id % 3 = 0;
CREATE VIRTUAL TABLE f USING fts5(x); INSERT INTO f SELECT c || ' word' || (id % 50) FROM t WHERE id < 5000;
SELECT count(*) FROM f WHERE f MATCH 'word7 OR word8';
CREATE VIRTUAL TABLE r USING rtree(id, x0, x1, y0, y1); INSERT INTO r SELECT id, a, a + 5, b, b + 5 FROM t WHERE id < 9000;
SELECT count(*), sum(id) FROM r WHERE x0 > 100 AND x1 < 2000 AND y0 > 20;
SELECT json_group_array(json_object('id', id, 'b', round(b, 3))) FROM t WHERE id < 20;
SELECT sum(length(c)), count(DISTINCT a) FROM t; PRAGMA integrity_check;
S
ms(){ local t0=$(date +%s%N); "${@:2}" > log 2>&1; local c=$?; printf '%-34s %6d ms, exit %d\n' "$1" $((($(date +%s%N) - t0) / 1000000)) $c; [ $c = 0 ] || grep -m3 -iE 'error|undefined' log | cut -c1-200; return $c; }
same(){ ./"$1" :memory: < test.sql > "$1.txt" 2>&1; if [ -s clang.app.txt ] && cmp -s clang.app.txt "$1.txt"; then echo "  right: $(wc -c < "$1.txt") bytes of output"; else echo "  WRONG output"; diff clang.app.txt "$1.txt" | head -5; bad=1; fi; }
C(){ "$cwk" -objdir o -o cwk.app -- $F sqlite3.c shell.c -lm -ldl; }
rm -rf o *.app
ms "Clang" "$clang" $F -fuse-ld=mold -o clang.app sqlite3.c shell.c -lm -ldl -lpthread && same clang.app
command -v "$ftlc" > /dev/null && ms "FTLC" "$ftlc" $F -o ftlc.app sqlite3.c shell.c && same ftlc.app
bad=0 # only cwk decides
ms "cwk, from nothing" C && same cwk.app || bad=1
ms "cwk, nothing changed" C || bad=1
sed -i 's/^\(SQLITE_API const char \*sqlite3_libversion(void){\) return sqlite3_version; }/\1 return "edited"; }/' sqlite3.c; cmp -s sqlite3.c original.c && echo "no edit" && bad=1
for i in 1 2 3; do echo "/* $i */ static int cwk_unused$i;" >> sqlite3.c; ms "cwk, edit of sqlite3.c" C || bad=1; done
same cwk.app; echo "  version: $(echo 'SELECT sqlite_version();' | ./cwk.app)"
cp original.c sqlite3.c; echo >> shell.c; echo 'static int cwk_shell_unused;' >> shell.c; ms "cwk, edit of shell.c, one put back" C && same cwk.app || bad=1
echo "  version: $(echo 'SELECT sqlite_version();' | ./cwk.app)"
"$cwk" -stop -objdir o -- shell.c; exit $bad
