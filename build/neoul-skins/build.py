"""Relink neoul with the drawn pedal skins packed in (assets/skins/<key>-b.webp for the chain blocks, -p.webp for the
settings panel) and the one-screen window's second round (engine.html).

All BinaryData parts are regenerated from a new input list (the old resources plus the 32 skins) and recompiled; the
link drops every old BinaryData object and takes the new ones. EngineWeb is recompiled for the new BinaryData.h and its
generic /skins/ lookup. Everything else is linked from build/neoul-madi.
"""
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import re, subprocess, sys

root = Path.cwd()
b = root / 'build'
d = b / 'neoul-skins'
prev = b / 'neoul-madi'
art_prev = b / 'neoul-madi' / 'art'
sys.path.insert(0, str(b / 'cali-verify'))
import verify_build as vb
vb.dest = d

keys = ['gate', 'compressor', 'str', 'kst', 'dbd', 'cpd', 'klt', 'modulation', 'delay', 'reverb',
        'jry', 'kot', 'oct', 'amp', 'sai', 'gyeol', 'narae',
        # Slots running something other than their built-in pedal: a NAM capture, any VST3.
        'nam', 'vst']
inputs = (b / 'neoul-spatial' / 'art' / 'inputs').read_text(encoding='utf-8').split()
inputs += [str(root / 'assets' / 'skins' / f'{k}-{size}.webp') for k in keys for size in 'bp']
# Looks the player gives particular plug-ins (the settings file's pluginLooks), packed when the folder is there.
inputs += sorted(str(f) for f in (root / 'assets' / 'skins' / 'personal').glob('*.webp'))
# The on/off toggle and lamp without a plate (assets/power, drawn by GPT image), lever down and up.
inputs += [str(root / 'assets' / 'skins' / f'toggle-bare-{n}.webp') for n in ('off', 'on')]
missing = [f for f in inputs if not Path(f).exists()]
assert not missing, missing
art = d / 'art'
art.mkdir(parents=True, exist_ok=True)
for old in art.glob('BinaryData*'):
    old.unlink()
(art / 'inputs').write_text('\n'.join(inputs) + '\n', encoding='utf-8')
subprocess.run([b / 'external/JUCE/tools/extras/Build/juceaide/juceaide_artefacts/Custom/juceaide.exe', 'binarydata',
                'BinaryData', 'BinaryData.h', art, art / 'inputs'], check=True)
parts = sorted(f.stem for f in art.glob('BinaryData*.cpp'))
print('parts', parts)

template = (prev / 'compile-EngineWeb.rsp').read_text('utf-16')
art_include = '/I"' + str(art_prev) + '"'
assert template.count(art_include) == 1
template = template.replace(art_include, '/I"' + str(art) + '"')
src_web = str(root / 'src' / 'app' / 'EngineWeb.cpp')
obj_web = str(prev / 'EngineWeb.obj')
assert template.count(src_web) == 1 and template.count(obj_web) == 1
sources = {'EngineWeb': root / 'src' / 'app' / 'EngineWeb.cpp', **{name: art / (name + '.cpp') for name in parts}}

def compile_one(name):
    rsp = template.replace(obj_web, str(d / (name + '.obj'))).replace(src_web, str(sources[name]))
    vb.run('cl', rsp, 'compile-' + name)

with ThreadPoolExecutor(max_workers=6) as pool:
    list(pool.map(compile_one, sources))

rsp = (prev / 'app-link.rsp').read_text('utf-16')
for old in re.findall(r'"[^"]*[\\/]BinaryData\d+\.obj"|\S*[\\/]BinaryData\d+\.obj', rsp, flags=re.I):
    rsp = rsp.replace(old, '', 1)
rsp += ' ' + ' '.join('"' + str(d / (name + '.obj')) + '"' for name in parts)
web = re.findall(r'"([^"]*[\\/]EngineWeb\.obj)"', rsp, flags=re.I)
assert len(web) == 1, web
rsp = rsp.replace(web[0], str(d / 'EngineWeb.obj'))
assert rsp.count(str(prev / 'neoul.exe')) == 1
rsp = rsp.replace(str(prev / 'neoul.exe'), str(d / 'neoul.exe'))
# build/neoul-keys links the app now (its EngineWeb needs the new key code); it asks for the packed parts only.
if '--compile-only' in sys.argv:
    (d / 'app-link.rsp').write_text(rsp, encoding='utf-16')
    print('compiled BinaryData and EngineWeb in', d)
    sys.exit(0)
vb.run('link', rsp, 'app-link')
print('built', d / 'neoul.exe')
