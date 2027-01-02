# BL-5C battery page under misuse and with parts failed. Node solver, implicit Euler, simple part models. An estimate, not a bench test.
import numpy as np,sys
from multiprocessing import Pool
def diode(v,Is=1e-9):
    u=min(v,.9); e=np.exp(max(u,-5)/.04); return Is*(e-1)+Is*e/.04*(v-u)   # straight line above 0.9 V
def nmos(vgs,vds,vth,k):  # conducts both ways, body diode source->drain
    s=1 if vds>=0 else -1; vg=vgs if vds>=0 else vgs-vds; V=abs(vds); ov=.05*np.log1p(np.exp(np.clip((vg-vth)/.05,-60,60))); I=k*ov*V/(1+V/max(ov,1e-6)*.5); return s*I-diode(-vds)
def pmos(vgs,vds,vth,k): return -nmos(-vgs,-vds,vth,k)

N=["VBAT","PACK","CF","CN","RG","RS","RD","PD","SN","M"]; ix={n:i for i,n in enumerate(N)}; GND=-1
def charger_on(T1,T2):
    # U22 window on TH1 (about 2 to 44 C) AND U25's own limits on TH2 (50 uA into thermistor with 243k across it). "open"/"short" are broken sensors.
    def rt(T): return 1e9 if T=="open" else 1. if T=="short" else 1e4*np.exp(3435*(1/(T+273.15)-1/298.15))
    a=rt(T1); q=a/(a+1e4); w=.3397<q<.7133          # 34.0/(28.7+37.4+34.0), 71.4/100.1
    b=1/(1/rt(T2)+1/243e3); v=50e-6*b
    return w,.178<v<1.230
def run(cell,vbus=0,door=1,T1=25,T2=25,load=.3,axp=1.,vaxp=4.2,chg=1,seq=(),fail=(),v0=.017,VP=.9,VN=1.2,voi=.1,voc=.05,rs=.05,kq3=67,rcell=.15,tail=.12,cn0=0.):
    st=dict(cell=cell,vbus=vbus,door=door,T1=T1,T2=T2,load=load,axp=axp,vaxp=vaxp,chg=chg,short=None); fail=set(fail)
    n=len(N); C=np.diag(np.full(n,3e-9)); C[ix["RG"],ix["RG"]]=C[ix["RD"],ix["RD"]]=3e-10
    def cap(a,b,c):
        p=ix[a]; C[p,p]+=c
        if b: q=ix[b]; C[q,q]+=c; C[p,q]-=c; C[q,p]-=c
    cap("RG","CF",2e-10); cap("CN",None,47e-6); cap("VBAT",None,44e-6); cap("PACK",None,5.7e-6); cap("CF","CN",1e-7); cap("RS","CN",1e-7); cap("RG","M",1e-8); cap("PACK","CN",1e-7)
    od=0; oc=1; tocp=tsc=trec=tcc=tuv=u27=0.; cclat=0; u29=0.; t=0.; h=2e-6; k=0; tend=(seq[-1][0] if seq else 0)+tail; peak=chgpk=dispk=qa=0.; ntrip=0; v=np.zeros(n); v[ix["CN"]]=v[ix["CF"]]=v[ix["RS"]]=v[ix["RD"]]=cn0; ld=0
    def I(v,od,oc):
        f=np.zeros(n); g=lambda a:0. if a=="GND" else v[ix[a]]
        def el(a,b,i):
            if a!="GND": f[ix[a]]-=i
            if b!="GND": f[ix[b]]+=i
        r=lambda a,b,R: el(a,b,(g(a)-g(b))/R)
        if st["cell"] is not None: el("CN","CF",(st["cell"]-(g("CF")-g("CN")))/rcell)
        ic=(g("CF")-g("M"))/.01 if "Q1" in fail else pmos(g("RG")-g("M"),g("CF")-g("M"),VP,12)
        el("CF","M",ic)
        el("PACK","M",(g("PACK")-g("M"))/.01 if "Q5" in fail else pmos(g("RG")-g("M"),g("PACK")-g("M"),VP,12))
        r("RG","M",3.3e5); r("RG","RD",4700); r("RS","CN",2.2e6); r("CF","CN",3.3e5); el("CN","RS",diode(g("CN")-g("RS"),1e-7))
        if st["door"] or "SW1" in fail: r("CF","RS",4.7e4)
        el("RD","CN",nmos(g("RS")-g("CN") if u27>.01 and (st["door"] or "SW1" in fail) else 0,g("RD")-g("CN"),VN,.2))
        vc=g("PACK")-g("CN")
        el("PD","CN",(g("PD")-g("CN"))/.02 if "Q3" in fail else nmos(vc if od else 0,g("PD")-g("CN"),1.,kq3)); el("PD","SN",(g("PD")-g("SN"))/.02 if "Q3" in fail else nmos((g("PACK") if oc else g("SN"))-g("SN"),g("PD")-g("SN"),1.,kq3))
        r("SN","GND",rs); (r("CN","GND",1e3) if not st["door"] and "SW1" not in fail else None); (r("PACK","GND",3e5) if not od else None); el("PACK","GND",(1e-4 if u29<1 and u27>.01 else 1e-6)*np.clip(g("PACK"),0,1))   # U29 and U24 supply current, about 0.1 mA
        d=g("PACK")-g("VBAT")
        if {"U24","U30"}<=fail: r("PACK","VBAT",.3)
        else: x=np.clip((d-v0)/.002,-60,400); i_=.002*np.log1p(np.exp(x))/.4 if x<60 else (d-v0)/.4; i_=i_ if "U29" in fail else 0. if u29>=1 or u27<=.01 else min(i_,1.3+.05*max(d,0)); el("PACK","VBAT",min(i_,2.6))   # U29 (1.3 A, latches off) then U24
        if st["vbus"]:
            el("GND","VBAT",st["axp"]*np.clip((st["vaxp"]-g("VBAT"))/.05,0,1))
            p=g("PACK")
            w,ts=charger_on(st["T1"],st["T2"]); w=w or "U22" in fail or "U28" in fail   # U28 passes at most 0.374 A and follows U22
            if "U25" in fail: el("GND","PACK",(.374 if "U28" not in fail else 1.5)*np.clip((5.1-p)/.3,0,1) if w else 0.)
            elif st["chg"] and w and ts: el("GND","PACK",np.interp(p,[.7,.9,2.45,2.55],[.015,.04,.04,.2])*np.clip((4.2-p)/.03,0,1))
        else: el("VBAT","GND",st["load"]*np.clip((g("VBAT")-2.6)/.1,0,1))
        if st["short"]: r("VBAT","GND",st["short"])
        for a in N: r(a,"GND",1e9)
        return f,ic
    its=0
    while t<tend:
        its+=1
        if its>6000: raise SystemExit("stuck")
        while k<len(seq) and t>=seq[k][0]: st.update(seq[k][1]); h=2e-7; k+=1
        vc=v[ix["PACK"]]-v[ix["CN"]]; cs=-v[ix["CN"]]
        if "U3" not in fail:
            tuv=tuv+h if vc<2.8 else 0                                   # BQ29737: 4.25 / 2.80 V, 16 ms overload both ways, 0.25 ms short, 8 ms recovery
            if tuv>.096: od=0
            tocp=tocp+h if cs>voi and od else 0; tsc=tsc+h if cs>.3 and od else 0
            if tocp>.016 or tsc>2.5e-4: od=0; trec=0; ntrip+=1
            if not od: trec=trec+h if vc-cs>1.3 and vc>2.9 else 0
            if not od and trec>.008: od=1; tocp=tsc=0
            tcc=tcc+h if -cs>voc and oc else 0
            if tcc>.016: cclat=1
            if cclat and not st["vbus"]: cclat=0; tcc=0
            oc=0 if cclat or vc>4.25 or (not oc and vc>4.15) else 1
        d_=v[ix["PACK"]]-v[ix["VBAT"]]
        if u29<1: u29=u29+h/.0075 if (d_-v0)/.4>1.3 else 0.
        if u27<=.01 or (st["vbus"] and not ld): u29=0.                     # door opened (U27 low) or USB-C just plugged in resets it
        ld=st["vbus"]
        rs_=v[ix["RS"]]-v[ix["CN"]]; u27=(u27+h if rs_>2.63+(.026 if u27==0 else 0) else 0.)    # real part waits 0.2 s; 10 ms here to save time
        if k<len(seq): h=min(h,max(seq[k][0]-t,2e-7))
        w=v.copy()
        for _ in range(100):
            F,ic=I(w,od,oc); res=C@(w-v)/h-F; J=np.zeros((n,n))
            for m in range(n): e=np.zeros(n); e[m]=1e-6; J[:,m]=-(I(w+e,od,oc)[0]-F)/1e-6
            d=np.clip(np.linalg.solve(J+C/h,-res),-.3,.3); a=1.; n0=abs(res).sum()
            while a>1e-3 and abs(C@(w+a*d-v)/h-I(w+a*d,od,oc)[0]).sum()>n0*(1-1e-4*a)+1e-10: a/=2
            w=w+a*d
            if abs(a*d).max()<1e-6 and a>.9 or n0<1e-9: break
        else:
            h/=4
            if h<1e-12: raise SystemExit("no convergence")
            continue
        v=w; t+=h; qa+=(abs(ic)*h if t>tend-.06 else 0); h=min(h*1.4,1e-3); ic=I(v,od,oc)[1]; peak=max(peak,abs(ic))
        if t>.005: chgpk=max(chgpk,-ic); dispk=max(dispk,ic)
    return dict(Icell=ic,Iavg=qa/.06,trips=ntrip,Ipeak=peak,VBAT=v[0],contacts=v[ix["CF"]]-v[ix["CN"]])
on=lambda r:r["Icell"]>.2; off=lambda r:abs(r["Icell"])<2e-3; slow=lambda r:-.235<r["Icell"]<-.15; quiet=lambda r:off(r) and r["Ipeak"]<.1; dead=lambda r:off(r) and abs(r["contacts"])<.6
L=[("on battery, 0.3 A",on,dict(cell=3.7)),("on battery, 0.9 A, everything busy",lambda r:r["Icell"]>.8,dict(cell=3.7,load=.9)),
("charging, Waveshare charger idle",slow,dict(cell=3.7,vbus=1,axp=0)),("charging, Waveshare charger set to 1 A by firmware",slow,dict(cell=3.7,vbus=1,axp=1.)),
("same, 3.0 V cell",slow,dict(cell=3.0,vbus=1)),("low cell 2.75 V: charges",slow,dict(cell=2.75,vbus=1)),("cell below 2.55 V: refused",off,dict(cell=2.5,vbus=1)),("run-flat 2.3 V cell: refused",off,dict(cell=2.3,vbus=1)),("2.5 V cell on battery: disconnected",off,dict(cell=2.5)),
("worst one-way valve, 1 A Waveshare charger",lambda r:-.35<r["Icell"]<-.15,dict(cell=3.7,vbus=1,v0=-.014)),
("full cell 4.2 V",off,dict(cell=4.2,vbus=1)),("dead cell 0.5 V",off,dict(cell=.5,vbus=1)),
("backwards, no USB",quiet,dict(cell=-4.2)),("backwards, USB in",quiet,dict(cell=-4.2,vbus=1)),
("50 C, USB in",off,dict(cell=3.7,vbus=1,T1=50,T2=50)),("-3 C, USB in",off,dict(cell=3.7,vbus=1,T1=-3,T2=-3)),("50 C, on battery still runs",on,dict(cell=3.7,T1=50,T2=50)),
("sensor 1 wire broken",off,dict(cell=3.7,vbus=1,T1="open")),("sensor 1 shorted",off,dict(cell=3.7,vbus=1,T1="short")),("sensor 2 wire broken",off,dict(cell=3.7,vbus=1,T2="open")),("sensor 2 shorted",off,dict(cell=3.7,vbus=1,T2="short")),
("door open, 2 A wanted",off,dict(cell=4.2,door=0,load=2)),("door open, USB in",off,dict(cell=3.7,vbus=1,door=0)),("door opened while running at 0.9 A",off,dict(cell=3.9,load=.9,seq=[(.05,dict(door=0))])),
("no battery, USB in: contacts dead",dead,dict(cell=None,vbus=1)),("no battery, USB in, door open: contacts dead",dead,dict(cell=None,vbus=1,door=0)),
("no battery, runs from USB",lambda r:off(r) and r["VBAT"]>4,dict(cell=None,vbus=1)),
("swap with USB in, new one backwards",quiet,dict(cell=None,vbus=1,door=0,seq=[(.05,dict(cell=-4.2)),(.1,dict(door=1))])),
("swap with USB in, new one right",slow,dict(cell=None,vbus=1,door=0,seq=[(.05,dict(cell=3.7)),(.1,dict(door=1))])),
("USB pulled while charging: keeps running",on,dict(cell=3.7,vbus=1,seq=[(.05,dict(vbus=0))])),
("hard short inside the unit: stays off",lambda r:off(r) and r["Iavg"]<.01,dict(cell=4.2,seq=[(.05,dict(short=.05))])),("3 A overload: stays off",lambda r:off(r) and r["Iavg"]<.01,dict(cell=4.2,seq=[(.05,dict(load=3.))])),("1.5 A overload: stays off",lambda r:off(r) and r["Iavg"]<.01,dict(cell=3.7,seq=[(.05,dict(load=1.5))])),
("overload, then door opened and locked again: runs",on,dict(cell=3.9,seq=[(.05,dict(load=3.)),(.1,dict(load=.3,door=0)),(.3,dict(door=1))])),
("FAILED overload switch, hard short: U3 cuts and retries",lambda r:r["trips"]>0 and r["Iavg"]<2.1,dict(cell=4.2,fail=["U29"],seq=[(.05,dict(short=.05))])),
("FAILED one-way valve, firmware asks 1 A: the second valve blocks",slow,dict(cell=3.7,vbus=1,fail=["U24"])),("FAILED second valve, the same",slow,dict(cell=3.7,vbus=1,fail=["U30"])),
("TWO FAULTS, both valves shorted, firmware asks 1 A: cut off by U3",off,dict(cell=3.7,vbus=1,fail=["U24","U30"])),
("overload switch trips, USB-C plugged in and pulled: runs again",on,dict(cell=3.9,seq=[(.05,dict(load=3.)),(.1,dict(load=.3)),(.15,dict(vbus=1)),(.25,dict(vbus=0))])),
("fresh battery after a flat one, no USB: starts",on,dict(cell=None,door=0,cn0=-3.,seq=[(.4,dict(cell=3.7)),(.5,dict(door=1))])),
("same, fresh battery full",on,dict(cell=None,door=0,cn0=-3.,seq=[(.4,dict(cell=4.2)),(.5,dict(door=1))])),
("battery vanishes while charging, door then opened: contacts dead",dead,dict(cell=3.7,vbus=1,seq=[(.05,dict(cell=None)),(.1,dict(door=0))],tail=.3)),
("battery vanishes, door opened, new one in backwards, door locked",quiet,dict(cell=None,vbus=1,seq=[(.1,dict(door=0)),(.3,dict(cell=-4.2)),(.4,dict(door=1))])),
("FAILED charger stuck on, nearly full cell",off,dict(cell=4.22,vbus=1,fail=["U25"])),("FAILED charger stuck on, half full: held to 0.37 A by U28",lambda r:-.4<r["Icell"]<-.2,dict(cell=3.7,vbus=1,fail=["U25"])),
("FAILED charger stuck on, 50 C",off,dict(cell=3.7,vbus=1,T1=50,T2=50,fail=["U25"])),("FAILED charger stuck on, -3 C",off,dict(cell=3.7,vbus=1,T1=-3,T2=-3,fail=["U25"])),
("FAILED second limit shorted: charger still 0.2 A",slow,dict(cell=3.7,vbus=1,fail=["U28"])),("FAILED U22 stuck on, 65 C: charger's own sensor stops it",off,dict(cell=3.7,vbus=1,T1=65,T2=65,fail=["U22"])),
("FAILED Q1 and backwards: charger drops to its 40 mA short-circuit level",lambda r:abs(r["Icell"])<.045,dict(cell=-4.2,vbus=1,fail=["Q1"])),("FAILED Q5, backwards",quiet,dict(cell=-4.2,vbus=1,fail=["Q5"])),
("FAILED door switch stuck closed, backwards",quiet,dict(cell=-4.2,vbus=1,fail=["SW1"]))]
for a,b in((.5,.8),(.5,1.5),(1.3,.8),(1.3,1.5)):
    q=dict(VP=a,VN=b); z=f" [parts at limits {a}/{b} V]"
    L+=[("charging"+z,slow,dict(cell=3.0,vbus=1,**q)),("backwards, USB in"+z,quiet,dict(cell=-4.2,vbus=1,**q)),("door open"+z,off,dict(cell=4.2,door=0,load=1,**q)),("no battery, contacts dead"+z,dead,dict(cell=None,vbus=1,**q))]
def one(i):
    n,w,k=L[i]
    try: r=run(**k)
    except SystemExit as e: return f"BAD {n}: {e}"
    return ("OK  " if w(r) else "BAD ")+n+"  "+str({a:round(float(b),3) for a,b in r.items()})
if __name__=="__main__":
    with Pool(8) as p: o=p.map(one,range(len(L)),chunksize=1)
    print("\n".join(o)); print("FINAL:",sum(x[:3]=="OK " for x in o),"of",len(o),"as intended")
    # Limits at the edges of the parts' tolerances, from their data sheets
    print("charge current 0.%d to 0.%d A (BQ24040, 2.70k 1%%)"%(510/2.727,570/2.673))
    print("charge current if the charger chip fails: at most %.2f A (U28, R95 80.6k 1%%)"%(22.98/79.8**.94))
    print("overload switch U29 %.2f to %.2f A"%(25.23/20.2**1.016,22.98/19.8**.94))
    lo,hi=.0495+.0079,.0505+.023; print("overload trip %.2f to %.2f A, charge overcurrent trip %.2f to %.2f A (BQ29737 +-15 mV, CSD83325L 7.9-23 mOhm, R90)"%(.085/hi,.115/lo,.035/hi,.065/lo))
    lo,hi=25230/111.1**1.016,22980/108.9**.94; print("USB ports together on battery %.0f to %.0f mA; from the cell at most %.2f A at 3.3 V, 85%%"%(lo,hi,hi/1e3*5.1/.85/3.3))
