#!/bin/bash
# Test C programs and C files in C++ programs
# Environment: CWK, CLANG
cwk=${CWK:-cwk} clang=${CLANG:-clang++}; d=$(mktemp -d); cd "$d" || exit 1; bad=0
export CWK_CACHE=
is(){ if [ "$2" = "$3" ]; then echo "right: $1"; else echo "WRONG: $1: '$2' instead of '$3'"; bad=1; fi; }
# Names that are keywords in C++, a tentative definition, a call count in a static inline function, a conversion from void *
cat > c.h <<'C'
#ifndef C_H
#define C_H
#include <stdlib.h>
struct point { int class, new; };
static inline int count(void) { static int n; return ++n; }
#ifdef __cplusplus
extern "C" {
#endif
int area(struct point *p);
int total(void);
#ifdef __cplusplus
}
#endif
#endif
C
cat > cpp.h <<'C'
extern "C" int total(void);
extern "C" int sum(int, int);
C
printf '#include "c.h"\nint seen;\nint seen;\nint area(struct point *p) { int *k = malloc(sizeof *k); *k = p->class * p->new; seen++; count(); int r = *k; free(k); return r; }\n' > a.c
printf '#include "c.h"\nextern int seen;\nint sum(int a, int b);\nint sum(a, b) int a, b; { return a + b; }\nint total(void) { count(); return seen * 10 + count(); }\n' > b.c
printf '#include <stdio.h>\n#include "c.h"\nint main(void) { struct point p = { .new = 6, .class = 7 }; printf("%%d %%d %%ld\\n", area(&p), total(), __STDC_VERSION__); return 0; }\n' > main.c
printf '#include <iostream>\n#include "cpp.h"\nint main() { std::cout << sum(40, 2) << " " << total() << " " << __cplusplus << "\\n"; }\n' > main.cc
C(){ "$cwk" -objdir o1 -o app1 -- -Wno-deprecated-non-prototype -std=gnu99 -O0 main.c a.c b.c 2>&1 && ./app1; }
M(){ "$cwk" -objdir o2 -o app2 -- -Wno-deprecated-non-prototype -std=gnu99 -std=c++20 -O0 main.cc a.c b.c 2>&1 && ./app2; }
is "C program" "$(C)" "42 12 199901"
is "C++ program with C files" "$(M)" "42 2 202002"
is "no C++ library in a C program" "$( (readelf -d app1 || otool -L app1) 2> /dev/null | grep -c -e libstdc++ -e libc++)" 0
is "nothing to do, C" "$(C)" "42 12 199901"
is "nothing to do, both" "$(M)" "42 2 202002"
sed -i 's/seen \* 10/seen * 100/; s/a + b/a + b + 1/' b.c
is "edited, C" "$(C)" "42 102 199901"
is "edited, both" "$(M)" "43 2 202002"
sed -i 's/return ++n/return n += 3/' c.h
is "header edited, C" "$(C)" "42 106 199901"
is "header edited, both" "$(M)" "43 6 202002"
sed -i 's/a + b + 1/a +/' b.c
is "error reported, C" "$(C | grep -c 'b.c:4:.*error: expected expression')" 1
is "error reported, both" "$(M | grep -c 'b.c:4:.*error: expected expression')" 1
sed -i 's/return a +;/return a + b + 1;/' b.c
echo '#warning seen' >> b.c
is "no line about the main file of cwk" "$(C | grep -c cwk-main)$(M | grep -c cwk-main)" 00
sed -i '$d' b.c
is "corrected, C" "$(C)" "42 106 199901"
is "corrected, both" "$(M)" "43 6 202002"
"$cwk" -stop -objdir o1 -- main.c; "$cwk" -stop -objdir o2 -- main.cc a.c; sleep 0.3
is "servers ended" "$(ls o1/cwk.sock o2/cwk.sock o2/c/cwk.sock 2>/dev/null | wc -l | tr -d ' ')" 0
sed -i 's/{ .new = 6/{ .new = 5/' main.c; sed -i 's/sum(40, 2)/sum(50, 2)/' main.cc
is "new server, C" "$(C)" "35 106 199901"
is "new server, both" "$(M)" "53 6 202002"
"$cwk" -once -objdir o3 -o app3 -- -Wno-deprecated-non-prototype -std=gnu99 -std=c++20 -O0 main.cc a.c b.c 2>&1
is "one call without a server" "$(./app3)" "53 6 202002"
"$cwk" -stop -objdir o1 -- main.c; "$cwk" -stop -objdir o2 -- main.cc a.c; cd /; rm -rf "$d"; exit $bad
