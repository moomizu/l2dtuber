import sys, numpy as np
from PIL import Image, ImageDraw
from pam import load
names=sys.argv[2:]; tiles=[]
for n in names:
    a=load(f'out/{n}.pam').astype(float); al=a[...,3:]/255
    out=a[...,:3]+np.array([60,180,90.])*(1-al)
    im=Image.fromarray(out.clip(0,255).astype('uint8')).resize((300,300)); ImageDraw.Draw(im).text((5,5),n,fill=(255,255,255)); tiles.append(im)
cols=4; rows=(len(tiles)+cols-1)//cols; S=Image.new('RGB',(300*cols,300*rows),(0,0,0))
for i,t in enumerate(tiles): S.paste(t,((i%cols)*300,(i//cols)*300))
S.save(sys.argv[1])
