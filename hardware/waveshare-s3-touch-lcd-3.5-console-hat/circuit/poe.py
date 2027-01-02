# PoE plugged into a console jack: every current path from the circuit data, with worst heat in each part.
# Calculation from datasheet limits, not a bench test. Blocker (TBU-CA025-200): opens at 0.2-0.4 A, stays open only above 12-20 V across it.
# Fuse (0ZCJ0005FF2E): 3.6-50 ohm, 60 V, can hold 0.05 A for ever, trips for sure by 0.15 A. Clamp 11.1-12.3 V. Loop resistor 3.3k 2 W.
from net import P
H={"1/2 and 3/6":("12","36"),"4/5 and 7/8 (usual passive)":("45","78"),"1/2+3/6 against 4/5+7/8":("1236","4578"),"1/2+4/5 against 3/6+7/8":("1245","3678"),"all pins against the unit's ground":("12345678","G"),"4/5 against the unit's ground":("45","G")}
nets={p:n for p,n,_ in P["J2"]["left"]+P["J2"]["right"]}
E=[(r,p["left"][0][1],p["right"][0][1]) for r,p in P.items() if "J2_P" in str(p) and len(p["left"])==1 and r[0]!="J"]+[(r,p["left"][0][1],p["right"][0][1]) for r,p in P.items() if r[0]=="Z" and "J2_" in str(p)]+[("clamp","J2_S3","GND"),("clamp","J2_S6","GND")]
def paths(a,b):
    out=[]
    def go(x,seen,tr):
        if x in b and tr: out.append(tr); return
        for r,p,q in E:
            for u,v in((p,q),(q,p)):
                if u==x and v not in seen and v not in a: go(v,seen|{v},tr+[r])
    for n in sorted(a): go(n,{n},[])
    return out
ok=True
for name,(hi,lo) in H.items():
    a={nets[c] for c in hi}; b={"GND"} if lo=="G" else {nets[c] for c in lo}; ps=paths(a,b)
    print(name+":", "no path" if not ps else "")
    for p in ps:
        line=[]; nf=sum(r[0]=="F" for r in p); nz=sum(r[0]=="Z" for r in p); nc=p.count("clamp")
        for V in (12,18,24,48,57):
            if p[0][0]=="R": w=V*V/3300; ok&=w<2*.8; line.append(f"{V} V {w:.2f} W"); continue
            d=max(0,V-nc*11.1)
            # largest steady current for which the fuse may still be cold, over its resistance range
            lo_i=d/(nf*50+nz*5); hi_i=d/(nf*3.6+nz*4)
            if lo_i>=.15: s="fuse trips"
            else:
                i=min(hi_i,.15); s=f"up to {i*1000:.0f} mA" if i<.15 else "up to 150 mA, then trips"
                wz=i*i*5; wc=12.3*i*(nc>0); ok&=wz<.3 and wc<2
                if nc and i>0: s+=f", clamp {wc:.1f} W"
            ok&=V<60; line.append(f"{V} V {s}")
        print("   ","+".join(p),"|","; ".join(line))
print("ALL WITHIN LIMITS ON PAPER" if ok else "PROBLEM")
