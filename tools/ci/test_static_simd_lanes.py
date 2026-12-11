"""Compile the real static templates, compare full CPU state against the generic decoder.
No ROM, shader, driver or hardware graphics device required. Run on all supported hosts.
"""
import argparse, os, subprocess, sys, tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
OPS=(0x2e20d400, 0x0e803800, 0x0e807800, 0x4e803800, 0x4e807800)
MASK=0xffe0fc00

def main():
    ap=argparse.ArgumentParser()
    ap.add_argument('--cc',default=os.environ.get('CC','cc'))
    a=ap.parse_args()
    sys.path.insert(0,str(ROOT))
    import a64
    def marker(c):return isinstance(c,str) and ('swr_vfaddp_2s_exact(' in c or 'r_.s[0]=a_.s[' in c)
    nenc=0
    for op in OPS:
        for rn in range(32):
            for rm in range(32):
                for rd in (0,7,19,31):
                    assert marker(a64.emit_static(op|(rm<<16)|(rn<<5)|rd,0))
                    nenc+=1
        for bit in range(32):
            near=op^(1<<bit)
            if near&MASK not in OPS:
                assert not marker(a64.emit_static(near,0))
    assert 'swr_vfaddp_2s_exact' not in str(a64.gen_interp_cases())
    entries=[];decls=[]
    for op in OPS:
        for rd,rn,rm in ((0,1,2),(0,0,1),(1,2,1),(3,4,4),(31,31,31),(22,1,31),(2,30,27)):
            w=op|rd|(rn<<5)|(rm<<16);name='case_'+str(len(entries))
            generated=a64.emit_static(w,0)
            assert marker(generated) and 'swr_simd(c' not in generated
            decls.append('static void '+name+'(CPU*c){'+generated+'}')
            entries.append('{'+str(w)+'u,'+name+'}')
    decls.append('static const struct {u32 w; void(*fn)(CPU*);} cases[]={'+','.join(entries)+'};')
    with tempfile.TemporaryDirectory() as td:
        td=Path(td);(td/'static_lane_cases.inc').write_text('\n'.join(decls)+'\n')
        exe=td/('test.exe' if os.name=='nt' else 'test')
        cmd=[a.cc,'-std=gnu17','-O2','-fno-strict-aliasing','-fwrapv','-I',str(ROOT/'runtime'),'-I',str(td),
             str(Path(__file__).with_suffix('.c')),str(ROOT/'runtime'/'cpu_helpers.c'),'-lm','-o',str(exe)]
        subprocess.run(cmd,check=True)
        subprocess.run([str(exe)],check=True)
    print(f'{nenc} register encodings and adjacent unhandled forms checked.')

if __name__=='__main__':main()
