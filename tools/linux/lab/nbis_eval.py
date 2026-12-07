import os
import sys,glob,os,subprocess,numpy as np,cv2
sys.path.insert(0,os.environ.get("LAB_DIR", "/tmp/fp-lab") ); sys.argv=[sys.argv[0]]+sys.argv[1:]
S=os.environ.get("LAB_DIR", "/tmp/fp-lab") 
ds=sys.argv[1]; ENR=int(sys.argv[2]); variant=sys.argv[3]; scale=float(sys.argv[4]); usemask=len(sys.argv)>5 and sys.argv[5]=="mask"
exec(open(S+"/feat_eval.py").read().split("sift=cv2.SIFT_create")[0].replace("ds=sys.argv[1]; ENR=int(sys.argv[2])",""))
H=[m.pipe(flat(t[2]).astype(np.float32)) for t in T]
Fm=np.mean(H,0); bl=cv2.GaussianBlur(np.abs(Fm),(0,0),2.0); mask=(bl<np.percentile(bl,75)).astype(np.float32); mask=cv2.GaussianBlur(mask,(0,0),1.0)
out=S+f"/nb_{variant}_{scale}"; os.makedirs(out,exist_ok=True); files=[]
for i,(t,h) in enumerate(zip(T,H)):
    g=gabor_enhance(h) if variant=="gabor" else h
    g=(g-np.percentile(g,1))/(np.percentile(g,99)-np.percentile(g,1))
    g=np.clip(g,0,1)
    if usemask: g=g*mask+0.5*(1-mask)
    g=cv2.resize((g*255).astype(np.uint8),None,fx=scale,fy=scale,interpolation=cv2.INTER_CUBIC)
    f=f"{out}/{i:03d}.pgm"; cv2.imwrite(f,g); files.append(f)
r=subprocess.run(["/home/swp/.cache/fingerprint-work/harness/nbis_imgs",str(14.4*scale)]+files,capture_output=True,text=True).stdout.split("\n")
mins={};Sc={}
for l in r:
    p=l.split()
    if not p: continue
    if p[0]=="MIN": mins[int(p[1])]=int(p[2])
    else: Sc[(int(p[1]),int(p[2]))]=int(p[3])
gen,imp=[],[]
for e in range(len(fingers)):
    enr=[i for i,t in enumerate(T) if t[0]==e and t[1]<ENR]
    for p,t in enumerate(T):
        if p in enr: continue
        s=max(Sc.get((p,q),0) for q in enr); (gen if t[0]==e else imp).append(s)
gen,imp=np.array(gen),np.array(imp)
mv=np.array(list(mins.values()))
print(f"{variant:6s} x{scale} mask={usemask}: minutiae med {np.median(mv):.0f} | gen med {np.median(gen):.0f} | imp max {imp.max()} | GA>max {np.mean(gen>imp.max()):.0%} | GA@24 {np.mean(gen>=24):.0%} FA@24 {np.mean(imp>=24):.1%} | GA@40 {np.mean(gen>=40):.0%} FA@40 {np.mean(imp>=40):.1%}",flush=True)
