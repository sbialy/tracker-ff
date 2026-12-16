import re,sys,os
HERE=os.path.dirname(os.path.abspath(__file__))
IMG=os.path.join(HERE,"..","..","..","core","libs","images")+os.sep   # the stock logos without FF (generator input), the result goes to core/libs/images/ff
def load(name,w,h):
    t=open(IMG+name+".h").read()
    body=t[t.index('{',t.index('const')):]
    vals=[int(x) for x in re.findall(r'\b\d+\b',body)]
    stride=(w+3)//4
    vals=vals[:stride*h]
    assert len(vals)==stride*h,(name,len(vals),stride*h)
    px=[[ (vals[y*stride+x//4]>>(6-2*(x%4)))&3 for x in range(w)] for y in range(h)]
    return px
def pack(px):
    h=len(px);w=len(px[0]);stride=(w+3)//4;out=[]
    for y in range(h):
        for b in range(stride):
            v=0
            for k in range(4):
                x=b*4+k
                v|=(px[y][x] if x<w else 0)<<(6-2*k)
            out.append(v)
    return out
ENG=["acd","fat","vap","wtfm","perc"]
def get(e,size):
    return load(e+("_mini_nomark_80x29_L2" if size=="p" else "_med_108x40_L2"),80 if size=="p" else 108,29 if size=="p" else 40)
if __name__=="__main__":
    for e in ENG:
        for s in "pe":
            px=get(e,s)
            print(e,s)
            for r in px: print("".join(" .+#"[v] for v in r))
