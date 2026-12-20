"""Run all host suites from any working directory; save commands, output and exit codes."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[1]
CFG='components/macropad_config'; IMG='components/macropad_image'

def main():
    p=argparse.ArgumentParser(description=__doc__); p.add_argument('--cc',default=os.getenv('CC','gcc')); p.add_argument('--bun',default='bun'); p.add_argument('--log',type=Path,required=True); a=p.parse_args()
    cc=shutil.which(a.cc)
    if cc and os.name=='nt': os.environ['PATH']=str(Path(cc).parent)+os.pathsep+os.environ['PATH']
    failed=[]; a.log.parent.mkdir(parents=True,exist_ok=True)
    with a.log.open('w',encoding='utf-8') as log, tempfile.TemporaryDirectory() as d:
        def run(label,args,cwd=ROOT):
            cmd=list(map(str,args)); print('$',subprocess.list2cmdline(cmd),file=log,flush=True)
            try: rc=subprocess.run(cmd,cwd=cwd,stdout=log,stderr=subprocess.STDOUT,timeout=180).returncode
            except (OSError,subprocess.TimeoutExpired) as exc: print(exc,file=log); rc=-1
            print(f'{label}: exit {rc}',file=log,flush=True); print(f'{label}: {rc}',flush=True)
            if rc: failed.append(label)
            return rc==0
        run('python',[sys.executable,'-m','unittest','discover','-s','tests/host','-p','test_*.py','-v'])
        run('bun',[a.bun,'test',*sorted((ROOT/'tests/host').glob('*.test.ts'))])
        base=['-std=gnu11','-Itests/host/stubs','-Imain','-I'+CFG+'/include','-I'+IMG+'/include']
        def native(name,sources=(),flags=(),args=(),cwd=ROOT):
            exe=Path(d)/(name+('.exe' if os.name=='nt' else ''))
            if run(name+' compile',[a.cc,*flags,*base,'tests/host/test_'+name+'.c',*sources,'-o',exe]): run(name,[exe,*args],cwd)
        native('aic',['main/mp_aic.c']); native('ble_start'); native('wifi_start',flags=['-DMP_WIRELESS_HIL','-Itests/host/wireless_stubs']); native('contacts')
        native('page_history')
        (Path(d)/'sdcard').mkdir(); native('sd',['components/macropad_board/mp_sd.c'],['-Itests/host/board_stubs','-Icomponents/macropad_board/include','-DMP_BOARD_HIL','-DMP_SD_ROOT="sdcard"'],cwd=d)
        native('profiles',[f'{CFG}/mp_{n}.c' for n in ['profiles_store','config_store','config','yaml','layout','keynames','keyboard']]+['components/macropad_board/mp_sd.c','-lz'],
               ['-Itests/host/board_stubs','-Icomponents/macropad_board/include','-DMP_CONFIG_ROOT="sdcard"','-DMP_SD_ROOT="sdcard"'],cwd=d)
        native('config',[f'{CFG}/mp_{n}.c' for n in ['config','yaml','layout','keynames','keyboard']],args=['main/default_macropad.yaml','examples/software-deck/macropad.yaml','examples/custom-deck/macropad.yaml'])
        icons=sorted((ROOT/'examples/software-deck/macropad-apps').glob('*.png'))+sorted((ROOT/'examples/software-deck/fallback-icons').glob('*.png'))
        native('drawer_paint',['main/mp_drawer_paint.c','main/mp_font.c',*[f'{CFG}/mp_{n}.c' for n in ['config','yaml','layout','keynames','keyboard']],'-lz'],['-Itests/host/board_stubs'],args=['ui/dist/macropad-landscape.pkb','ui/dist/macropad-portrait.pkb','main/default_macropad.yaml','main/assets/deck_font.bin'])
        native('image',[IMG+'/mp_image.c',IMG+'/stb_image_impl.c'],args=['tests/host/fixtures',*icons]); native('boot_screen',['main/mp_boot.c','main/mp_boot_paint.c',CFG+'/mp_layout.c'],args=['main/assets/boot_art.bin'])
        print('FAILED:',failed,file=log)
    return int(bool(failed))
if __name__=='__main__': sys.exit(main())
