from pathlib import Path
import shutil, sys, os, subprocess as sp, re
base=Path(r'D:\EG_engine\build')
dest=Path(__file__).resolve().parent
project='EGHostCheck'
track=base/f'{project}.dir/Release'/(project+'.tlog')
env=os.environ.copy()
vc=Path(r'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat')
ret=sp.run('cmd.exe /d /c "call "'+str(vc)+'" >nul && set"',capture_output=True, check=True)
for x in ret.stdout.decode('mbcs',errors='replace').splitlines():
    if '=' in x and not x.startswith('='):
        key,val=x.split('=',1);env[key.upper()]=val
def run(tool, opts, name):
    rsp=dest/(name+'.rsp');rsp.write_text(opts,encoding='utf-16')
    return sp.run([shutil.which(tool, path=env['PATH']), '@'+str(rsp)],cwd=base,env=env,check=True)
lines=(track/'CL.command.1.tlog').read_text(encoding='utf-16').splitlines()
flags=next(lines[i+1] for i,l in enumerate(lines) if l=='^D:\\EG_ENGINE\\SRC\\CORE\\PEDALMODELS.CPP')
flags=re.sub(r'/Fo"[^"]+"|/Fd"[^"]+"|D:\\EG_ENGINE\\SRC\\CORE\\PEDALMODELS.CPP','',flags, flags=re.I)
def compile(src,name):
    run('cl',flags+' /Fo"'+str(dest/(name+'.obj'))+'" "'+str(src)+'"',name)
def linkprobe(name,model):
    objs=' '.join('"'+str(p)+'"' for p in (base/'EGHostCheck.dir/Release').glob('juce*.obj'))
    libs='kernel32.lib user32.lib gdi32.lib winspool.lib shell32.lib ole32.lib oleaut32.lib uuid.lib comdlg32.lib advapi32.lib'
    run('link',f'/NOLOGO /OPT:REF /SUBSYSTEM:CONSOLE /OUT:"{dest/name}.exe" "{dest}/probe.obj" "{model}" '+objs+' '+libs,'link'+name)
if __name__=='__main__':
    compile(base.parent/'src/core/PedalModels.cpp','newPedal')
    compile(dest/'probe.cpp','probe')
    linkprobe('after',dest/'newPedal.obj')
    linkprobe('before',base/'EGHostCheck.dir/Release/PedalModels.obj')


