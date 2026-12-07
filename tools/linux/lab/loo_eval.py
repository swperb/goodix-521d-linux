import os
import sys,numpy as np,cv2,itertools
S=os.environ.get("LAB_DIR", "/tmp/fp-lab") 
ds=sys.argv[1]; ENR=0; mode=sys.argv[2]
exec(open(S+"/feat_eval.py").read().split("sift=cv2.SIFT_create")[0].replace("ds=sys.argv[1]; ENR=int(sys.argv[2])",""))
import fp_eval_pipeline as ev
H=[m.pipe(flat(t[2]).astype(np.float32)) for t in T]; L=np.array([t[0] for t in T]); n=len(T); nf=len(fingers)
def clean(h,F):
    A=np.c_[F.ravel(),np.ones(h.size)]; r=h-(A@np.linalg.lstsq(A,h.ravel(),rcond=None)[0]).reshape(h.shape)
    if mode=="gabor": r=gabor_enhance(r.astype(np.float32))
    return ((r-r.mean())/r.std()).astype(np.float32)
cache={}
def img(i,excl):
    k=(i,excl)
    if k not in cache:
        F=np.mean([H[j] for j in range(n) if L[j] not in excl],0); cache[k]=clean(H[i],F)
    return cache[k]
M=np.zeros((n,n))
for i in range(n):
    for j in range(n):
        if i==j: continue
        excl=tuple(sorted({L[i],L[j]}))
        M[i,j]=ev.corr(img(i,excl),img(j,excl),0.6)
np.save(S+f"/M_loo_{mode}.npy",M)
for ne in (5,10):
  for agg in ("max","top3","mean"):
    gen,imp=[],[]
    for e in range(nf):
        enr=[i for i in range(n) if L[i]==e and T[i][1]<ne]
        if len(enr)<ne: continue
        for p in range(n):
            if p in enr: continue
            s=np.sort(M[p,enr])[::-1]; v={"max":s[0],"top3":s[:3].mean(),"mean":s.mean()}[agg]
            (gen if L[p]==e else imp).append(v)
    gen,imp=np.array(gen),np.array(imp)
    print(f"{mode} enroll {ne:2d} {agg:4s}: gen med {np.median(gen):.0f} | imp mean {imp.mean():.0f} max {imp.max():.0f} | GA at imp-max {np.mean(gen>imp.max()):4.0%} | GA at 1%FA {np.mean(gen>np.percentile(imp,99)):4.0%}",flush=True)
