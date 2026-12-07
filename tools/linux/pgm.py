import struct, sys, glob, os, statistics
def load(path):
    d=open(path,'rb').read()
    # header: P5\nW H\n4095\n
    parts=d.split(b'\n',3)
    w,h=map(int,parts[1].split()); body=parts[3]
    px=list(struct.unpack('>%dH'%(w*h), body[:w*h*2]))
    return w,h,px
if __name__=='__main__':
    for p in sorted(glob.glob(sys.argv[1]+'/frame-*.pgm')):
        w,h,px=load(p)
        print(os.path.basename(p), w,h, min(px), max(px), round(statistics.mean(px)), round(statistics.pstdev(px)))
