"""Build the public release of neoul (2026-12-05): the same program as build/neoul-keys, without the author's own
material. EngineWeb and Main are compiled with EG_PUBLIC_EDITION=1 (no classic screen, no 마디, the usage guide at the
first start), and the packed resources leave out assets/skins/personal (looks the author gives their own plug-ins).
Everything else is linked as build/neoul-keys links it, so run build/neoul-keys/build.py first.
Output: build/neoul-public/neoul.exe
"""
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import re, subprocess, sys

root = Path.cwd()
b = root / 'build'
d = b / 'neoul-public'
keys_build = b / 'neoul-keys'
skins = b / 'neoul-skins'
sys.path.insert(0, str(b / 'cali-verify'))
import verify_build as vb
vb.dest = d

personal = str(root / 'assets' / 'skins' / 'personal').lower()
inputs = [f for f in (skins / 'art' / 'inputs').read_text(encoding='utf-8').split() if not f.lower().startswith(personal)]

art = d / 'art'
art.mkdir(parents=True, exist_ok=True)
for old in art.glob('BinaryData*'):
    old.unlink()
(art / 'inputs').write_text('\n'.join(inputs) + '\n', encoding='utf-8')
subprocess.run([b / 'external/JUCE/tools/extras/Build/juceaide/juceaide_artefacts/Custom/juceaide.exe', 'binarydata',
                'BinaryData', 'BinaryData.h', art, art / 'inputs'], check=True)
parts = sorted(f.stem for f in art.glob('BinaryData*.cpp'))

template = (skins / 'compile-EngineWeb.rsp').read_text('utf-16')
src_web = str(root / 'src' / 'app' / 'EngineWeb.cpp')
obj_web = str(skins / 'EngineWeb.obj')
art_include = '/I"' + str(skins / 'art') + '"'
assert template.count(src_web) == 1 and template.count(obj_web) == 1 and template.count(art_include) == 1
template = template.replace(art_include, '/I"' + str(art) + '"') + ' /DEG_PUBLIC_EDITION=1'
sources = {'EngineWeb': root / 'src' / 'app' / 'EngineWeb.cpp', 'Main': root / 'src' / 'app' / 'Main.cpp',
           **{name: art / (name + '.cpp') for name in parts}}

def compile_one(name):
    rsp = template.replace(obj_web, str(d / (name + '.obj'))).replace(src_web, str(sources[name]))
    vb.run('cl', rsp, 'compile-' + name)

with ThreadPoolExecutor(max_workers=6) as pool:
    list(pool.map(compile_one, sources))

rsp = (keys_build / 'app-link.rsp').read_text('utf-16')
for old in re.findall(r'"[^"]*[\\/]BinaryData\d+\.obj"|\S*[\\/]BinaryData\d+\.obj', rsp, flags=re.I):
    rsp = rsp.replace(old, '', 1)
rsp += ' ' + ' '.join('"' + str(d / (name + '.obj')) + '"' for name in parts)
for name in ('EngineWeb', 'Main'):
    hits = re.findall(r'"[^"]*[\\/]' + name + r'\.obj"|\S*[\\/]' + name + r'\.obj', rsp, flags=re.I)
    assert len(hits) == 1, (name, hits)
    rsp = rsp.replace(hits[0], '"' + str(d / (name + '.obj')) + '"')
assert rsp.count(str(keys_build / 'neoul.exe')) == 1
rsp = rsp.replace(str(keys_build / 'neoul.exe'), str(d / 'neoul.exe'))
vb.run('link', rsp, 'app-link')
print('built', d / 'neoul.exe')
