#!/bin/bash
# Test function bodies in shared headers whose meaning would change with the code below them
# Environment: CWK, CLANG, CWK_FLAGS (more flags), CWK_RUN (what runs the programs, such as an emulator)
cwk=${CWK:-cwk} clang=${CLANG:-clang++}; d=$(mktemp -d); cd "$d" || exit 1
export CWK_CACHE=
cat > h.h <<'C'
#pragma once
#include <iostream>
#include <string>
#include <type_traits>
#include <utility>
#define CASES(X) X(member) X(constructor) X(plain) X(function_template) X(member_template) X(out_of_class) X(own_class) X(derived) X(converts_to) \
  X(complete) X(class_template) X(array_bound) X(default_argument) X(overload) X(using_declaration) X(using_directive) X(argument_lookup) \
  X(operator_lookup) X(nested) X(specialisation) X(lambda) X(trait) X(cast) X(local_class) X(vector_of) \
  X(friend_only) X(inner_name) X(packed) X(packed_member) X(packed_template) X(not_packed) X(template_below)
struct B; struct To; struct Base; struct Derived; struct Whole; template <class T> struct Box;
int pick(const B &); int pick(...);
int down(Base *); int down(void *);
int number(int); int number(...);
template <class T, class = decltype(sizeof(T))> int whole(T *) { return 1; }
template <class T> int whole(const volatile T *, ...) { return 2; }
extern int list[];
template <int N> int length(int (&)[N]) { return N; } inline int length(...) { return -1; }
int option(int, int); int option(...);
int over(double);
namespace first { int used(int); int directed(int); struct Tag { int t; }; } namespace second { int directed(long); int used_too(int); }
int used(long);
namespace early { int seen(...); }
inline int found(...) { return 7; }
struct Left { int v; };
struct Right { int v; operator Left() const { return {v}; } };
inline int operator+(const Left &a, const Left &b) { return a.v + b.v; }
struct Holder {
  int v;
  Holder() : v(pick(1)) {}
  int member() { return pick(1); }
  template <class T> int member_template(T t) { return pick(1) * 10 + (int)sizeof(t); }
  int out();
  int own() { return pick2(Own(1)); }
  struct Own { Own(int) {} }; int pick2(const Own &) { return 1; } int pick2(...) { return 2; }
  struct Inner { int deep() { return pick(1) * 10 + down((Derived *)nullptr); } };
};
inline int Holder::out() { return pick(1); }
inline int f_member() { return Holder().member(); }
inline int f_constructor() { return Holder().v; }
inline int f_plain() { return pick(1); }
template <class T> int in_template(T) { return pick(1) * 10 + pick(T(1)); }
inline int f_function_template() { return in_template(1); }
inline int f_member_template() { return Holder().member_template(1); }
inline int f_out_of_class() { return Holder().out(); }
inline int f_own_class() { return Holder().own(); }
inline int f_derived() { return down((Derived *)nullptr); }
template <class T, class = decltype(int(std::declval<T &>()))> int as_int(T *) { return 1; }
template <class T> int as_int(const volatile T *, ...) { return 2; }
inline int f_converts_to() { return as_int((To *)nullptr); }
inline int f_complete() { return whole((Whole *)nullptr); }
inline int f_class_template() { return whole((Box<int> *)nullptr); }
inline int f_array_bound() { return length(list); }
inline int f_default_argument() { return option(1); }
inline int f_overload() { return over(1); }
inline int f_using_declaration() { return used(1); }
inline int f_using_directive() { return early::seen(1) + over(1); }
inline int f_argument_lookup() { return found(first::Tag{1}); }
inline int f_operator_lookup() { return Right{1} + Right{2}; }
inline int f_nested() { return Holder::Inner().deep(); }
inline int f_specialisation() { return whole((Box<long> *)nullptr); }
inline int f_lambda() { auto l = [](auto x) { return pick(1) * 10 + pick(x); }; return l(1); }
inline int f_trait() { return std::is_convertible<Derived *, void *>::value + 2 * std::is_convertible<int *, B *>::value; }
inline int f_cast() { return (int)((char *)(Base *)(Derived *)64 - (char *)nullptr); }
inline int f_local_class() { struct L { L(int) {} static int p(const L &) { return 1; } static int p(...) { return 2; } }; return L::p(1) * 10 + pick(1); }
inline int f_vector_of() { std::string s; for (char c : {'a', 'b'}) s += c; return (int)s.size() * 10 + pick(1); }
int hidden(int); inline int where = 1;
namespace inner {
struct Friend { friend int hidden(int); };
inline int friend_only() { return hidden(1); }
inline int inner_name() { return where; }
}
inline int f_friend_only() { return inner::friend_only(); }
inline int f_inner_name() { return inner::inner_name(); }
#pragma pack(push, 1)
inline int f_packed() { struct P { char c; int i; }; return sizeof(P); }
struct Packed { int member() { struct P { char c; long i; }; return sizeof(P); } };
template <class T> int packed_template(T) { struct P { char c; T i; }; return sizeof(P); }
#pragma pack(pop)
inline int f_packed_member() { return Packed().member(); }
inline int f_packed_template() { return packed_template(1); }
inline int f_not_packed() { struct P { char c; int i; }; return sizeof(P); }
template <class T> constexpr int below(T);
inline int f_template_below() { return below(4); }
// The code below must not matter to the bodies above
template <class T> constexpr int below(T v) { struct Local { T k; }; Local l{v}; return l.k + 1; }
struct B { B(int); int k; };
struct To { operator int() const { return 5; } };
struct First { int f; }; struct Base { int x; }; struct Derived : First, Base { int y; };
struct Whole { int w; };
template <class T> struct Box { T t; };
template <> struct Box<char> { int other; };
extern int list[4];
int option(int, int = 5);
inline int over(int) { return 100; }
using first::used;
namespace early { using namespace second; int seen(int); }
namespace first { inline int found(const Tag &) { return 8; } }
namespace inner { int hidden(int); inline int where = 2; }
inline int operator+(const Right &a, const Right &b) { return 100 * (a.v + b.v); }
C
cat > lib.cc <<'C'
#include "h.h"
B::B(int k) : k(k) {}
int pick(const B &) { return 1; } int pick(...) { return 2; }
int down(Base *) { return 1; } int down(void *) { return 2; }
int number(int) { return 1; } int number(...) { return 2; }
int list[4];
int option(int, int) { return 1; } int option(...) { return 2; }
int over(double) { return 1; }
int hidden(int) { return 1; } namespace inner { int hidden(int) { return 2; } }
int used(long) { return 1; } namespace first { int used(int) { return 2; } int directed(int) { return 3; } }
namespace early { int seen(...) { return 1; } int seen(int) { return 2; } }
C
printf '#include "h.h"\n#pragma pack(1)\n#define X(n) std::cout << #n " " << f_##n() << "\\n";\nint main() { CASES(X) }\n' > main.cc
for i in $(seq 60); do echo "#include \"h.h\"
#define X(n) + f_##n()
int g$i() { return 0 CASES(X); }"; done | split -l 3 --additional-suffix=.cc - g
F="-std=c++17 ${LEVEL:--O0} -w"; $clang $F ./*.cc -o ref 2> log || { head -20 log; exit 1; }; $CWK_RUN ./ref > ref.txt
bad=0
for mode in "" "-once"; do
  $cwk -stop -objdir o > stop.log 2>&1; rm -rf o app; $cwk $mode -v -j 8 -objdir o -o app -- $F $CWK_FLAGS ./*.cc > log 2>&1 || { grep -m5 error log; bad=1; }
  grep -qE 'layers.* [1-9]:' log || { echo "WRONG: no headers were shared"; bad=1; }
  $CWK_RUN ./app > app.txt; diff ref.txt app.txt > diff.txt && echo "right: $(wc -l < app.txt) cases" || { echo "WRONG:"; join ref.txt app.txt | awk '$2 != $3 { print "  " $1 ": " $3 " instead of " $2 }'; bad=1; }
  grep -m3 'again,' log && { echo "WRONG: files compiled twice"; bad=1; }
done
$cwk -stop -objdir o; rm -rf "$d"; exit $bad
