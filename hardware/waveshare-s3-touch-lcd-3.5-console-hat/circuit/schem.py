import sys,os; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import matplotlib; matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.backends.backend_pdf import PdfPages
from matplotlib.patches import Rectangle,FancyBboxPatch
from design import D,NAMES,P as OLD
P={}
def order(k): 
    import re; m=re.match(r"\d+",k); return int(m[0]) if m else 999
SH={"R98":"Header and control","C94":"USB host and hub","D61":"USB host and hub","Q4":"Battery limits"}
NAMES["Q3"]=NAMES["Q4"]={"1":"D","2":"D","3":"G","4":"S","5":"D","6":"D","7":"S","8":"D"}
NAMES["J1"]={n.split()[0]:n.split(" ",1)[1] for n,_,_ in OLD["J1"]["left"]+OLD["J1"]["right"]}
for r,d in D.items():
    if r[:2] in("TP","FI") or r=="J2": continue
    sheet=SH.get(r) or OLD[r]["sheet"]; pp=d["pads"]; ks=sorted(pp,key=order)
    if r in("D60","D61"): ks=["1","3"]
    it=[(f"{k} {NAMES.get(r,{}).get(k,'')}".strip(),pp[k],"") for k in ks]; h=(len(it)+1)//2
    if r=="J1": L,R=[x for x in it if int(x[0].split()[0])%2],[x for x in it if not int(x[0].split()[0])%2]
    else: L,R=it[:h],it[h:]
    P[r]=dict(val=d["val"],sheet=sheet,left=L,right=R)
for i in range(1,5):
    q=D["J2"]["pads"]; P[f"J{i+1}"]=dict(val=f"RJ45 console {i}, socket {5-i} of block J2",sheet=OLD[f"J{i+1}"]["sheet"],left=[(str(a),q[f"{5-i}_{a}"],"") for a in range(1,5)],right=[(str(a),q[f"{5-i}_{a}"],"") for a in range(5,9)])

plt.rcParams["font.family"]="Arial"; plt.rcParams["pdf.fonttype"]=42
W,H=17,11; INK="#1d2630"; RAIL={"3V3":"#b3261e","VBAT":"#b3261e","VBUS":"#b3261e","5V_USB":"#b3261e","5V_BOOST":"#b3261e","5V_BAT":"#b3261e","PACK":"#b3261e","VALVE_MID":"#b3261e","VALVE_IN":"#b3261e","CHG_IN":"#b3261e","VBUS_SAFE":"#b3261e","GND":"#4a5560"}
col=lambda n:RAIL.get(n,"#0b5cad")
sheets=[]
for p in OLD.values():
    if p["sheet"] not in("changes",) and p["sheet"] not in sheets: sheets.append(p["sheet"])
N=len(sheets)+1
def page(t,k):
    f=plt.figure(figsize=(W,H)); a=f.add_axes([0,0,1,1]); a.set_xlim(0,W); a.set_ylim(0,H); a.axis("off")
    a.add_patch(Rectangle((.3,.3),W-.6,H-.6,fill=False,ec=INK,lw=1))
    a.text(.6,H-.75,t,size=20,weight="bold",color=INK,va="center"); a.text(W-.6,.5,f"Console HAT board R1, 2027-01-02, test units    Page {k} of {N}",size=9,ha="right",color=INK)
    return f,a
def box(a,x,y,ref,p,w=2.5):
    n=max(len(p["left"]),len(p["right"])); h=n*.3+.2
    a.text(x+w/2,y+.13,f"{ref}  {p['val']}",size=8.6,weight="bold",ha="center",color=INK)
    a.add_patch(Rectangle((x,y-h),w,h,fc="#f4f6f8",ec=INK,lw=1.2))
    for side,ps in((0,p["left"]),(1,p["right"])):
        for i,(pin,net,k) in enumerate(ps):
            yy=y-.25-i*.3; X=x+w*side; d=1 if side else -1
            a.plot([X,X+d*.35],[yy,yy],color=INK,lw=1); a.text(X-d*.07,yy,pin,size=7.4,va="center",ha="right" if side else "left",color=INK)
            a.text(X+d*.4,yy,net if net else "not used",size=7.8,va="center",ha="left" if side else "right",color=col(net) if net else "#8a949e",weight="bold" if net else "normal")
    return h
def small(a,x,y,ref,p):
    A,B=p["left"][0][1],p["right"][0][1]
    a.plot([x-.45,x-.2],[y,y],color=INK,lw=1); a.plot([x+.2,x+.45],[y,y],color=INK,lw=1)
    if ref[0]=="C":
        a.plot([x-.2,x-.04],[y,y],color=INK,lw=1);a.plot([x+.04,x+.2],[y,y],color=INK,lw=1)
        for d in(-.04,.04): a.plot([x+d]*2,[y-.11,y+.11],color=INK,lw=1.6)
    else: a.add_patch(Rectangle((x-.2,y-.07),.4,.14,fc="white",ec=INK,lw=1.1))
    a.text(x,y+.16,f"{ref} {p['val']}",size=7.2,ha="center",color=INK)
    a.text(x-.5,y,A,size=7.2,ha="right",va="center",color=col(A),weight="bold"); a.text(x+.5,y,B,size=7.2,ha="left",va="center",color=col(B),weight="bold")
NOTE={"Header and control":"NET1-4 and SRV1-4 pick each console port's setting. Both low = port only listens; that is the state at power-up. Never both high (firmware rule).\nIO0, IO45 and IO46 set how the chip boots, so nothing is connected to them. The camera connector shares most of these lines and must stay empty.",
"BL-5C battery":"The battery is optional. Without one the contacts stay dead and the unit runs from USB-C.\nQ1 and Q5 connect the battery only if it is the right way round, the door is locked home (SW1) AND the cell is above about 2.7 V (U27). A flatter cell is refused and never charged: replace it.\nOpening the door also empties the start capacitor (SW1 B open, 1k), so a fresh battery starts without USB-C even after a flat one. SW1 must have two separate poles.\nLast-resort parts right at the + contact: 2 A fuse F1 and 77 C breaker TC1. The board's own BAT socket must stay blocked and empty.",
"Battery limits":"Three separate current limits. U29 switches off at 1.2 to 1.4 A and normally stays off: plug in USB-C, or open and lock the battery door, to restart. At 1.16 to 1.39 A U3 may trip first and retry instead. U3 also cuts an overload at 1.2 to 2.0 A, and cuts charging at 0.5 to 1.1 A.\nU3 stops discharge at 2.80 V and charging at 4.25 V. C from GND to CELL_N lets U3 start on a fresh battery without USB-C; prove this on the bench.\nU24 and U30 are one-way valves in a row: the battery feeds the unit, but the Waveshare board's own charger cannot push current back into the battery, whatever its firmware is set to, even if one valve fails.",
"Battery charger":"U25 charges at 0.19 to 0.21 A, set by R91. It stops at 4.2 V, or after about 10 to 12 hours. Tying ISET2 to ground must be done in copper. If U25 fails, U28 still holds the current to 0.37 A.\nTwo separate temperature cutoffs, each with its own sensor and its own switch: U22 turns U28 off below about 2 C and above about 44 C; U25 itself stops below about 0 C and above about 60 C. A broken or shorted sensor stops charging.\nNo firmware line can change the current, the voltage or the temperature cutoffs. The battery keeps feeding the unit when charging is blocked.",
"5 V for the USB ports":"U23 cuts the HAT off above about 5.85 V on USB-C (good to 30 V). It cannot protect the Waveshare board itself. With USB-C plugged in, the ports run from it; otherwise from the battery through the boost converter. Firmware turns the boost on only when USB consoles are in use. On battery, U26 limits all four USB ports TOGETHER to about 0.21 to 0.28 A, which is at most about 0.5 A from the battery.",
"USB host and hub":"U6 is its own USB host on the SPI pins, so the board's USB-C port stays free. Four USB consoles at once is not yet proven: test with ready-made boards first.",
"USB-A ports":"Each port has its own limit of about 0.25 A and is switched by the hub chip. On battery, all four together get about 0.24 A (U26).\nA typical USB console cable needs 0.02 to 0.1 A, but this must be measured with real cables. A port is not meant for charging phones.",
"Serial ports 3 and 4":"Consoles 1 and 2 use the ESP32's own serial ports. U12 adds 3 and 4. U13 joins the two receivers of every port. LIVE lines show whether real RS-232 is present, for auto-detect."}
def sheet(k,s):
    f,a=page(s,k); ps=[(r,p) for r,p in P.items() if p["sheet"]==s]
    big=[(r,p) for r,p in ps if len(p["left"])+len(p["right"])>2 or r[0]=="B"]; sm=[(r,p) for r,p in ps if (r,p) not in big]
    cols=4 if s=="USB host and hub" else 3 if len(big)<=6 or s in("BL-5C battery","Battery limits","Battery charger") and s!="USB host and hub" else 4; 
    if s=="USB-A ports": cols=4; big=[(r,P[r]) for g in("U8 U9 U10 U11","J6 J7 J8 J9","D1 D2 D3 D4") for r in g.split()]
    y=H-1.55; cw=(W-1)/cols; bw=1.7 if s=='USB-A ports' else 2.1 if s=='USB host and hub' else 2.5; x0=.5+(cw-bw)/2
    for i in range(0,len(big),cols):
        hh=0
        for j,(r,p) in enumerate(big[i:i+cols]): hh=max(hh,box(a,x0+j*cw,y,r,p,bw))
        y-=hh+.6
    c=6; yy=y-.05; gap=.47
    for i,(r,p) in enumerate(sm): small(a,.5+(W-1)/c*(i%c+.5),yy-gap*(i//c),r,p)
    low=yy-gap*((len(sm)-1)//c)
    t=NOTE.get(s) or "PoE and wrong-cable protection: pins 3, 6 and 4/5 each have a PTC (60 V, trips by 0.15 A) and a TBU blocker (TBU-CA065-200, opens in about 1 us at 0.2 to 0.4 A). TVS 10 V = SMBJ10CA. Aimed at 57 V, either way round, on any pair.\nPins 1-8 and 2-7 are looped through 3.3k, 2 W, so gear that waits for a handshake sees one. Network setting: sends on pin 6, listens on pin 3 (plain patch cable).\nServer setting: sends on pin 3, listens on pin 6 (blue Cisco console cable). Bench-test with 12, 24 and 48 V before ordering."
    import textwrap; t="\n".join(textwrap.fill(l,185) for l in t.split("\n"))
    a.text(.6,.72,t,size=9.5,va="bottom",color=INK,linespacing=1.5); 
    if low<1.75: print("TIGHT",s,low)
    return f
def over():
    f,a=page("How the HAT works",1)
    def b(x,y,w,h,t,c="#f4f6f8"): a.add_patch(FancyBboxPatch((x,y),w,h,boxstyle="round,pad=0,rounding_size=.1",fc=c,ec=INK,lw=1.3)); a.text(x+w/2,y+h/2,t,ha="center",va="center",size=11,color=INK,linespacing=1.45)
    def ar(x1,y1,x2,y2,t="",dx=0,dy=.15): a.annotate("",(x2,y2),(x1,y1),arrowprops=dict(arrowstyle="<->",lw=1.5,color=INK)); a.text((x1+x2)/2+dx,(y1+y2)/2+dy,t,size=9,ha="center",color="#0b5cad")
    b(.8,3.6,2.9,5.2,"Waveshare\nESP32-S3\n3.5 inch board\n\nscreen, Wi-Fi,\ncharger, PWR button,\nits own USB-C","#e4eefa")
    b(5.3,8,3.2,.9,"Receiver joiner (U13)"); b(9.9,6.7,3,2.2,"Two RS-232 chips\nper port, wired\nopposite ways\n(U14 to U21)"); b(14.2,6.7,2.1,2.2,"4 x RJ45\nconsole","#fff3d6")
    b(5.3,6.7,3.2,.9,"Serial ports 3 and 4 (U12)"); b(5.3,5.4,3.2,.9,"Port settings (U1)")
    b(5.3,4,3.2,.9,"USB host chip (U6)"); b(9.9,4,3,.9,"4-port hub (U7)"); b(14.2,3.3,2.1,1.6,"4 x USB-A\nconsole","#fff3d6")
    b(5.3,1.8,3.2,1.2,"BL-5C battery (optional), own slow\ncharger, door switch, protection","#e5f3e6"); b(9.9,1.8,3,1.2,"5 V boost and\nUSB-C / battery\nchooser (U4, U5)","#e5f3e6")
    ar(3.7,8.45,5.3,8.45,"serial 1, 2"); ar(3.7,7.15,5.3,7.15,"SPI"); ar(3.7,5.85,5.3,5.85,"I2C"); ar(3.7,4.45,5.3,4.45,"SPI")
    ar(8.5,8.45,9.9,8.45); ar(8.5,7.15,9.9,7.15); ar(8.5,5.85,10.6,6.7,"Network / Server",1.1,-.25); ar(12.9,7.8,14.2,7.8); ar(8.5,4.45,9.9,4.45,"USB"); ar(12.9,4.45,14.2,4.45,"data"); ar(12.9,2.6,14.9,3.3,"5 V",.35,-.25); ar(8.5,2.4,9.9,2.4); ar(2.6,3.6,5.3,2.4,"battery and charging",-.6,-.35)
    a.text(.8,1.15,"Blue labels on the following pages are wire names: the same name is the same wire, on any page. Red names are power.",size=10,color=INK)
    return f
def parts(k):
    f,a=page("Main parts and open points",k)
    rows=[("J1","2 x 16 header, 2.54 mm","plugs into the Waveshare socket"),("J2-J5","RJ45 1 x 4, no shield, e.g. Amphenol RJHSE-5080-04","width not confirmed, 63.3 mm allowed"),("J6-J9","USB-A socket, right angle","exact part to choose"),("BT1","BL-5C contact block, 3 contacts","exact part to choose; about 3 mm between contacts"),("U14-U21","MAX3221E x 8","RS-232"),("U12","SC16IS752","serial 3 and 4"),("U13","74LVC08","receiver joiner"),("U6, U7","MAX3421E, USB2514B","USB host and hub"),("U8-U11","TPS2553 x 4","USB power limit"),("U4, U5","TPS61023, TPS2116","5 V supply"),("U3, Q1-Q7, U27","BQ29737, AO3401A x 2, BSS138 x 2, CSD83325L, TPS3839L30","right way round, door, flat cell, over-charge"),("U24, U30, U25, U28","LTC4411 x 2, BQ24040, TPS2553","one-way valves, 0.2 A charger, second charge limit"),("U26, U29","TPS2553, TPS2553-1","USB ports together on battery; overload cutoff"),("F51-F54","0.5 A self-resetting fuse, 16 V or more","USB-A ports; exact part to choose"),("TC1, TH1, TH2, U22","77 C breaker (Bourns NR/AA type), 103AT-2, TLV1702","heat and cold cutoffs"),("F, Z, D per port","PTC, 0ZCJ0005FF2E, TBU-CA065-200, SMBJ10CA","PoE and short protection"),("U23","BQ24314","USB-C over-voltage, HAT side"),("U1, U2","TCA9535, TMP102","settings, board temperature")]
    y=H-1.55
    for r in [("Ref","Part","Note")]+rows:
        b="bold" if r[0]=="Ref" else "normal"
        for x,t in zip((.8,2.8,9.5),r): a.text(x,y,t,size=11,weight=b,color=INK)
        a.plot([.8,16.2],[y-.14]*2,lw=.5,color="#c3cad1"); y-=.275
    pts=["Checked by program: every wire has both ends, no two outputs fight, and both settings use the right RJ45 pins with both cable types.",
    "Checked against datasheets: MAX3221E, MAX3421E, USB2514B, SC16IS752, TPS61023, TPS2116, TPS2553, TCA9535, AO3401A, BSS138, TLV1702, 103AT,\n    TBU-CA, BQ24314, BQ24040, LTC4411, BQ29737, CSD83325L, TPS3839 (main functions).",
    "Battery pages simulated in 68 cases: backwards, dead or missing battery, swaps, door open, heat, cold, overload, shorts, parts at their limits and single failed parts. A calculation, not a bench test.",
    "Heat: gear that always sends PoE on all pairs can put up to 1 W in each 3.3k loop resistor. They must sit away from the battery and be soak-tested at 57 V.",
    "Measure the real board's battery current. Peaks above about 1.2 A for a few ms trip U29. USB ports can take 0.5 A of that. Two valves also cost about 0.3 V at 0.9 A, so run time near empty is shorter.",
    "If U25 fails shorted, about 5 V can reach the board's battery input. Check that against the AXP2101 data sheet.",
    "From general knowledge, still to check against datasheets: PTC, SMBJ10CA, SMAJ5.0A, TC1 exact part, 74LVC08, TMP102, USBLC6-2, crystal capacitors.",
    "Not tested: any of this on real hardware. Before ordering, test the USB half and one console port with ready-made boards.",
    "The battery circuit should be reviewed by an electronics engineer before anyone builds it. A lithium cell can catch fire if this is wrong.",
    "Chip pin numbers, exact sizes of small parts and the board wiring come in the next step, after approval."]
    y-=.25; a.text(.8,y,"Open points",size=13,weight="bold",color=INK)
    for t in pts: a.text(.8,y-.28,"•  "+t,size=10,color=INK,va="top",linespacing=1.25); y-=.28*(1+.75*t.count("\n"))
    return f
out=sys.argv[1]
with PdfPages(out) as pdf:
    for i,f in enumerate([over()]+[sheet(i+2,s) for i,s in enumerate(sheets)]): pdf.savefig(f); plt.close(f)
print(N,"pages")
