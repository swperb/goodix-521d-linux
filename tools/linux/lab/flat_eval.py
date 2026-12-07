import os
import sys,glob,os,numpy as np,cv2; sys.path.insert(0,"/home/swp/fingerprint-work/tools/linux"); import fp_match_lab as m, fp_eval_pipeline as ev
ds=sys.argv[1]; ENR=int(sys.argv[2]) if len(sys.argv)>2 else 5
a,b=np.load(os.environ.get("LAB_DIR", "/tmp/fp-lab") + "/flat_ab.npy")
raw=lambda d: np.mean([np.frombuffer(open(p,"rb").read()[-10240:],">u2").reshape(80,64).astype(np.float32) for p in sorted(glob.glob(d+"/frame-*.pgm"))[1:]],0)
fingers=sorted(os.listdir(ds)); T=[]
for fi,f in enumerate(fingers):
    for k,d in enumerate(sorted(glob.glob(f"{ds}/{f}/*/"))):
        if os.path.exists(d+"frame-0009.pgm"): T.append((fi,k,raw(d)))
flat=lambda r:(r-a)/np.where(np.abs(b)<0.05,0.05,b)
H=[m.pipe(flat(t[2]).astype(np.float32)) for t in T]
F=np.mean(H,0)
mask=(cv2.GaussianBlur(np.abs(F),(0,0),2.0)<np.percentile(cv2.GaussianBlur(np.abs(F),(0,0),2.0),70)).astype(np.float32)
mask=cv2.GaussianBlur(mask,(0,0),1.5)
print("mask keeps",f"{(mask>0.5).mean():.0%}")
def masked_ncc(P,E,M,angles=range(-30,31,3),maxshift=20):
    # NCC over overlap with masks, rotation + translation search via FFT is complex; do brute force on coarse grid
    h,w=P.shape; best=-1
    for ang in angles:
        R=cv2.getRotationMatrix2D((w/2,h/2),ang,1.0)
        Pr=cv2.warpAffine(P*M,R,(w,h)); Mr=cv2.warpAffine(M,R,(w,h))
        for dy in range(-maxshift,maxshift+1,2):
            for dx in range(-maxshift,maxshift+1,2):
                ys=slice(max(0,dy),min(h,h+dy)); yd=slice(max(0,-dy),min(h,h-dy))
                xs=slice(max(0,dx),min(w,w+dx)); xd=slice(max(0,-dx),min(w,w-dx))
                wgt=Mr[yd,xd]*M[ys,xs]
                if wgt.sum()<0.35*h*w: continue
                p=Pr[yd,xd]; e=E[ys,xs]*M[ys,xs]
                pm=(p*wgt).sum()/wgt.sum(); em=(e*wgt).sum()/wgt.sum()
                num=((p-pm)*(e-em)*wgt).sum(); den=np.sqrt(((p-pm)**2*wgt).sum()*((e-em)**2*wgt).sum())+1e-9
                best=max(best,num/den)
    return best*100
import itertools
def evaluate(name,fn,imgs):
    gen,imp=[],[]
    for e in range(len(fingers)):
        enr=[i for i,t in enumerate(T) if t[0]==e and t[1]<ENR]
        for p,t in enumerate(T):
            if p in enr: continue
            s=max(fn(imgs[p],imgs[q]) for q in enr); (gen if t[0]==e else imp).append(s)
    gen,imp=np.array(gen),np.array(imp)
    print(f"{name:14s} gen min {gen.min():5.1f} med {np.median(gen):5.1f} | imp mean {imp.mean():5.1f} sd {imp.std():4.1f} max {imp.max():5.1f} | GA>max {np.mean(gen>imp.max()):4.0%} z {(gen.min()-imp.mean())/imp.std():.1f}",flush=True)
    return gen,imp
imgs=[((h-h.mean())/h.std()).astype(np.float32) for h in H]
evaluate("flat corr70",lambda p,e: ev.corr(p,e,0.7),imgs)
evaluate("flat masked",lambda p,e: masked_ncc(p,e,mask),imgs)
