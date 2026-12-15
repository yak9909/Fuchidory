# The last test9 / sweep frames against the golden ones, pixel data only (the TIFF files' metadata differs every run).
# Run from the repository: tools/.venv/Scripts/python.exe tests/ae/compare_golden.py [golden folder name]
import os,sys,glob
import numpy as np
from PIL import Image
G=os.environ['LOCALAPPDATA']+'/fuchidory_test/'+(sys.argv[1] if len(sys.argv)>1 else 'golden_20261210_d70')+'/'
def raw(p): # the strips' bytes: every channel as stored (PIL drops an unspecified 4th)
    im=Image.open(p); t=im.tag_v2; d=open(p,'rb').read(); return im.size,t.get(258),t.get(259),b''.join(d[o:o+n] for o,n in zip(t[273],t[279]))
for s,D in (('test9','build/test/test9'),('sweep',os.environ['LOCALAPPDATA']+'/fuchidory_test/sweep')):
    n=0;bad=[];head=0
    for f in sorted(glob.glob(G+s+'/*.tif')):
        b=os.path.basename(f);a=raw(f);c=raw(D+'/'+b);n+=1
        if a!=c:
            x=np.frombuffer(a[3],np.uint8).astype(int);y=np.frombuffer(c[3],np.uint8).astype(int); bad.append((b,a[:3],int((x!=y).sum()) if x.shape==y.shape else 'shape',int(abs(x-y).max()) if x.shape==y.shape else None))
        elif open(f,'rb').read()!=open(D+'/'+b,'rb').read(): head+=1
    print(s,n,'frames; pixel data different:',len(bad),bad[:8],'; only metadata different:',head)
