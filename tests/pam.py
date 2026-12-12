import sys, numpy as np
from PIL import Image
def load(p):
    b=open(p,'rb').read(); i=b.index(b'ENDHDR\n')+7; hdr=b[:i].decode()
    w=int(hdr.split('WIDTH ')[1].split()[0]); h=int(hdr.split('HEIGHT ')[1].split()[0])
    a=np.frombuffer(b[i:],np.uint8).reshape(h,w,4).copy(); a[...,[0,2]]=a[...,[2,0]]; return a
if __name__=='__main__':
    for p in sys.argv[1:]:
        a=load(p); Image.fromarray(a).save(p.replace('.pam','.png')); print(p, a.shape, 'alpha mean %.1f'%a[...,3].mean())
