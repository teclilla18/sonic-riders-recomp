# The words of the Chaos bar: name.png, name-spear.png (the two names) and digits.png (0-9 and %, eleven cells), white on nothing; the game tints them.
#   python chaos_name.py <font.ttf> <folder>
import sys
from PIL import Image,ImageDraw,ImageFont
font,out=sys.argv[1:3]; Z=4; H=32
f=ImageFont.truetype(font,int(27*Z))
try: f.set_variation_by_axes([700,88])
except Exception: pass
def text(s,w,x=0):
    im=Image.new('L',(w*Z,H*Z)); d=ImageDraw.Draw(im); at=x*Z
    for ch in s: d.text((at,H*Z*.5),ch,font=f,fill=255,anchor='lm',stroke_width=1); at+=d.textlength(ch,font=f)+1.5*Z
    im=im.transform(im.size,Image.AFFINE,(1,.22,-.11*H*Z,0,1,0),Image.BICUBIC).resize((w,H),Image.LANCZOS)
    r=Image.new('RGBA',im.size,(255,255,255,0)); r.putalpha(im); return r,at/Z
for word,name in (('CHAOS CONTROL','name'),('CHAOS SPEAR','name-spear')):
    n,w=text(word,256,18); d=Image.new('L',(256*Z,H*Z)); q=ImageDraw.Draw(d); m=H*Z/2; h=6*Z   # an arrow at each end: left / right change it
    q.polygon([(4*Z,m),(12*Z,m-h),(12*Z,m+h)],fill=255); e=(w+6)*Z; q.polygon([(e+8*Z,m),(e,m-h),(e,m+h)],fill=255)
    a=Image.new('RGBA',n.size,(255,255,255,0)); a.putalpha(d.resize(n.size,Image.LANCZOS)); n.alpha_composite(a); print(name,w); n.save(out+f'/{name}.png',optimize=True)
s=Image.new('RGBA',(11*24,H),(255,255,255,0))
for k,ch in enumerate('0123456789%'): s.paste(text(ch,24,5 if ch!='%' else 2)[0],(24*k,0))
s.save(out+'/digits.png',optimize=True)
