"""Build neoul.exe from every source file of the app (src/app and src/core), compiled with the app's own flags, and link
it with the JUCE, NAM and other objects of the existing CMake build tree (2026-12-05: every source is compiled, so a
change anywhere in src is always in the program). The packed engine.html and skins are compiled first by
build/neoul-skins/build.py --compile-only. Output: build/neoul-keys/neoul.exe
"""
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import re, subprocess, sys

root = Path.cwd()
b = root / 'build'
d = b / 'neoul-keys'
prev = b / 'neoul-skins'
sys.path.insert(0, str(b / 'cali-verify'))
import verify_build as vb
vb.dest = d
subprocess.run([sys.executable, str(b / 'neoul-skins' / 'build.py'), '--compile-only'], cwd=root, check=True)

template = (prev / 'compile-EngineWeb.rsp').read_text('utf-16')
src_web = str(root / 'src' / 'app' / 'EngineWeb.cpp')
obj_web = str(prev / 'EngineWeb.obj')
assert template.count(src_web) == 1 and template.count(obj_web) == 1

# Every object of the link whose name is a source file in src/app or src/core is compiled here (an "app-" prefix
# marks objects an earlier script compiled under another name).
rsp = (prev / 'app-link.rsp').read_text('utf-16')
links = [a or c for a, c in re.findall(r'"([^"]+\.obj)"|(\S+\.obj)', rsp, flags=re.I)]
files = {p.stem.lower(): p for folder in ('app', 'core') for p in (root / 'src' / folder).glob('*.cpp')}
sources = {}
for obj in links:
    stem = Path(obj).stem
    source = files.get(stem.lower().removeprefix('app-'))
    if source is not None:
        sources[stem] = source
assert len(sources) >= 37, sorted(sources)

def compile_one(name):
    command = template.replace(obj_web, str(d / (name + '.obj'))).replace(src_web, str(sources[name]))
    vb.run('cl', command, 'compile-' + name)

with ThreadPoolExecutor(max_workers=8) as pool:
    list(pool.map(compile_one, sources))

for name in sources:
    hits = re.findall(r'"[^"]*[\\/]' + re.escape(name) + r'\.obj"|\S*[\\/]' + re.escape(name) + r'\.obj', rsp, flags=re.I)
    assert len(hits) == 1, (name, hits)
    rsp = rsp.replace(hits[0], '"' + str(d / (name + '.obj')) + '"')
assert rsp.count(str(prev / 'neoul.exe')) == 1
rsp = rsp.replace(str(prev / 'neoul.exe'), str(d / 'neoul.exe'))
vb.run('link', rsp, 'app-link')
print('built', d / 'neoul.exe', 'from', len(sources), 'sources')
