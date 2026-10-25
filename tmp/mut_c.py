import subprocess, sys, os

SRC = 'engine/coremre/src/graphics/VxpToneMap2D.cpp'
BUILD = 'engine/coremre/build-pixelorama-tests'
orig = open(SRC, encoding='utf-8', newline='').read()
env = dict(os.environ)
env['PATH'] = r'D:\MRE\lib\w64devkit\bin;' + env['PATH']

MUTS = [
    ('index_of[i] = vxpe_pal_index(dst, want);',
     'index_of[i] = (uint8_t)(want & 31u);', 'palette snap removed'),
    ('fx->index_of[i] = (uint8_t)i;', 'fx->index_of[i] = 0u;',
     'identity tail broken'),
    ('vxpe_gradient_map_index(luma, (uint8_t)n)',
     'vxpe_gradient_map_index(luma, (uint8_t)(n - 1))', 'ramp count off by one'),
    ('fx->index_of[transparent] = (uint8_t)transparent;', '',
     'transparent pin dropped'),
    ('fx->ramp[vxpe_gradient_map_index', 'fx->ramp[0 /*',
     'band sample ignored'),
]
GATES = ('vxpe_tonemap2d_regression.exe', 'vxpe_tonemap2d_c_api.exe')


def sh(cmd):
    return subprocess.run(cmd, shell=True, cwd=BUILD, capture_output=True,
                          text=True, env=env)


def build():
    r = sh('cmake --build . --target ' + ' '.join(GATES) + ' -j 8')
    return r.returncode == 0, (r.stdout + r.stderr)[-400:]


def gates():
    out = []
    for t in GATES:
        r = sh(t)
        fails = [l for l in (r.stdout or '').splitlines() if l.startswith('FAIL:')]
        out.append((t, r.returncode, len(fails), fails[:2]))
    return out


ok, log = build()
print('BASELINE build=%s gates=%s' % (ok, [(a.split('_')[2][:6], rc, n)
                                           for a, rc, n, f in gates()]))
if not ok or any(rc != 0 for _, rc, _, _ in gates()):
    print(log)
    sys.exit(1)

for old, new, label in MUTS:
    if old not in orig:
        print('%-26s PATTERN MISSING' % label)
        continue
    open(SRC, 'w', encoding='utf-8', newline='').write(orig.replace(old, new, 1))
    ok, log = build()
    if not ok:
        print('%-26s BUILD-FAIL: %s' % (label, log.replace('\n', ' ')[:90]))
    else:
        g = gates()
        red = [(a.split('_')[2][:6], rc, n, f[:1]) for a, rc, n, f in g if rc != 0]
        print('%-26s red=%s' % (label, red))
    open(SRC, 'w', encoding='utf-8', newline='').write(orig)

ok, log = build()
print('RESTORE build=%s gates=%s' % (ok, [(a.split('_')[2][:6], rc, n)
                                          for a, rc, n, f in gates()]))
