import sys,os; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from net import P
from collections import defaultdict
N=defaultdict(list); bad=[]
for r,p in P.items():
    for pin,net,k in p["left"]+p["right"]:
        if k=="nc": assert net is None; continue
        N[net].append((r,pin,k))
for net,c in N.items():
    ks=[k for *_,k in c]
    if len(c)<2: bad.append(f"{net}: only {c}")
    drv=[x for x in c if x[2]=="out"]
    if len(drv)>1 and net!="SPI_MISO": bad.append(f"{net}: two drivers {drv}")
    if "in" in ks and not any(k in("out","io","pwr","gnd","oc","pas") for k in ks): bad.append(f"{net}: undriven")
    if "oc" in ks and not any(r[0]=="R" for r,*_ in c): bad.append(f"{net}: open drain, no pull-up")
if "J3_P3" not in N: bad.append("x")
# behaviour of the swap, from MAX3221E tables 7-1, 7-2: driver on if FORCEOFF=1; receiver on if EN=0
def pins(ref): return {a:b for a,b,_ in P[ref]["left"]+P[ref]["right"]}
for i in range(1,5):
    for name,st,tx,rx in(("network",{"NET":1,"SRV":0},6,3),("server",{"NET":0,"SRV":1},3,6),("off/listen",{"NET":0,"SRV":0},None,None)):
        d=[];l=[]
        for u in(f"U{12+2*i}",f"U{13+2*i}"):
            q=pins(u); lv=lambda x:st[q[x][:3]]
            if lv("FORCEOFF"): d.append(int(q["DOUT"][-1]))
            if not lv("EN (low = on)"): l.append(int(q["RIN"][-1]))
        ok=(d==[tx] and l==[rx]) if tx else (d==[] and sorted(l)==[3,6])
        print(f"console {i} {name}: sends on {d}, listens on {l}", "OK" if ok else "BAD")
        if not ok: bad.append("swap")
# blue cable rj->db9 ; server DTE inputs 2(RXD) 6 8, outputs 3(TXD) 4 7
blue={1:8,2:6,3:2,4:5,5:5,6:3,7:4,8:7}
assert blue[3]==2 and blue[6]==3
for a,b in((1,8),(2,7)): print("handshake loop: server DB9",blue[b],"->",blue[a]); assert blue[b] in(4,7) and blue[a] in(6,8)
b=lambda r:{x:y for x,y,_ in P[r]["left"]+P[r]["right"]}
assert b("Q2")["S"]=="DOOR_N" and b("SW1")["B common"]=="CELL_N"==b("U3")["VSS"]==b("Q3")["S1"] and b("Q3")["S2"]=="SENSE" and b("Q1")=={"D":"CELL_F","G":"REV_G","S":"CELL_M"} and b("Q5")=={"D":"PACK","G":"REV_G","S":"CELL_M"}
# the Waveshare charger (VBAT) must reach the cell side only through the one-way valve U24
def reach(a,skip):
    seen={a}; todo=[a]
    while todo:
        x=todo.pop()
        for r,p in P.items():
            ns=[q for _,q,k in p["left"]+p["right"] if k in("pas","pwr")]
            if r in skip or x not in ns: continue
            for q in ns:
                if q not in seen and q not in("GND","3V3"): seen.add(q); todo.append(q)
    return seen
for v in("U24","U30"):
    h=reach("VBAT",{v,"U4","J1"}|{r for r in P if r[0]=="L"}); assert not h&{"PACK","CELL_M","CELL_F","CELL_P"},(v,h)
print("with either one-way valve shorted, the other still blocks OK")
hit=reach("VBAT",{"U24","U30","U4","J1"}|{r for r in P if r[0]=="L"}); assert not hit&{"VALVE_IN","VALVE_MID","PACK","CELL_M","CELL_F","CELL_P"},hit; print("Waveshare charger reaches the battery only through U24 and U30, which block that way OK")
assert b("U25")["ISET2"]=="GND" and b("U25")["IN"]=="CHG_IN" and b("U25")["OUT"]=="PACK"
assert b("U28")["IN"]=="VBUS_SAFE" and b("U28")["OUT"]=="CHG_IN" and b("U28")["EN"]=="TEMP_GOOD" and not [x for x in N["CHG_IN"] if x[0][0]!="C" and x[0] not in("U25","U28")]
assert not [x for n in("TEMP_OK","TEMP_GOOD") for x in N[n] if x[0] in("U1","J1")]; print("no firmware line touches the temperature cutoff OK")
assert b("U27")=={"VDD":"REV_S","GND":"CELL_N","RESET":"REV_ON"} and b("Q2")["G"]=="REV_ON"
for i in range(1,5): assert {x[0] for x in N[f"U{i}_VC"]}=={f"J{5+i}",f"F5{i}"}
assert b("Q3")["G1"]==b("U3")["DOUT"] and b("Q3")["G2"]==b("U3")["COUT"]; print("battery references OK")
# PoE: from every RJ45 pin, nothing may be reached except through a TBU
for i in range(1,5):
    for pin,net,_ in P[f"J{i+1}"]["left"]+P[f"J{i+1}"]["right"]:
        seen={net}; todo=[net]; hit=set()
        while todo:
            x=todo.pop()
            for r,p in P.items():
                ns=[q for _,q,_ in p["left"]+p["right"]]
                if x in ns:
                    if r[0]=="Z": hit.add(r); continue
                    assert r[0] in "FJR",(pin,r,x)
                    if r[0] in "FR":
                        for q in ns:
                            if q not in seen: seen.add(q); todo.append(q)
        assert "GND" not in seen and (hit or pin in "1278")
print("every RJ45 path is behind a blocker or a 3.3k resistor OK")
used=[n for _,n,k in P["J1"]["left"]+P["J1"]["right"] if k=="io"]; assert len(used)==len(set(used)); print("GPIO lines used:",len(used))
import collections
print("parts",len(P),"nets",len(N)); print("PROBLEMS:",bad or "none"); print(collections.Counter(p["val"].split(",")[0] for p in P.values()).most_common(8))
