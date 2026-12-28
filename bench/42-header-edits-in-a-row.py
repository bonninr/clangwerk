# Edits of a header while the server still loads the last ones, with more files than threads
# Usage: 42-header-edits-in-a-row.py CWK [ROUNDS]. LEVELS=-O0 does some of it, SEED repeats an order, DIR is the work folder.
# Files start as soon as their headers are there, so a header that was read before the edit must not count.
import os, random, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
cwk, rounds = os.path.abspath(sys.argv[1]), int(sys.argv[2]) if len(sys.argv) > 2 else 40
W, SEED, FILES = os.environ.get('DIR', '/root/w/t42'), int(os.environ.get('SEED', time.time())), 12
os.environ['CWK_CACHE'] = ''
def header(v): return ('#pragma once\n#include "first.h"\n#include <regex>\n#include <iostream>\n#include <map>\n'
    f'inline int value() {{ return {v[0]}; }}\nstruct S {{ int a = {v[1]}; }};\nenum {{ K = {v[2]} }};\ntemplate <class T> T twice(T x) {{ return x * {v[3]}; }}\n')
def first(v): return f'#pragma once\n#include <string>\ninline int early() {{ return {v[4]}; }}\nconstexpr int C = {v[5]};\n'
def expected(v): return ' '.join(str(v[k]) for k in range(6)) + '\n'
def case(level, order):
    rnd, at, wrong, v = random.Random(f'{SEED}{level}{order}'), f'{W}/{level}{order}', [], [1, 2, 3, 4, 5, 6]
    os.makedirs(at)
    def put(name, text):
        if not os.path.exists(f'{at}/{name}') or open(f'{at}/{name}').read() != text: open(f'{at}/{name}', 'w', newline='\n').write(text)
    def headers(): put('a.h', header(v)), put('first.h', first(v))
    headers()
    for k in range(FILES): put(f'f{k}.cpp', f'#include "a.h"\n#include <vector>\nint g{k}(int n) {{ int all[] = {{value(), S().a, K, twice(1), early(), C}}; return all[n]; }}\n')
    put('main.cpp', '#include <cstdio>\n' + ''.join(f'int g{k}(int);\n' for k in range(FILES)) + 'int main() {\n  int (*all[])(int) = {' + ', '.join(f'g{k}' for k in range(FILES)) + '};\n'
        '  for (auto *g : all) printf("%d %d %d %d %d %d\\n", g(0), g(1), g(2), g(3), g(4), g(5));\n}\n')
    names = [f'f{k}.cpp' for k in range(FILES)] + ['main.cpp']
    for turn in range(rounds + 1):
        r = subprocess.run([cwk, '-v', '-j', '3', '-objdir', 'o', '-o', 'app', '--', level, '-std=c++17', '-w', *names], capture_output=True, text=True, cwd=at)
        open(f'{at}/log.{turn}', 'w').write(r.stderr)
        got = subprocess.run([at + '/app'], capture_output=True, text=True).stdout if not r.returncode else 'no program'
        if got != expected(v) * FILES: wrong.append(f'WRONG {level} {order} turn {turn}: {sorted(set(got.splitlines()))} for {expected(v).strip()}, see {at}/log.{turn}')
        time.sleep(rnd.choice([0, 0, .02, .05, .1, .2, .4, .8]))
        for k in rnd.sample(range(6), rnd.choice([1, 1, 1, 2])): v[k] = 10 * turn + 10 + k
        headers()
    subprocess.run([cwk, '-stop', '-objdir', 'o'], cwd=at)
    return wrong
shutil.rmtree(W, ignore_errors=True); os.makedirs(W)
cases = [(level, order) for level in os.environ.get('LEVELS', '-O0 -O3').split() for order in range(4)]
with ThreadPoolExecutor(8) as pool: wrong = [w for some in pool.map(lambda c: case(*c), cases) for w in some]
print('\n'.join(wrong + [f'seed {SEED}: {len(wrong)} wrong of {len(cases) * (rounds + 1)}'])); sys.exit(bool(wrong))
