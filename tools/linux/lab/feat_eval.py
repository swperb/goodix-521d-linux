import os
import sys,glob,os,numpy as np,cv2; sys.path.insert(0,"/home/swp/fingerprint-work/tools/linux"); import fp_match_lab as m
ds=sys.argv[1]; ENR=int(sys.argv[2])
a,b=np.load(os.environ.get("LAB_DIR", "/tmp/fp-lab") + "/flat_ab.npy")
raw=lambda d: np.mean([np.frombuffer(open(p,"rb").read()[-10240:],">u2").reshape(80,64).astype(np.float32) for p in sorted(glob.glob(d+"/frame-*.pgm"))[1:]],0)
fingers=sorted(os.listdir(ds)); T=[]
for fi,f in enumerate(fingers):
    for k,d in enumerate(sorted(glob.glob(f"{ds}/{f}/*/"))): T.append((fi,k,raw(d)))
flat=lambda r:(r-a)/np.where(np.abs(b)<0.05,0.05,b)
def gabor_enhance(img):
    # orientation field from structure tensor, then oriented Gabor filtering
    gx=cv2.Sobel(img,cv2.CV_32F,1,0); gy=cv2.Sobel(img,cv2.CV_32F,0,1)
    gxx=cv2.GaussianBlur(gx*gx,(0,0),4); gyy=cv2.GaussianBlur(gy*gy,(0,0),4); gxy=cv2.GaussianBlur(gx*gy,(0,0),4)
    theta=0.5*np.arctan2(2*gxy,gxx-gyy)+np.pi/2
    out=np.zeros_like(img); nb=16
    bank=[cv2.getGaborKernel((15,15),3.0,t,6.5,1.0,0,ktype=cv2.CV_32F) for t in np.linspace(0,np.pi,nb,endpoint=False)]
    resp=np.stack([cv2.filter2D(img,-1,k-k.mean()) for k in bank])
    idx=(np.round((theta % np.pi)/np.pi*nb).astype(int))%nb
    # gabor theta convention: kernel orientation is normal to stripes
    idx=(idx+nb//2)%nb
    out=np.take_along_axis(resp,idx[None],0)[0]
    return out
def prep(r,scale):
    h=m.pipe(flat(r).astype(np.float32))
    g=gabor_enhance(h)
    g=(g-np.percentile(g,1))/(np.percentile(g,99)-np.percentile(g,1)); g=np.clip(g*255,0,255).astype(np.uint8)
    return cv2.resize(g,None,fx=scale,fy=scale,interpolation=cv2.INTER_CUBIC), h
sift=cv2.SIFT_create(contrastThreshold=0.01)
def ransac(A,B):
    k1,d1=A;k2,d2=B
    if d1 is None or d2 is None or len(k1)<3 or len(k2)<3: return 0
    mm=cv2.BFMatcher().knnMatch(d1,d2,k=2)
    g=[p[0] for p in mm if len(p)==2 and p[0].distance<0.8*p[1].distance]
    if len(g)<4: return 0
    s=np.float32([k1[x.queryIdx].pt for x in g]);t=np.float32([k2[x.trainIdx].pt for x in g])
    M,inl=cv2.estimateAffinePartial2D(s,t,method=cv2.RANSAC,ransacReprojThreshold=5.0)
    if M is None or not 0.9<np.hypot(M[0,0],M[1,0])<1.1: return 0
    return int(inl.sum())
P=[prep(t[2],3) for t in T]
if len(sys.argv)>3:
    n=lambda x: np.pad(x,5,constant_values=128)
    cv2.imwrite(os.environ.get("LAB_DIR", "/tmp/fp-lab") + "/gabor.png",np.hstack([n(P[i][0]) for i in (0,1,30,31)]))
F=[sift.detectAndCompute(p[0],None) for p in P]
gen,imp,w=[],[],[]
for e in range(len(fingers)):
    enr=[i for i,t in enumerate(T) if t[0]==e and t[1]<ENR]
    for p,t in enumerate(T):
        if p in enr: continue
        s=max(ransac(F[p],F[q]) for q in enr)
        (gen if t[0]==e else imp).append(s)
        if t[0]!=e: w.append((s,f"{fingers[t[0]]}#{t[1]}->{fingers[e]}"))
gen,imp=np.array(gen),np.array(imp); w.sort(reverse=True)
print(f"gabor+sift enroll={ENR}: gen min {gen.min()} med {np.median(gen)} | imp mean {imp.mean():.1f} max {imp.max()} | GA>max {np.mean(gen>imp.max()):.0%}")
print("gen sorted",np.sort(gen)); print("worst",w[:6])
