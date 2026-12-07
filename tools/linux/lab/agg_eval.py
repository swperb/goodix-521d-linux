import os
import sys,numpy as np,cv2
S=os.environ.get("LAB_DIR", "/tmp/fp-lab") 
ds=sys.argv[1]; ENR=0
exec(open(S+"/feat_eval.py").read().split("sift=cv2.SIFT_create")[0].replace("ds=sys.argv[1]; ENR=int(sys.argv[2])",""))
import fp_eval_pipeline as ev
H=[m.pipe(flat(t[2]).astype(np.float32)) for t in T]
G=[gabor_enhance(h) for h in H]; G=[((g-g.mean())/g.std()).astype(np.float32) for g in G]
n=len(T); M=np.zeros((n,n))
for i in range(n):
    for j in range(n):
        if i!=j: M[i,j]=ev.corr(G[i],G[j],0.6)
np.save(S+"/M2.npy",M); np.save(S+"/lab2.npy",np.array([[t[0],t[1]] for t in T]))
