# Edits in the headers of a real project that change what its program prints, with a random order and random pauses
# Usage: 41-edits-in-bullet.py CWK [LEVEL] [ROUNDS]. SEED repeats an order, DIR is the work folder, CAND has the project (/root/cand).
# Each result has to be that of Clang with the same source (kept in KEPT for the next run). A pause is often shorter than what the server still compiles after its answer.
import hashlib, os, random, re, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
cwk, level, rounds = os.path.abspath(sys.argv[1]), sys.argv[2] if len(sys.argv) > 2 else '-O3', int(sys.argv[3]) if len(sys.argv) > 3 else 40
W, SEED, CLANG = os.environ.get('DIR', '/root/w/t41'), int(os.environ.get('SEED', time.time())), os.environ.get('CLANG', '/root/llvm-rel/bin/clang++')
os.environ['CWK_CACHE'] = ''; random.seed(SEED); KEPT = os.environ.get('KEPT', '/root/w/results-41')
MAIN = r'''
#include <cstdio>
#include "btBulletDynamicsCommon.h"
#include "BulletSoftBody/btSoftBodyRigidBodyCollisionConfiguration.h"
#include "BulletSoftBody/btSoftBodyHelpers.h"
#include "BulletSoftBody/btSoftRigidDynamicsWorld.h"
// Compilers calculate the sine of a constant themselves, with a last digit that depends on their library.
static float in(float v) { volatile float x = v; return x; }
int main() {
  btSoftBodyRigidBodyCollisionConfiguration config; btCollisionDispatcher dispatcher(&config); btDbvtBroadphase broad; btSequentialImpulseConstraintSolver solver;
  btSoftRigidDynamicsWorld world(&dispatcher, &broad, &solver, &config); world.setGravity(btVector3(0, -10, 0)); world.getWorldInfo().m_gravity = btVector3(0, -10, 0);
  btConvexHullShape hull; for (int k = 0; k < 12; ++k) hull.addPoint(btVector3(btSin(in(k)), btCos(in(k * 2)), btSin(in(k * 3))));
  btBoxShape ground(btVector3(50, 1, 50)), box(btVector3(1, .5, .7)); btSphereShape ball(.8f); btCapsuleShape capsule(.5f, 1.2f); btCylinderShape cylinder(btVector3(.6f, .8f, .6f)); btConeShape cone(.7f, 1.1f);
  btCollisionShape *shapes[] = {&box, &ball, &capsule, &cylinder, &cone, &hull}; btAlignedObjectArray<btRigidBody *> bodies;
  auto add = [&](btCollisionShape *s, float mass, const btTransform &at) { btVector3 i(0, 0, 0); if (mass) s->calculateLocalInertia(mass, i); auto *b = new btRigidBody(mass, new btDefaultMotionState(at), s, i); world.addRigidBody(b); bodies.push_back(b); return b; };
  add(&ground, 0, btTransform(btQuaternion(btVector3(0, 0, 1), in(.05f)), btVector3(0, -1, 0)));
  for (int k = 0; k < 24; ++k) add(shapes[k % 6], 1 + k % 3, btTransform(btQuaternion(in(.3f * k), in(.2f * k), in(.1f)), btVector3((k % 5) * 1.7f - 3, 2 + k * .9f, (k % 4) * 1.3f)));
  world.addConstraint(new btHingeConstraint(*bodies[1], *bodies[2], btVector3(1, 0, 0), btVector3(-1, 0, 0), btVector3(0, 0, 1), btVector3(0, 0, 1)));
  world.addConstraint(new btConeTwistConstraint(*bodies[3], *bodies[4], btTransform(btQuaternion::getIdentity(), btVector3(0, 1, 0)), btTransform(btQuaternion::getIdentity(), btVector3(0, -1, 0))));
  world.addConstraint(new btGeneric6DofConstraint(*bodies[5], *bodies[6], btTransform::getIdentity(), btTransform::getIdentity(), true));
  auto *rope = btSoftBodyHelpers::CreateRope(world.getWorldInfo(), btVector3(-4, 6, 0), btVector3(4, 6, 0), 12, 1); world.addSoftBody(rope);
  auto *egg = btSoftBodyHelpers::CreateEllipsoid(world.getWorldInfo(), btVector3(0, 9, 3), btVector3(1, 1, 1), 64); egg->setTotalMass(3); world.addSoftBody(egg);
  for (int step = 0; step < 90; ++step) world.stepSimulation(1 / 60.f, 4);
  for (int k = 0; k < bodies.size(); ++k) { btTransform t = bodies[k]->getWorldTransform(); printf("%d %.4f %.4f %.4f %.4f\n", k, t.getOrigin().x(), t.getOrigin().y(), t.getOrigin().z(), t.getRotation().getAngle()); }
  for (int k = 0; k < rope->m_nodes.size(); k += 3) printf("rope %.4f %.4f\n", rope->m_nodes[k].m_x.x(), rope->m_nodes[k].m_x.y());
  printf("egg %.4f\n", egg->m_nodes[5].m_x.y());
  btVector3 v(1, 2, 3); btQuaternion q(btVector3(1, 1, 0).normalized(), in(.7f)); printf("%g %g %g %g\n", v.length(), v.length2(), quatRotate(q, v).x(), q.length());
}
'''
EDITS = [ # name, file, pattern, its new text
 ('btVector3::length2', 'src/LinearMath/btVector3.h', r'(btScalar length2\(\) const\s*\{\s*return )(dot\(\*this\));', r'\1btScalar(1.01) * \2;'),
 ('btVector3::length', 'src/LinearMath/btVector3.h', r'(btScalar length\(\) const\s*\{\s*return )(btSqrt\(length2\(\)\));', r'\1btScalar(1.002) * \2;'),
 ('btQuaternion::length2', 'src/LinearMath/btQuaternion.h', r'(btScalar length2\(\) const\s*\{\s*return )(dot\(\*this\));', r'\1btScalar(1.001) * \2;'),
 ('btCapsuleShape::getHalfHeight', 'src/BulletCollision/CollisionShapes/btCapsuleShape.h', r'(btScalar getHalfHeight\(\) const\s*\{\s*return )(m_implicitShapeDimensions\[m_upAxis\]);', r'\1btScalar(1.2) * \2;'),
 ('btTransform::inverse', 'src/LinearMath/btTransform.h', r'(btTransform inverse\(\) const\s*\{)', r'\1 static int calls = 0; ++calls;'),
 ('btRigidBody::getInvMass', 'src/BulletDynamics/Dynamics/btRigidBody.h', r'(btScalar getInvMass\(\) const \{ return )(m_inverseMass);', r'\1btScalar(1.1) * \2;'),
 ('btSphereShape::getRadius', 'src/BulletCollision/CollisionShapes/btSphereShape.h', r'(btScalar getRadius\(\) const \{ return )(m_implicitShapeDimensions\.getX\(\) \* m_localScaling\.getX\(\));', r'\1btScalar(1.05) * \2;'),
 ('a source file', 'src/BulletDynamics/ConstraintSolver/btHingeConstraint.cpp', r'(btScalar btHingeConstraint::getHingeAngle\(const btTransform& transA, const btTransform& transB\)\s*\{)', r'\1 static int calls = 0; ++calls;'),
]
shutil.rmtree(W, ignore_errors=True); os.makedirs(W); shutil.copytree(os.environ.get('CAND', '/root/cand') + '/bullet/src', W + '/src'); os.chdir(W); open('main.cpp', 'w', newline='\n').write(MAIN)
files = sorted(os.path.join(d, f) for part in ('LinearMath', 'BulletCollision', 'BulletDynamics', 'BulletSoftBody') for d, _, names in os.walk('src/' + part) for f in names if f.endswith('.cpp') and 'OpenCL' not in d) + ['main.cpp']
flags = ['-std=c++17', '-Isrc', '-w', level]
OLD = {path: open(path, newline='').read().replace('\r\n', '\n') for _, path, _, _ in EDITS}
def text(path, on):
    t = OLD[path]
    for name, p, old, new in EDITS:
        if p == path and name in on:
            t, n = re.subn(old, new, t, count=1); assert n == 1, name
    return t
for name, path, _, _ in EDITS: text(path, {name})
def show(program):
    r = subprocess.run([program], capture_output=True, text=True, timeout=60); return f'{r.returncode} {r.stdout}'
def reference(on): # Clang with this source, in its own folder. The results stay for the next run
    kept = f'{KEPT}/{hashlib.sha1(repr((MAIN, flags, sorted((n, o, t) for n, _, o, t in EDITS if n in on))).encode()).hexdigest()}'; os.makedirs(KEPT, exist_ok=True)
    if os.path.exists(kept): return open(kept).read()
    d = f'ref{abs(hash(frozenset(on)))}'; shutil.copytree('src', d + '/src'); shutil.copy('main.cpp', d)
    for path in OLD: open(f'{d}/{path}', 'w', newline='\n').write(text(path, on))
    r = subprocess.run(['xargs', '-P', '42', '-I{}', 'sh', '-c', f'{CLANG} {" ".join(flags)} -c {{}} -o $(echo {{}} | tr / _).o'], input='\n'.join(files), text=True, cwd=d, capture_output=True); assert not r.returncode, r.stderr[-500:]
    subprocess.run(f'{CLANG} *.o -fuse-ld=mold -o app', shell=True, cwd=d, check=True); out = show(d + '/app'); shutil.rmtree(d); open(kept, 'w').write(out); return out
states, on = [set()], set() # each turn puts one edit in or takes it out
for _ in range(rounds):
    on = on ^ {random.choice([n for n, *_ in EDITS if n in on] if len(on) > 1 else [n for n, *_ in EDITS])}; states.append(on)
want = {}
for s in states:
    if frozenset(s) not in want: want[frozenset(s)] = reference(s)
print(f'seed {SEED}, {len(want)} different programs of Clang, {len(set(want.values()))} different results', flush=True)
wrong, last, pauses = 0, set(), [0, 0, .3, .8, 1.5, 3]
for path in OLD: open(path, 'w', newline='\n').write(OLD[path])
for turn, s in enumerate(states):
    for path in OLD:
        t = text(path, s)
        if open(path, newline='').read() != t: open(path, 'w', newline='\n').write(t)
    began = time.time(); r = subprocess.run([cwk, '-v', '-j', '42', '-objdir', 'o', '-o', 'app', '--', *flags, *files], capture_output=True, text=True); took = time.time() - began
    open(f'log.{turn}', 'w').write(r.stderr + r.stdout); got = show('./app') if not r.returncode else 'no program'
    what = ', '.join(f'{"+" if n in s else "-"}{n}' for n in s ^ last) or 'nothing'
    note = [m for m in ('do not link',) if m in r.stderr]
    if got != want[frozenset(s)]:
        wrong += 1; open(f'got.{turn}', 'w').write(got); open(f'want.{turn}', 'w').write(want[frozenset(s)])
        print(f'WRONG turn {turn}, {what}, after {pause if turn else 0} s, with {sorted(s)}: {W}/log.{turn}', flush=True)
    if note: print(f'turn {turn}, {what}: {note[0]}', flush=True)
    last, pause = s, random.choice(pauses); time.sleep(pause)
log = open('o/confirm.log').read() if os.path.exists('o/confirm.log') else ''
failed = log.count('LINK FAILED'); subprocess.run([cwk, '-stop', '-objdir', 'o'], capture_output=True)
print(f'{failed} programs did not link after the answer\n{wrong} wrong of {len(states)} builds at {level}'); sys.exit(bool(wrong or failed))
