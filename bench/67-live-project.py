# Live updates in Bullet: a simulation runs while functions all over the library get new code that does the same. It has to take the same way as a program
# that nobody changes.
# Usage: 67-live-project.py CWK BULLET [EDITS]. Environment: DIR (work folder), SEED, OPTIONS (of cwk), FLAGS (of Clang)
import glob, os, random, re, shutil, statistics, subprocess, sys, time

cwk, source = map(os.path.realpath, sys.argv[1:3])
edits = int(sys.argv[3]) if len(sys.argv) > 3 else 60
top = os.path.realpath(os.environ.get('DIR', '/tmp/live-project'))
shutil.rmtree(top, ignore_errors=True)
shutil.copytree(f'{source}/src', f'{top}/src')
os.chdir(top)
open('main.cpp', 'w').write('''#include "btBulletDynamicsCommon.h"
#include <cstdio>
#include <cstring>
int main() { // each line of input runs some steps and prints a hash of all positions so far
  btDefaultCollisionConfiguration config; btCollisionDispatcher dispatcher(&config); btDbvtBroadphase pairs; btSequentialImpulseConstraintSolver solver;
  btDiscreteDynamicsWorld world(&dispatcher, &pairs, &solver, &config); world.setGravity(btVector3(0, -10, 0));
  btBoxShape ground(btVector3(50, 50, 50)), box(btVector3(1, 1, 1)); btSphereShape ball(1); btCapsuleShape capsule(.5, 1); btCylinderShape cylinder(btVector3(1, 1, 1));
  btCollisionShape *shapes[] = {&box, &ball, &capsule, &cylinder};
  auto add = [&](btCollisionShape *s, btScalar mass, btVector3 at) { btVector3 inertia(0, 0, 0); if (mass != 0) s->calculateLocalInertia(mass, inertia); btTransform t; t.setIdentity(); t.setOrigin(at); world.addRigidBody(new btRigidBody(mass, new btDefaultMotionState(t), s, inertia)); };
  add(&ground, 0, btVector3(0, -50, 0));
  for (int i = 0; i < 60; ++i) add(shapes[i % 4], 1 + i % 3, btVector3(i % 4 * 1.7, 3 + i / 2 * 1.3, i % 3 * 1.9));
  unsigned long hash = 5381; char line[100];
  while (fgets(line, sizeof line, stdin)) {
    for (int k = 0; k < 5; ++k) {
      world.stepSimulation(1.f / 60, 0);
      for (int j = 0; j < world.getNumCollisionObjects(); ++j) { unsigned long v[2] = {}; btVector3 p = world.getCollisionObjectArray()[j]->getWorldTransform().getOrigin(); memcpy(v, &p, 12); hash = (hash * 33) ^ v[0]; hash = (hash * 33) ^ v[1]; }
    }
    printf("%lx\\n", hash); fflush(stdout);
  }
}
''')
files = sorted(f for d in ('LinearMath', 'BulletCollision', 'BulletDynamics') for f in glob.glob(f'src/{d}/**/*.cpp', recursive=True))
command = [cwk, '-live', *os.environ.get('OPTIONS', '').split(), '-o', 'app', '--', '-w', '-Isrc', *os.environ.get('FLAGS', '').split(), 'main.cpp', *files]
env = dict(os.environ, CWK_CACHE='')


def build():
    t = time.time()
    r = subprocess.run(command, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return r.returncode, r.stdout, time.time() - t


code, log, took = build()
if code: sys.exit(log[-3000:])
print(f'{len(files) + 1} files, first build {took:.2f} s')
time.sleep(1)
shutil.copy('app', 'reference')
start = lambda p, on: subprocess.Popen([p], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=dict(os.environ, CWK_LIVE=on))
reference, live = start('./reference', '0'), start('./app', '1')


def step(p):
    try: return p.stdin.write('\n'), p.stdin.flush(), p.stdout.readline().strip()
    except OSError: return 0, 0, ''


random.seed(int(os.environ.get('SEED', 1)))
places = []
for f in files + sorted(glob.glob('src/**/*.h', recursive=True)):
    text = open(f, encoding='latin1', newline='').read()
    for m in re.finditer(r'^[ \t]*[\w:<>*&~ ,]*\([^;{}#]*\)[ \t]*(?:const)?[ \t\r]*\n?[ \t]*\{', text, re.M):
        if not re.search(r'\b(if|for|while|switch|catch|else|return|do|enum|struct|class|namespace|union|define)\b|__asm|=', m.group()): places.append((f, m.group()))
wrong = updated = restarts = failed = 0
times, inside = [], []
for k in range(edits):
    f, head = random.choice([p for p in places if p[0].endswith('.cpp')] if k % 4 else [p for p in places if p[0].endswith('.h')])
    text = open(f, encoding='latin1', newline='').read()
    if text.count(head) != 1: continue
    with open(f + '.new', 'w', encoding='latin1', newline='') as o: o.write(text.replace(head, head + f' volatile int edited_{k} = {k}; edited_{k} = edited_{k} + 1; static int calls_{k} = 0; ++calls_{k};'))
    os.rename(f + '.new', f)
    code, log, took = build()
    if code or 'needs a restart' in log or 'does not answer' in log:
        why = log.strip()[-300:]
        failed += code != 0
        restarts += code == 0
        if code == 0: print(f'  {f}: {head.strip()[:70]!r}: {why}')
        open(f, 'w', encoding='latin1', newline='').write(text)
        code, log, _ = build()
        if code or 'needs a restart' in log: sys.exit(f'WRONG: taking the edit back does not help: {log[-1000:]}')
    elif m := re.search(r'(\d+) functions? updated.*?\(([\d.]+) ms\)', log):
        updated += int(m[1])
        times.append(took), inside.append(float(m[2]))
    want, got = step(reference)[2], step(live)[2]
    if want != got:
        wrong += 1
        print(f'WRONG after {f} {head.strip()!r}: {got!r} instead of {want!r}, exit {live.poll()}\n{log[-500:]}')
        break
for p in (reference, live): p.stdin.close(), p.wait(10)
subprocess.run([*command[:1], '-stop', *command[1:]], env=env)
ms = lambda x: f'{x * 1e3:.0f} ms'
print(f'{len(times)} updates with {updated} functions, {restarts} asked for a restart, {failed} did not compile')
if times: print(f'edit until the new code runs: median {ms(statistics.median(times))}, longest {ms(max(times))}. Update alone: median {statistics.median(inside):.1f} ms, longest {max(inside):.1f} ms')
print(f'{wrong} wrong')
sys.exit(wrong != 0)
