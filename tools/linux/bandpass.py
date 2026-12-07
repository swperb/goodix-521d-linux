import sys, glob, math
sys.path.insert(0, '/home/swp/.cache/fingerprint-work'); from pgm import load
W,H=64,80
def avg(d):
    fs=[load(p)[2] for p in sorted(glob.glob(d+'/frame-*.pgm'))[1:]]
    return [sum(v)/len(v) for v in zip(*fs)]
def blur(img, s):
    r=int(3*s)+1; k=[math.exp(-(i*i)/(2*s*s)) for i in range(-r,r+1)]; ks=sum(k); k=[x/ks for x in k]
    def conv(src, dx, dy):
        out=[0.0]*(W*H)
        for y in range(H):
            for x in range(W):
                acc=0.0
                for i,kv in enumerate(k):
                    xx=min(W-1,max(0,x+(i-r)*dx)); yy=min(H-1,max(0,y+(i-r)*dy))
                    acc+=kv*src[yy*W+xx]
                out[y*W+x]=acc
        return out
    return conv(conv(img,1,0),0,1)
def bandpass(img, lo=0.8, hi=3.0):
    a=blur(img,lo); b=blur(img,hi); return [x-y for x,y in zip(a,b)]
def to_png(v, path, scale=4):
    from PIL import Image
    s=sorted(v); lo,hi=s[len(s)//100],s[-len(s)//100-1]
    im=Image.new('L',(W,H)); im.putdata([max(0,min(255,int(255*(x-lo)/(hi-lo+1e-9)))) for x in v]); im.resize((W*scale,H*scale),Image.NEAREST).save(path)
