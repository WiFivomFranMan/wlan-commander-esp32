# Board R1: net.py (the approved circuit) + real parts, packages and pin numbers
import re
from net import P
import copy
NAMES={}
D={}   # ref -> dict(val,fp,lcsc,mpn,mfr,h,pads{num:net},kind)
def part(ref,val,fp,lcsc,mpn,mfr,h,pads,fit="jlc",note=""): 
    assert ref not in D,ref; D[ref]=dict(val=val,fp=fp,lcsc=lcsc,mpn=mpn,mfr=mfr,h=h,pads={str(k):v for k,v in pads.items()},fit=fit,note=note)
def pins(ref): return {n.strip() if n!="D " else "D2":net for n,net,k in P[ref]["left"]+P[ref]["right"]}
used=set()
# ---- changes to the approved circuit after the datasheet check (2027-01-02)
def val(ref,v): P[ref]["val"]=v
def newtwo(ref,v,a,b): assert ref not in P; P[ref]=dict(val=v,sheet="changes",left=[("1",a,"pas")],right=[("2",b,"pas")])
def rename(ref,pin,net):
    for s in("left","right"): P[ref][s]=[(a,net if a==pin else b,c) for a,b,c in P[ref][s]]
rename("U1","P16","SPARE"); newtwo("R98","10k","SPARE","GND")          # unused port must not float
rename("U6","VBCOMP","VBC"); newtwo("C94","1u","VBC","GND")            # datasheet asks for 1 uF
rename("U6","INT","U6_INT"); newtwo("D61","BAT54","IRQ_N","U6_INT")     # U6 can pull the shared interrupt line low but never fight U12
val("R13","1k")                                                         # NXP asks for 1k on IRQ
val("R48","47k"); val("R49","47k")                                      # strap range 47k-100k
val("R41","27k")                                                        # USB-C kept down to about 3.7 V instead of 4.4 V
val("R26","100k")                                                       # restart pulse cannot pull U27 down
def chip(ref,val,fp,lcsc,mpn,mfr,h,mp,**kw):
    """mp: pin number -> net.py pin name, or '=NET' for a fixed net, or None not connected"""
    p=pins(ref); seen=set(); pads={}; NAMES[ref]={str(k):(v or '').lstrip('=') for k,v in mp.items()}
    for num,nm in mp.items():
        if nm is None: pads[num]=None
        elif nm.startswith("="): pads[num]=nm[1:]
        else: pads[num]=p[nm]; seen.add(nm)
    miss=[x for x in p if x not in seen and p[x] is not None]
    assert not miss,(ref,miss); used.add(ref); part(ref,val,fp,lcsc,mpn,mfr,h,pads,**kw)
SOT23="Package_TO_SOT_SMD:SOT-23";SOT236="Package_TO_SOT_SMD:SOT-23-6"
# ---- chips
chip("U1","TCA9535","Package_SO:TSSOP-24_4.4x7.8mm_P0.65mm","C130204","TCA9535PWR","TI",1.2,
 {1:"INT",2:"A1",3:"A2",**{4+k:f"P0{k}" for k in range(8)},12:"GND",**{13+k:f"P1{k}" for k in range(8)},21:"A0",22:"SCL",23:"SDA",24:"VCC"})
chip("U2","TMP102","Package_TO_SOT_SMD:SOT-563","C99269","TMP102AIDRLR","TI",.6,{1:"SCL",2:"GND",3:"ALERT",4:"ADD0",5:"V+",6:"SDA"})
for r in("Q1","Q5"): chip(r,"AO3401A",SOT23,"C15127","AO3401A","AOS",1.25,{1:"G",2:"S",3:"D"})
for r in("Q2","Q7"): chip(r,"BSS138",SOT23,"C40912","BSS138-7-F","Diodes Inc",1.15,{1:"G",2:"S",3:"D"})
chip("U27","TPS3839L30",SOT23,"C702205","TPS3839L30DBZR","TI",1.12,{1:"GND",2:"RESET",3:"VDD"})
chip("U3","BQ29737","Package_SON:WSON-6_1.5x1.5mm_P0.5mm","C3681751","BQ29737DSER","TI",.8,{1:"NC",2:"COUT",3:"DOUT",4:"VSS",5:"BAT",6:"V-"},note="0 in stock at JLCPCB on 2027-01-02: use Global Sourcing or consign. Do not replace with BQ29700.")
used.add("Q3")
for r,g,s in(("Q3","PROT_OD","CELL_N"),("Q4","PROT_OC","SENSE")):
    part(r,"CSD13202Q2","HAT:CSD13202Q2","C187839","CSD13202Q2","TI",.8,{1:"PROT_D",2:"PROT_D",3:g,4:s,5:"PROT_D",6:"PROT_D",7:s,8:"PROT_D"})
TP={1:"IN",2:"GND",3:"EN",4:"FAULT",5:"ILIM",6:"OUT"}
chip("U29","TPS2553-1",SOT236,"C111738","TPS2553DBVR-1","TI",1.45,TP,note="The -1 matters: stays off after overload")
for r in("U28","U26","U8","U9","U10","U11"): chip(r,"TPS2553",SOT236,"C55266","TPS2553DBVR","TI",1.45,TP,note="NOT the -1 version")
for r in("U24","U30"): chip(r,"LTC4411","Package_TO_SOT_SMD:TSOT-23-5","C459901","LTC4411ES5#TRPBF","Analog Devices",1.0,{1:"IN",2:"GND",3:"CTL",4:"STAT",5:"OUT"})
chip("U25","BQ24040","HAT:BQ24040","C81080","BQ24040DSQR","TI",.8,{1:"IN",2:"ISET",3:"VSS",4:"PRE-TERM",5:"PG",6:"NC",7:"ISET2",8:"CHG",9:"TS",10:"OUT",11:"=GND"})
chip("U22","TLV1702","HAT:TLV1702","C132010","TLV1702AIRUGR","TI",.4,{1:"1OUT",2:"1IN- hot",3:"1IN+ hot",4:"V-",5:"2IN+ cold",6:"2IN- cold",7:"2OUT",8:"V+"})
chip("U23","BQ24314","Package_SON:Texas_DSG0008A_WSON-8-1EP_2x2mm_P0.5mm_EP0.9x1.6mm","C2861182","BQ24314DSGT","TI",.8,{1:"IN",2:"VSS",3:None,4:"FAULT",5:"CE",6:"VBAT",7:"ILIM",8:"OUT",9:"=GND"})
chip("U4","TPS61023","Package_TO_SOT_SMD:SOT-563","C919459","TPS61023DRLR","TI",.6,{1:"FB",2:"EN",3:"VIN",4:"GND",5:"SW",6:"VOUT"})
chip("U5","TPS2116","Package_TO_SOT_SMD:SOT-583-8","C3235557","TPS2116DRLR","TI",.6,{1:"GND",2:"VOUT",3:"VIN1",4:"PR1",5:"MODE",6:"VIN2",7:"VOUT",8:"ST"})
chip("U6","MAX3421E","Package_DFN_QFN:TQFN-32-1EP_5x5mm_P0.5mm_EP3.1x3.1mm","C1870151","MAX3421EETJ+T","Analog Devices/Maxim",.8,
 {1:None,2:"VL",3:"GND",**{k:None for k in range(4,12)},12:"RES",13:"SCLK",14:"SS",15:"MISO",16:"MOSI",17:"GPX",18:"INT",19:"GND",20:"D-",21:"D+",22:"VBCOMP",23:"VCC",24:"XI",25:"XO",**{k:None for k in range(26,33)},33:"=GND"},note="Only about 11 in stock at JLCPCB on 2027-01-02")
V="VDD33 / VDDA33"
chip("U7","USB2514B","Package_DFN_QFN:QFN-36-1EP_6x6mm_P0.5mm_EP3.7x3.7mm","C16251","USB2514B-AEZC-TR","Microchip",1.0,
 {1:"DM1",2:"DP1",3:"DM2",4:"DP2",5:V,6:"DM3",7:"DP3",8:"DM4",9:"DP4",10:V,11:"TEST",12:"PRTPWR1",13:"OCS_N1",14:"CRFILT",15:V,16:"PRTPWR2",17:"OCS_N2",18:"PRTPWR3",19:"OCS_N3",20:"PRTPWR4",21:"OCS_N4",22:"NON_REM1",23:V,24:"CFG_SEL0",25:"CFG_SEL1",26:"RESET_N",27:"VBUS_DET",28:"NON_REM0",29:V,30:"USBDM_UP",31:"USBDP_UP",32:"XTALOUT",33:"XTALIN",34:"PLLFILT",35:"RBIAS",36:V,37:"VSS pad"})
chip("U12","SC16IS752","Package_SO:TSSOP-28_4.4x9.7mm_P0.65mm","C57156","SC16IS752IPW,128","NXP",1.1,
 {1:"RTSA",2:"CTSA",3:"TXA",4:"RXA",5:"RESET",6:"XTAL1",7:"XTAL2",8:"VDD",9:"I2C/SPI",10:"CS",11:"SI",12:"SO",13:"SCLK",14:"=GND",15:"IRQ",16:"CTSB",17:"RTSB",18:"GPIO0",19:"GPIO1",20:"GPIO2",21:"GPIO3",22:"VSS",23:"TXB",24:"RXB",25:"GPIO4",26:"GPIO5",27:"GPIO6",28:"GPIO7"})
chip("U13","74LVC08","Package_SO:TSSOP-14_4.4x5mm_P0.65mm","C465737","SN74LVC08APWR","TI",1.2,{1:"1A",2:"1B",3:"1Y",4:"2A",5:"2B",6:"2Y",7:"GND",8:"3Y",9:"3A",10:"3B",11:"4Y",12:"4A",13:"4B",14:"VCC"})
for k in range(14,22): chip(f"U{k}","MAX3221E","Package_SO:TSSOP-16_4.4x5mm_P0.65mm","C484736","MAX3221EIPWR","TI",1.2,
 {1:"EN (low = on)",2:"C1+",3:"V+",4:"C1-",5:"C2+",6:"C2-",7:"V-",8:"RIN",9:"ROUT",10:"INVALID",11:"DIN",12:"FORCEON",13:"DOUT",14:"GND",15:"VCC",16:"FORCEOFF"})
for i in range(1,5):
    chip(f"D{i}","USBLC6-2",SOT236,"C7519","USBLC6-2SC6","ST",1.45,{1:"I/O 1",2:"GND",3:"I/O 2",4:"I/O 2",5:"VBUS",6:"I/O 1"})
    chip(f"J{5+i}",f"USB-A {4+i}","Connector_USB:USB_A_Connfly_DS1095","C19944603","DS1095-WNR0","CONNFLY",7.1,{1:"VBUS",2:"D-",3:"D+",4:"GND","SH":"=GND"})
# ---- sockets, hand parts
rj={"0":"GND"}
for i in range(1,5):
    for a,net in pins(f"J{i+1}").items(): rj[f"{5-i}_{a}"]=net      # board is turned 180: socket 4 of the block sits under lid number 1
    for a in range(9,13): rj[f"{5-i}_{a}"]=None
    used.add(f"J{i+1}")
part("J2","RJ45 x4, consoles 1-4","HAT:KH-RCH56-8P8C-1X4-D","C2828087","KH-RCH56-8P8C-1X4-D","Kinghelm",13.5,rj,note="Counts as J2, J3, J4 and J5 of the circuit drawing. Built-in lamps not connected")
chip("J1","2x16 pin header","HAT:HAT_2x16","C22465940","PZ254V-12-32P","XFCN",8.6,{re.match(r"\d+",n)[0]:n for n in [x[0] for x in P["J1"]["left"]+P["J1"]["right"]]},fit="hand",note="Fit by hand, plugged into the Waveshare board for alignment. Pins must end 7.0 mm above and at most 1.0 mm below the board")
chip("BT1","Battery wires","HAT:WIRE_BAT","","","",0,{1:"+",3:"-"},fit="none",note="Contact block not chosen: wire pads")
def two(ref,val,fp,lcsc,mpn,mfr,h,**kw):
    p=pins(ref); used.add(ref); part(ref,val,fp,lcsc,mpn,mfr,h,{1:p["1"],2:p["2"]},**kw)
two("TC1","NR77AB0 77C","HAT:WIRE2_6","C17680958","NR77AB0","Bourns",0,fit="hand",note="On the battery, wired to two holes. Not stocked at JLCPCB")
for r in("TH1","TH2"): two(r,"103AT-2","HAT:WIRE2_2","C5346323","103AT-2","Semitec",0,fit="hand",note="On the battery, wired to two holes. Not stocked at JLCPCB")
chip("SW1","Slide switch (stands in for the door switch)","HAT:K3-2235S-K1","C145845","K3-2235S-K1","Korean Hroparts",5,{2:"A common",1:"A locked",3:"A open",5:"B common",6:"B locked",4:"B open"})
# ---- two-pin parts
F12="Fuse:Fuse_1206_3216Metric"
two("F1","2A fuse",F12,"C3105","0466002.NRHF","Littelfuse",.8)
for dd in("D60","D61"): p=pins(dd); used.add(dd); part(dd,"BAT54",SOT23,"C94399","BAT54LT1G","onsemi",1.11,{1:p["1"],2:None,3:p["2"]})
two("R90","45m 1%","Resistor_SMD:R_1206_3216Metric","C20608718","YLRY06-1-45F","Yezhan",.8,note="Was 50 mOhm; matched to the new Q3/Q4")
two("L1","1uH","Inductor_SMD:L_Changjiang_FNR4020S","C167822","FNR4020S1R0MT","Changjiang",2.0)
X="Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm"
for r,v,l,m,f in(("Y1","12MHz","C9002","X322512MSB4SI","YXC"),("Y2","24MHz","C70571","X322524MRB4SI","YXC"),("Y3","14.7456MHz","C557186","7U14745AE20UCG","SJK")):
    p=pins(r); used.add(r); part(r,v,X,l,m,f,.9,{1:p["1"],2:"GND",3:p["2"],4:"GND"})
Cm={"100n":("0402_1005","C77020","GRM155R71H104KE14D","Murata",.55),"10n":("0402_1005","C15195","CL05B103KB5NNNC","Samsung",.55),"27p":("0402_1005","C1557","0402CG270J500NT","Fenghua",.55),
 "1u":("0603_1608","C15849","CL10A105KB8NNNC","Samsung",.95),"4.7u":("0603_1608","C69335","CL10A475KA8NQNC","Samsung",.95),"10u":("0805_2012","C15850","CL21A106KAYNNNE","Samsung",1.4),"22u":("0805_2012","C45783","CL21A226MAQNNNE","Samsung",1.45),"47u":("1210_3225","C77101","GRM32ER61C476KE15L","Murata",2.7)}
Rm={"33":"C25105 330J","330":"C25104 3300","1k":"C11702 1001","2.0k":"C4109 2001","2.2k":"C25879 2201","2.70k":"C25885 2701","4.7k":"C25900 4701","10k":"C25744 1002","10.0k":"C25744 1002","12.0k":"C25752 1202","16.9k":"C25858 1692","20.0k":"C25765 2002","22k":"C25768 2202","27k":"C25771 2702","28.7k":"C26972 2872","34k":"C48939 3402","34.0k":"C48939 3402","37.4k":"C25888 3742","47k":"C25792 4702","80.6k":"C25921 8062","100k":"C25741 1003","110k":"C25745 1103","150k":"C25755 1503","243k":"C43249 2433","330k":"C25778 3303","732k":"C27016 7323","1M":"C26083 1004","2.2M":"C11490 2204"}
for ref,p in P.items():
    if ref in used: continue
    v=p["val"]
    if re.match(r"C\d+$",ref):
        k=v.split()[0]; k={"18p":"27p","22p":"27p"}.get(k,k); s,l,m,f,h=Cm[k]; two(ref,k,f"Capacitor_SMD:C_{s}Metric",l,m,f,h)
    elif re.match(r"R[1-4][45]0$",ref): two(ref,"3.3k 2W","Resistor_SMD:R_2512_6332Metric","C7468304","FRP2512F3301TS","FOJAN",.7)
    elif re.match(r"R\d+$",ref): k=v.split()[0]; l,m=Rm[k].split(); two(ref,k,"Resistor_SMD:R_0402_1005Metric",l,f"0402WGF{m}T{'CE' if m!='330J' else 'CE'}","UNI-ROYAL",.4)
    elif re.match(r"F5\d",ref): two(ref,"PTC 0.5A 16V",F12,"C883124","BSMD1206-050-16V","BHFUSE",1.2)
    elif re.match(r"F\d\d",ref): two(ref,"PTC 60V 50mA",F12,"C194141","0ZCJ0005FF2E","Bel Fuse",1.2)
    elif re.match(r"Z\d\d",ref): p2=pins(ref); used.add(ref); part(ref,"TBU 0.2A 650V","HAT:TBU-CA","C913221","TBU-CA065-200-WH","Bourns",1.1,{1:p2["1"],2:None,3:p2["2"]},note="Same family as the planned TBU-CA025-200-WH, which was out of stock")
    elif re.match(r"D[1-4]5",ref): two(ref,"SMAJ5.0A","Diode_SMD:D_SMA","C83329","SMAJ5.0A","Littelfuse",2.4)
    elif re.match(r"D[1-4][36]",ref): two(ref,"SMBJ10CA","Diode_SMD:D_SMB","C364294","SMBJ10CA","MDD",2.5)
    else: raise SystemExit("unmapped "+ref)
# test pads
for k,nt in enumerate(["GND","GND","3V3","VBUS","VBUS_SAFE","5V_USB","5V_BOOST","VBAT","PACK","CHG_IN"],1): part(f"TP{k}",nt,"TestPoint:TestPoint_Pad_D1.0mm","","","",0,{1:nt},fit="none")
for k in range(1,7): part(f"FID{k}","fiducial","Fiducial:Fiducial_1mm_Mask2mm","","","",0,{},fit="none")
import os,json as _j
if os.path.exists('pin-choices.json'):
    for _r,_p in _j.load(open('pin-choices.json')).items(): D[_r]['pads']={a:_p[a] for a in D[_r]['pads']}
# ---- check against net.py (allowed changes only)
def nets(): 
    N={}
    for r,d in D.items():
        for a,nt in d["pads"].items():
            if nt: N.setdefault(nt,[]).append((r,a))
    return N
if __name__=="__main__":
    assert set(P)-used==set(),set(P)-used
    N=nets(); print(len(D),"places",len(N),"nets"); one=[n for n,x in N.items() if len(x)<2]; print("single-pin nets",one)
    old={}
    for r,p in P.items():
        for n,nt,k in p["left"]+p["right"]:
            if nt: old.setdefault(nt,set()).add(r)
    print("nets only in net.py",set(old)-set(N),"only here",set(N)-set(old))
    jmap=lambda r:"J2" if r in("J3","J4","J5") else r
    for n in old:
        a={jmap(r) for r in old[n]}; b={r for r,_ in N[n] if not r.startswith("TP")}
        if a!=b: print("diff",n,"missing",a-b,"extra",b-a)
