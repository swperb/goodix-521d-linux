import os
import sys,numpy as np,cv2
S=os.environ.get("LAB_DIR", "/tmp/fp-lab") 
args=sys.argv[1:]; ds,ENR=args[0],int(args[1])
exec(open(S+"/feat_eval.py").read().split("sift=cv2.SIFT_create")[0].replace("ds=sys.argv[1]; ENR=int(sys.argv[2])",""))
import fp_eval_pipeline as ev
H=[m.pipe(flat(t[2]).astype(np.float32)) for t in T]
G=[gabor_enhance(h) for h in H]
G=[((g-g.mean())/g.std()).astype(np.float32) for g in G]
Fm=np.mean(G,0); print("gabor common-pattern corr", np.mean([np.corrcoef(g.ravel(),Fm.ravel())[0,1] for g in G]).round(3))
for frac in (0.6,0.75):
    gen,imp,w=[],[],[]
    for e in range(len(fingers)):
        enr=[i for i,t in enumerate(T) if t[0]==e and t[1]<ENR]
        for p,t in enumerate(T):
            if p in enr: continue
            s=max(ev.corr(G[p],G[q],frac) for q in enr); (gen if t[0]==e else imp).append(s)
            if t[0]!=e: w.append((round(s,1),f"{fingers[t[0]]}#{t[1]}->{fingers[e]}"))
    gen,imp=np.array(gen),np.array(imp); w.sort(reverse=True)
    print(f"gabor corr frac={frac} enroll={ENR}: gen min {gen.min():.1f} med {np.median(gen):.1f} | imp mean {imp.mean():.1f} sd {imp.std():.1f} max {imp.max():.1f} | GA>max {np.mean(gen>imp.max()):.0%}",flush=True)
    print("   gen sorted",np.round(np.sort(gen)).astype(int)); print("   worst",w[:4])
