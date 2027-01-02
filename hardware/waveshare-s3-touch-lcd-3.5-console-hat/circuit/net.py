# HAT circuit as data. part: ref -> (value, sheet, side-split pin list [(pin, net, kind)])
# kinds: pwr gnd in out oc(open drain) io pas nc
P={}
def add(ref,val,sheet,left,right): 
    assert ref not in P,ref
    P[ref]=dict(val=val,sheet=sheet,left=left,right=right)
def two(ref,val,sheet,a,b): add(ref,val,sheet,[("1",a,"pas")],[("2",b,"pas")])
n={"R":0,"C":0}
def R(v,s,a,b): n["R"]+=1; two(f"R{n['R']}",v,s,a,b)
def C(v,s,a,b="GND"): n["C"]+=1; two(f"C{n['C']}",v,s,a,b)
G="GND";V="3V3"
s="Header and control"
add("J1","2 x 16 pin header, plugs into the Waveshare board",s,
 [("1 VBAT","VBAT","pwr"),("3 GND",G,"gnd"),("5 IO21","CS_UART_N","io"),("7 IO38","IRQ_N","io"),("9 IO39","CS_USB_N","io"),("11 IO40","SPI_SCK","io"),("13 IO41","SPI_MOSI","io"),("15 IO42","SPI_MISO","io"),("17 IO45 (boot pin)",None,"nc"),("19 IO46 (boot pin)",None,"nc"),("21 IO47","TX2","io"),("23 IO48","RX2","io"),("25 TXD",None,"nc"),("27 RXD",None,"nc"),("29 GND",G,"gnd"),("31 3V3",V,"pwr")],
 [("2 VBUS","VBUS","pwr"),("4 GND",G,"gnd"),("6 USB_N",None,"nc"),("8 USB_P",None,"nc"),("10 SCLK",None,"nc"),("12 MOSI",None,"nc"),("14 MISO",None,"nc"),("16 IO17","TX1","io"),("18 IO18","RX1","io"),("20 IO0 (boot pin)",None,"nc"),("22 EN",None,"nc"),("24 PWRON",None,"nc"),("26 SCL","SCL","io"),("28 SDA","SDA","io"),("30 GND",G,"gnd"),("32 3V3",V,"pwr")])
add("U1","TCA9535 control lines, I2C 0x21",s,
 [("VCC",V,"pwr"),("SCL","SCL","in"),("SDA","SDA","io"),("INT",None,"nc"),("A0",V,"in"),("A1",G,"in"),("A2",G,"in"),("GND",G,"gnd")],
 [(f"P0{2*i}",f"NET{i+1}","io") if k==0 else (f"P0{2*i+1}",f"SRV{i+1}","io") for i in range(4) for k in (0,1)]+
 [("P10","BOOST_EN","io"),("P11","HUB_RST_N","io"),("P12","USBH_RST_N","io"),("P13","UART_RST_N","io"),("P14","VBUS_USED","io"),("P15","CHG_N","io"),("P16",None,"nc"),("P17","BAT_LIM_N","io")])
C("100n",s,V); C("10u",s,V)
for i in range(1,5): R("100k",s,f"NET{i}",G); R("100k",s,f"SRV{i}",G)
for x in("BOOST_EN","HUB_RST_N","USBH_RST_N"): R("100k",s,x,G)
R("10k",s,"UART_RST_N",V); R("10k",s,"IRQ_N",V); R("10k",s,"CS_UART_N",V); R("10k",s,"CS_USB_N",V); R("10k",s,"VBUS_USED",V)
add("U2","TMP102 board temperature, I2C 0x48",s,[("V+",V,"pwr"),("SCL","SCL","in"),("SDA","SDA","io")],[("ADD0",G,"in"),("ALERT",None,"nc"),("GND",G,"gnd")]); C("100n",s,V)
s="BL-5C battery"
add("BT1","BL-5C flat battery, optional, three side contacts",s,[("+","CELL_P","pwr"),("middle (ID)",None,"nc")],[("-","CELL_N","pwr")])
two("F1","2 A fuse, right at the + contact",s,"CELL_P","CELL_T")
two("TC1","77 C thermal breaker, on the cell",s,"CELL_T","CELL_F")
add("Q1","AO3401A, cell switch, cell side",s,[("D","CELL_F","pas"),("G","REV_G","in")],[("S","CELL_M","pas")])
add("Q5","AO3401A, cell switch, unit side",s,[("S","CELL_M","pas"),("G","REV_G","in")],[("D","PACK","pas")])
add("Q2","BSS138, turns Q1 and Q5 on",s,[("G","REV_ON","in")],[("D","REV_D","oc"),("S","DOOR_N","pas")])
add("SW1","Door switch, two poles, drawn with the door locked",s,[("A common","REV_A","pas"),("B common","CELL_N","pas")],[("A locked","REV_S","pas"),("A open",None,"nc"),("B locked","DOOR_N","pas"),("B open","WAKE","pas")]); R("1k",s,"WAKE",G)
R("330k",s,"REV_G","CELL_M"); C("10n",s,"REV_G","CELL_M"); R("4.7k",s,"REV_G","REV_D"); R("47k",s,"CELL_F","REV_A"); R("1M",s,"REV_ON","CELL_N"); R("330k",s,"CELL_F","CELL_N"); R("2.2M",s,"REV_S","CELL_N"); C("100n",s,"REV_S","CELL_N")
add("U27","TPS3839L30 refuses a cell below about 2.7 V",s,[("VDD","REV_S","pwr"),("GND","CELL_N","pwr")],[("RESET","REV_ON","out")])
two("D60","BAT54, guards U27 from a backwards cell",s,"CELL_N","REV_S"); C("100n",s,"CELL_F","CELL_N")
s="Battery limits"
add("U3","BQ29737 cell protection",s,[("BAT","PROT_V","pwr"),("VSS","CELL_N","pwr"),("NC",None,"nc")],[("DOUT","PROT_OD","out"),("COUT","PROT_OC","out"),("V-","PROT_CS","in")])
R("330",s,"PACK","PROT_V"); C("100n",s,"PROT_V","CELL_N"); R("2.2k",s,"PROT_CS",G); C("47u 16V",s,G,"CELL_N")
add("Q3","CSD83325L, two FETs, drains joined inside",s,[("S1","CELL_N","pas"),("G1","PROT_OD","in"),("D","PROT_D","pas")],[("S2","SENSE","pas"),("G2","PROT_OC","in"),("D ","PROT_D","pas")])
two("R90","0.050 1% 0.5W",s,"SENSE",G)
add("U29","TPS2553-1 overload cutoff, stays off once tripped",s,[("IN","PACK","pwr"),("EN","OUT_EN","in"),("ILIM","OUT_LIM","pas")],[("OUT","VALVE_IN","pwr"),("FAULT","OUT_TRIP","oc"),("GND",G,"gnd")])
R("10k",s,"REV_ON","OUT_EN"); R("100k",s,"OUT_TRIP","PACK")
add("Q7","BSS138, USB-C plug-in restarts U29 if it has tripped",s,[("G","RESTART","in")],[("D","OUT_EN","pas"),("S","OUT_TRIP","pas")])
C("100n 50V",s,"VBUS_SAFE","RESTART"); R("1M",s,"RESTART",G)
two("R96","20.0k 1%",s,"OUT_LIM",G); C("4.7u",s,"VALVE_IN")
add("U24","LTC4411 one-way valve: battery feeds the unit, never the other way",s,[("IN","VALVE_IN","pwr"),("CTL",G,"in"),("GND",G,"gnd")],[("OUT","VALVE_MID","pwr"),("STAT",None,"nc")])
add("U30","LTC4411 second one-way valve, in case the first one fails",s,[("IN","VALVE_MID","pwr"),("CTL",G,"in"),("GND",G,"gnd")],[("OUT","VBAT","pwr"),("STAT",None,"nc")]); C("4.7u",s,"VALVE_MID")
C("4.7u",s,"PACK"); C("22u",s,"VBAT"); C("22u",s,"VBAT")
s="Battery charger"
add("U25","BQ24040 charger, 4.20 V",s,[("IN","CHG_IN","pwr"),("ISET","CHG_SET","pas"),("PRE-TERM","CHG_PRE","pas"),("ISET2",G,"in"),("TS","TS2","in")],[("OUT","PACK","pwr"),("CHG","CHG_N","oc"),("PG",None,"nc"),("NC",None,"nc"),("VSS",G,"gnd")])
two("R91","2.70k 1%",s,"CHG_SET",G); two("R92","2.0k 1%",s,"CHG_PRE",G); R("10k",s,"CHG_N",V)
add("TH2","103AT-2 second thermistor, on the cell",s,[("1","TS2","pas")],[("2",G,"gnd")]); two("R93","243k 1%",s,"TS2",G)
C("1u 50V",s,"CHG_IN"); C("1u",s,"PACK")
add("U28","TPS2553 second charge limit and heat cutoff",s,[("IN","VBUS_SAFE","pwr"),("EN","TEMP_GOOD","in"),("ILIM","CHG_LIM","pas")],[("OUT","CHG_IN","pwr"),("FAULT",None,"nc"),("GND",G,"gnd")])
two("R95","80.6k 1%",s,"CHG_LIM",G); C("1u 50V",s,"VBUS_SAFE"); C("1u",s,"TEMP_OK")
add("TH1","103AT-2 thermistor, pressed on the cell",s,[("1","TS","pas")],[("2",G,"gnd")])
add("U22","TLV1702 two comparators, powered by USB-C",s,[("V+","VBUS","pwr"),("1IN+ hot","TS","in"),("1IN- hot","TH_HOT","in"),("2IN+ cold","TH_COLD","in"),("2IN- cold","TS","in")],[("1OUT","TEMP_OK","oc"),("2OUT","TEMP_OK","oc"),("V-",G,"gnd")])
R("10.0k 1%",s,"VBUS","TS"); R("28.7k 1%",s,"VBUS","TH_COLD"); R("37.4k 1%",s,"TH_COLD","TH_HOT"); R("34.0k 1%",s,"TH_HOT",G)
R("22k",s,"TEMP_OK","VBUS_SAFE"); C("100n",s,"TS"); C("100n",s,"VBUS"); R("100k",s,"TEMP_OK","TEMP_GOOD"); R("150k",s,"TEMP_GOOD",G)
s="5 V for the USB ports"
add("U23","BQ24314 blocks over-voltage and overload",s,[("IN","VBUS","pwr"),("CE",G,"in"),("ILIM","OVP_LIM","pas"),("VBAT",G,"in")],[("OUT","VBUS_SAFE","pwr"),("FAULT",None,"nc"),("VSS",G,"gnd")])
R("16.9k 1%",s,"OVP_LIM",G); C("1u 50V",s,"VBUS"); C("1u",s,"VBUS_SAFE")
add("U4","TPS61023 boost, battery to 5 V",s,[("VIN","VBAT","pwr"),("EN","BOOST_EN","in"),("GND",G,"gnd")],[("SW","SW","pas"),("VOUT","5V_BOOST","pwr"),("FB","FB","in")])
two("L1","1 uH, 5 A",s,"VBAT","SW"); R("732k",s,"5V_BOOST","FB"); R("100k",s,"FB",G); C("10u",s,"VBAT"); C("22u",s,"5V_BOOST"); C("22u",s,"5V_BOOST")
add("U5","TPS2116 picks USB-C power first",s,[("VIN1","VBUS_SAFE","pwr"),("VIN2","5V_BAT","pwr"),("MODE","VBUS_SAFE","in"),("PR1","PR1","in")],[("VOUT","5V_USB","pwr"),("ST","VBUS_USED","oc"),("GND",G,"gnd")])
add("U26","TPS2553 limits all USB ports together on battery, about 0.24 A",s,[("IN","5V_BOOST","pwr"),("EN","BOOST_EN","in"),("ILIM","BAT_LIM","pas")],[("OUT","5V_BAT","pwr"),("FAULT","BAT_LIM_N","oc"),("GND",G,"gnd")])
two("R94","110k 1%",s,"BAT_LIM",G); R("10k",s,"BAT_LIM_N",V); C("10u",s,"5V_BAT")
R("34k",s,"VBUS_SAFE","PR1"); R("10k",s,"PR1",G); C("10u",s,"VBUS_SAFE"); C("22u",s,"5V_USB")
s="USB host and hub"
add("U6","MAX3421E USB host",s,[("VCC",V,"pwr"),("VL",V,"pwr"),("SCLK","SPI_SCK","in"),("MOSI","SPI_MOSI","in"),("MISO","SPI_MISO","out"),("SS","CS_USB_N","in"),("INT","IRQ_N","oc"),("RES","USBH_RST_N","in"),("GPX",None,"nc"),("GND",G,"gnd")],[("D+","HDP","io"),("D-","HDM","io"),("XI","X1A","pas"),("XO","X1B","pas"),("VBCOMP",None,"nc"),("GPIN0-7",None,"nc"),("GPOUT0-7",None,"nc")])
two("Y1","12 MHz",s,"X1A","X1B"); C("18p",s,"X1A"); C("18p",s,"X1B"); R("33",s,"HDP","UP_DP"); R("33",s,"HDM","UP_DM"); C("100n",s,V); C("1u",s,V)
add("U7","USB2514B four-port hub",s,[("VDD33 / VDDA33",V,"pwr"),("USBDP_UP","UP_DP","io"),("USBDM_UP","UP_DM","io"),("VBUS_DET",V,"in"),("RESET_N","HUB_RST_N","in"),("XTALIN","X2A","pas"),("XTALOUT","X2B","pas"),("RBIAS","RBIAS","pas"),("CRFILT","CRF","pas"),("PLLFILT","PLF","pas"),("TEST",G,"in"),("CFG_SEL0","CFG0","in"),("CFG_SEL1","CFG1","in"),("NON_REM0","NR0","in"),("NON_REM1","NR1","in"),("VSS pad",G,"gnd")],
 [x for i in range(1,5) for x in ((f"DP{i}",f"U{i}_DP","io"),(f"DM{i}",f"U{i}_DM","io"),(f"PRTPWR{i}",f"U{i}_EN","out"),(f"OCS_N{i}",f"U{i}_OC_N","in"))])
two("Y2","24 MHz",s,"X2A","X2B"); C("18p",s,"X2A"); C("18p",s,"X2B"); R("12.0k 1%",s,"RBIAS",G); C("100n",s,"CRF"); C("100n",s,"PLF")
for x in("CFG0","CFG1","NR0","NR1"): R("10k",s,x,G)
for _ in range(4): C("100n",s,V)
C("4.7u",s,V)
s="USB-A ports"
for i in range(1,5):
    add(f"U{7+i}",f"TPS2553 power switch, about 0.25 A",s,[("IN","5V_USB","pwr"),("EN",f"U{i}_EN","in"),("ILIM",f"U{i}_LIM","pas")],[("OUT",f"U{i}_5V","pwr"),("FAULT",f"U{i}_OC_N","oc"),("GND",G,"gnd")])
    add(f"J{5+i}",f"USB-A port {i}",s,[("VBUS",f"U{i}_VC","pwr"),("D-",f"U{i}_DM","io")],[("D+",f"U{i}_DP","io"),("GND",G,"gnd")])
    add(f"D{i}","USBLC6-2 static guard",s,[("I/O 1",f"U{i}_DP","io"),("I/O 2",f"U{i}_DM","io")],[("VBUS",f"U{i}_5V","pwr"),("GND",G,"gnd")])
    two(f"D{i}5","SMAJ5.0A 5 V clamp",s,f"U{i}_5V",G); two(f"F5{i}","0.5 A self-resetting fuse, 16 V or more",s,f"U{i}_VC",f"U{i}_5V")
    R("110k",s,f"U{i}_LIM",G); R("10k",s,f"U{i}_OC_N",V); C("47u",s,f"U{i}_5V"); C("1u",s,"5V_USB")
s="Serial ports 3 and 4"
add("U12","SC16IS752 two extra serial ports, SPI",s,[("VDD",V,"pwr"),("I2C/SPI",G,"in"),("CS","CS_UART_N","in"),("SCLK","SPI_SCK","in"),("SI","SPI_MOSI","in"),("SO","SPI_MISO","out"),("IRQ","IRQ_N","oc"),("RESET","UART_RST_N","in"),("XTAL1","X3A","pas"),("XTAL2","X3B","pas"),("VSS",G,"gnd")],
 [("TXA","TX3","out"),("RXA","RX3","in"),("TXB","TX4","out"),("RXB","RX4","in"),("CTSA",G,"in"),("CTSB",G,"in"),("RTSA",None,"nc"),("RTSB",None,"nc")]+[(f"GPIO{k}",f"LIVE{k//2+1}{'NS'[k%2]}","io") for k in range(8)])
two("Y3","14.7456 MHz",s,"X3A","X3B"); C("22p",s,"X3A"); C("22p",s,"X3B"); C("100n",s,V)
add("U13","74LVC08, joins each pair of receivers",s,[x for i in range(1,5) for x in ((f"{i}A",f"RX{i}N","in"),(f"{i}B",f"RX{i}S","in"))],[(f"{i}Y",f"RX{i}","out") for i in range(1,5)]+[("VCC",V,"pwr"),("GND",G,"gnd")]); C("100n",s,V)
for i in range(1,5): R("10k",s,f"RX{i}N",V); R("10k",s,f"RX{i}S",V)
for i in range(1,5):
    s=f"Console {i}"
    for k,(m,o,drv,rcv,ref) in enumerate((("NET","SRV","S6","S3",12+2*i),("SRV","NET","S3","S6",13+2*i))):
        t="NS"[k]; q=f"C{i}{t}_"
        add(f"U{ref}","MAX3221E, "+("Network" if k==0 else "Server")+" setting",s,
         [("VCC",V,"pwr"),("DIN",f"TX{i}","in"),("ROUT",f"RX{i}{t}","out"),("FORCEOFF",f"{m}{i}","in"),("EN (low = on)",f"{o}{i}","in"),("FORCEON",V,"in"),("INVALID",f"LIVE{i}{t}","out"),("GND",G,"gnd")],
         [("DOUT",f"J{i+1}_{drv}","out"),("RIN",f"J{i+1}_{rcv}","in"),("C1+",q+"1P","pas"),("C1-",q+"1M","pas"),("C2+",q+"2P","pas"),("C2-",q+"2M","pas"),("V+",q+"VP","pas"),("V-",q+"VM","pas")])
        C("100n",s,q+"1P",q+"1M"); C("100n",s,q+"2P",q+"2M"); C("100n",s,q+"VP"); C("100n",s,q+"VM"); C("100n",s,V)
    j=f"J{i+1}"
    add(j,f"RJ45 console {i}",s,[("1",f"{j}_P1","pas"),("2",f"{j}_P2","pas"),("3",f"{j}_P3","pas"),("4",f"{j}_P45","pas")],[("5",f"{j}_P45","pas"),("6",f"{j}_P6","pas"),("7",f"{j}_P7","pas"),("8",f"{j}_P8","pas")])
    for k,(a,b) in enumerate((("P3","S3"),("P6","S6"),("P45",G),("P1","P8"),("P2","P7"))):
        if k>2: two(f"R{i}{k+1}0","3.3k 2W",s,f"{j}_{a}",f"{j}_{b}"); continue
        m=f"{j}_M{k+1}"; two(f"F{i}{k+1}","PTC 60V",s,f"{j}_{a}",m); two(f"Z{i}{k+1}","TBU",s,m,b if b==G else f"{j}_{b}")
    for a in "36": two(f"D{i}{a}","TVS 10 V",s,f"{j}_S{a}",G)
