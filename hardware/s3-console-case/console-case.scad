// WLAN Commander serial console case, design R12, December 24, 2026.
// Copyright 2026 WLAN Geeks. Licensed under Creative Commons Attribution 4.0 (CC BY 4.0), see LICENSE.
// Guide: https://wlancommander.com/sensors/esp32-s3/enclosure/
//
// Inline R12, 2026-12-24. R11 plus a front grab on the DB9 plate, flush with the case end.
// Inline R11, 2026-12-24. Built on R9, not R10: the R10 board seat, side magnet housings,
// floor springs and ESP posts did not work on the print. Each change below answers a print fault. Hosyond S3 + YL-97 RS232-TTL. Dimensions in mm.
// View from above, USB at y=0. "lid" is exported face-down.
part="exploded"; // [exploded,closed,base,lid,hardware,lock_base,lock_lid,fork,discs,rack_open,side_discs,rack_discs,bows,test,gates,side_test,lid_body,lid_text,labels]
// ESP carrier excludes antenna and USB shells
esp_w=28;
esp_l=57;
esp_z=22.6;
button_x=4.8; // positive toward the GND / 40 / 39 header
boot_y=28.2; // measured from carrier edge
rst_y=33.7;
switch_h=2.5; // above PCB
button_gap=.25;
spring=1.0; // button beam thickness
max_w=31;
max_l=25.7;
max_z=5.8;
pcb=1.6;
seat_gap=.4;
rail_gap=.17; // clearance per face of each tongue
led_d=1.6; // clear aperture at exterior
button_slot=.60; // relief around the pair and between the two buttons
lock_flex=0; // inspection only, mm inward at the bottom of each lid clip

esp_side=.30; // inward spring preload per side
esp_end_play=.15; // total axial clearance. Tune this independently of button and DB9 positions
clip_bite=.76; // reach inward over the top surface between solder pads
clip_gap=.20; // vertical play at the bottom of the hook
clip_release=false; // inspection only. Show fingers spread to allow removal
serial_stop=.40;  // face of the rear stop, behind the nominal YL-97 edge
serial_fin=15.40; // free position of the side fins, from centreline
catch_gap=.24;    // vertical play below the fixed rear catches
esp_catch=.70;    // reach over the ESP board edge
key_gap=.16; // longitudinal clearance at ends of rail
usb_pitch=12.4; // socket centre to centre
usb_width=10.55; // clear opening width per socket
usb_height=4.65;
usb_setback=.96; // front face recedes to leave the metal end slightly proud
flange_center=99.5;
flange_thick=1.4;
flange_h=12.45;     // DE-9 plate, 30.81 wide. Allow +-0.2
db_w=31.30;         // opening beside the plate
edge_play=.06;      // gap below the plate. The PCB pads carry the board, not this edge
db_seat=20.05;      // solid lid edge above the plate. Plate top is about 19.9
db_bar=19.50;       // spring bar tip. Pushes the plate down before the solid edge meets it
bar_flex=0;         // inspection only, mm the bar is pushed up
edge_bevel=.22;     // small, so the cap looks closed
/* [DB9 front grab] */
plate_front=100.20; // front face of the metal plate
grab_gap=.20;       // free space in front of the plate, base side. Lid side has 0.1 more
Lf=101.60;          // case end. The lips stop here, 1.4 mm in front of the plate
post_x=16.10;       // half opening beside the hex posts
tongue_x=17.40;     // lid tongues reach this far behind the case corners
loaded=false; // display only, simplified spring displacement for inspection
under_lid=29;
show_boards=true;
/* [Labels and lights] */
inlay=.60;        // depth of the black lettering, three layers
usb_left="OTG";   // GPIO19/20 native USB, 5V header side
usb_right="UART"; // CH343P serial bridge, BOOT and GND header side
rgb_at=[-4.6,18.8];  // from carrier USB edge
pwr_at=[3.3,19.95];  // red power LED, measured from two photos
face="Liberation Sans:style=Bold";
/* [Hidden] */
$fn=40;
W=38.6; w=W/2; t=1.8; I=w-t; bottom=1.8;
Y=2.15; E=Y+esp_l; S=E+13.35; M=S+max_l; L=M+1.8;
Z=under_lid; H=Z+1.8; P=esp_z+pcb; Q=max_z+pcb;
B=Y+boot_y; R=Y+rst_y; tip=P+switch_h+button_gap;
echo("Envelope",W,L,H,"Switch centres",button_x,B,R,"stem",Z-tip);
assert(rst_y-boot_y>=5.2 && tip<Z && esp_w<=28.6 && max_w<=32);
module box(x,y,z,a,b,c){translate([x,y,z])cube([a,b,c]);}
module pad(x,y,z,a,b,c){box(x-a/2,y-b/2,z,a,b,c);}
module sides(){for(i=[-1,1])scale([i,1,1])children();}
module rr(a,b,r){offset(r=r)square([a-2*r,b-2*r],center=true);}
module slab(x,y,z,a,b,h,r=.65){translate([x,y,z])linear_extrude(height=h)rr(a,b,r);}
module section(z,k){slab(0,Lf/2,z,W-2*k,Lf-2*k,.01,3.4-k);}
module body(z1,z2,k1,k2){
 hull(){section(z1,k1);section(z1+k1,0);section(z2-k2-.01,0);section(z2-.01,k2);}
}
// Lid clips. The top of each hook is a gable: its two faces slope along the case, never
// outward, so pulling the lid up cannot push the hook out of the window. The window has the
// same gable, so both print without support or a flat bridge.
// The beam tapers: thick at the lid, thinner at the tip so it clears the ESP and the DB9 screws.
// [y, bottom, eaves, thickness at lid, beam width, half hook, half apex, thickness at tip]
clips=[[13.6, 9.3,11.6,2.15,8.6,3.6,1.2,1.40],
       [91.9,11.3,13.6,1.95,6.8,3.1, .8,1.35]];
clip_out=17.29;      // outer face of the beam, 0.21 inside the wall
nose=I+1.30;         // hook reach at the eaves
nose_top=I+.95;     // and at the apex
gable_play=.18;      // vertical
module gable(y,hw,ap,ze,x0,x1,zb,up=0,side=0,top=0){
 translate([x0,y,0])rotate([90,0,90])linear_extrude(height=x1-x0)
  polygon([[-hw-side,zb],[hw+side,zb],[hw+side,ze+up-side],[ap-top,ze+up+hw-ap+top],[-ap+top,ze+up+hw-ap+top],[-hw-side,ze+up-side]]);
}
module cutout(){
 sides()for(c=clips){
  gable(c[0],c[5],c[6],c[2],I-.3,w+.2,c[1]-.4,gable_play,.30,.30);
  // Lead-in at the rim, so the hooks start easily.
  strip_at(c[0],c[4]+.8,[[I-.15,Z-.85],[I+.70,Z+.05],[I-.15,Z+.05]]);
 }
}
module leaf(){
 sides()for(c=clips){
  b=clip_out; zb=c[1]; ze=c[2]; za=ze+c[5]-c[6]; n=Z-zb;
  s=function(z)let(u=max(0,min(1,(Z-z)/n)))lock_flex*(3*u*u-u*u*u)/2;
  p=function(x,z)[x-s(z),z];
  a=function(z)b-c[7]-(c[3]-c[7])*max(0,min(1,(z-zb)/(27-zb)));
  strip_at(c[0],c[4],[p(a(27)-.95,Z+.18),p(b,Z+.18),p(b,25),p(b,21),p(b,17),p(b,zb+1),p(b-.3,zb),
    p(a(zb)+.35,zb),p(a(zb+.8),zb+.8),p(a(17),17),p(a(21),21),p(a(25),25),p(a(27),27),p(a(27)-.95,28.3)]);
  intersection(){
   strip_at(c[0],2*c[5],[p(b-.4,za+.02),p(nose_top,za+.02),p(nose,ze),p(nose,ze-.7),p(b-.3,zb),p(b-.4,zb)]);
   gable(c[0],c[5],c[6],ze,10,25,zb-1);
  }
  strip_at(c[0],2*c[6],[p(b-.1,za+.42),p(b,za+.42),p(b+.42,za),p(b-.1,za)]);
 }
}
// The inner lip grows in at 45 degrees. The recess between it and the outer
// wall has a closed bottom. A single solid dam divides the right-hand rail.
// Rails stop at the lid clips and at the four side magnet catches.
function spans(k)=k>0?[[3.9,8.1],[19.2,33.0],[42.9,56.5],[60.5,73.0],[83.6,86.9]]
                       :[[3.9,8.1],[19.2,37.1],[42.9,73.0],[83.6,86.9]];
module rails(){
 for(k=[-1,1])scale([k,1,1])for(v=spans(k)){
  l=v[1]-v[0]-2*key_gap; y=(v[1]+v[0])/2;
  hull(){
    pad(17.40,y,Z-1.56,1.80-2*rail_gap,l,1.76);
    pad(17.40,y,Z-1.98,1.18-2*rail_gap,l-.72,.08);
  }
 }
}
module channels(){
 for(k=[-1,1])scale([k,1,1])difference(){
  // Core the outside wall as well as the new inner rim.
  union(){
   for(v=[[3.46,8.68],[18.62,87.20]])
    strip_at((v[0]+v[1])/2,v[1]-v[0],[[17.65,24.78],[17.65,Z],[15.58,Z],[15.58,26.85]]);

  }
  for(v=spans(k))box(16.5,v[0],Z-2.22,1.8,v[1]-v[0],2.45);
 }
}
module grooves(){
 for(k=[-1,1])scale([k,1,1])for(v=spans(k))
  box(16.5,v[0],Z-2.22,1.8,v[1]-v[0],2.45);
}
// ESP rear stop. A solid tower each side of the antenna, tied into the side wall
// up to the lid channel and braced along the case. A fixed catch over the PCB
// corner holds the back of the board down. Tilt the board in, antenna end first.
module esp_end_block(){
 y=E+esp_end_play-.01;
 // Tie to the wall. Stops short of the lid latch, which starts at y=64.2.
 box(13.4,y,bottom-.16,I-13.4+.12,63.55-y,26.5-bottom+.16);
 // Reach is limited by the front wall. More than 0.7 mm would trap the board.
 r=esp_catch;
 across_at(9.6,4.5,[[y,bottom-.16],[y,P+catch_gap],[y-.35,P+catch_gap],[y-r,P+catch_gap+r-.35],
   [y-r,P+catch_gap+r+.25],[y+.55,P+2.45],[y+3.4,P+2.45],[y+5.6,P-2.5],[y+8.1,11],[y+8.1,bottom-.16]]);
}
module across_at(x,width,pts){
 translate([x,0,0])rotate([90,0,90])linear_extrude(height=width)polygon(pts);
}
module strip_at(y,width,pts){
 translate([0,y+width/2,0])rotate([90,0,0])linear_extrude(height=width)polygon(pts);
}
// A continuous 0.28 mm lip grips the edge. Twin deeper teeth fit between solder pads.
// The flat part of the shoulder captures the PCB. A short rising section
// completes the overlap without a long horizontal print overhang.
module esp_grip(y){
 edge=esp_w/2;
 shift=clip_release?clip_bite+.12:(loaded?0:-esp_side);
 x=edge+shift;
 z=P+clip_gap;
 strip_at(y,5.0,[
   [edge+.55,bottom-.16],[edge+2.61,bottom-.16],[edge+2.61,2.54],
   [edge+2.26,3.72],[edge+2.26+shift*.64,16.25],
   [x+1.36,esp_z-.38],[x+1.36,z-.16],[x+.96,z+.58],
   [x+.96,z+1.85],[x+.49,z+1.85],[x-.28,z+.94],[x-.28,z],[x,z],
   [x,esp_z+.14],[edge+.86+shift*.64,16.25],[edge+.86,3.72],[edge+.55,2.54]]);
 for(off=[-1.27,1.27])strip_at(y+off+esp_end_play/2,.88,[
   [x+.36,z+.12],[x+.36,z+1.68],[x-clip_bite,z+.74],
   [x-clip_bite,z+.57],[x-.24,z+.05]]);
 // Stop excessive outward travel. Open above so each clip can be released.
 strip_at(y,4.5,[[I+.12,20.55],[I+.12,24.48],[16.42,24.48],[16.42,21.84]]);
}
module esp_supports(){
 front_pier();
 posts();
 sides(){
  // Wider USB-end stops contact only the front PCB corners.
  box(11.72,1.16,esp_z-.62,2.98,Y-1.16,2.24);
  for(y=[4.4,30.6,55.4])box(esp_w/2+seat_gap,y-1.7,bottom-.1,3.4,3.4,P-bottom+.1);
  esp_end_block();
  for(y=[24.30,49.70])esp_grip(y);
 }
}
// Four posts, at the R9 height and nearly the R9 spots. Each is wide at the floor, and a
// crossbar near the top ties left to right, so a knock is shared by two legs.
// Tops: 4.2 x 5.6. Pins and jumpers start at x=11.4.
post_y=[32.2,51.6];
module posts(){
 for(y=post_y){
  sides(){
   hull(){slab(7.0,y,bottom-.15,8.0,8.6,1.2,1.2);slab(7.0,y,15.6,4.6,6.0,.4,1);}
   slab(7.0,y,15.5,4.6,6.0,2.6,1); slab(7.0,y,15.5,4.2,5.6,esp_z-15.5,1);
  }
  // Crossbar, 1.2 mm below the PCB, with 45 degree knees.
  across_y(y,3.4,[[-7,21.4],[7,21.4],[7,15.4],[4.9,15.4],[2.0,18.3],[-2.0,18.3],[-4.9,15.4],[-7,15.4]]);
 }
}
module across_y(y,width,pts){translate([0,y+width/2,0])rotate([90,0,0])linear_extrude(height=width)polygon(pts);}
// YL-97 seat. No moving part touches the floor, so the floor stays closed.
// DB9 insertion force runs from the PCB edge into a rib that spans to both side
// walls and backs onto the ESP towers. Fixed catches hold the back edge down.
max_face=S-serial_stop;
push_tip=S-.05;     // free position of the two rear fins. Hard stop is 0.35 behind it
push_flex=0;        // inspection only
module push_wells(){sides()box(4.4,max_face-2.45,.90,4.4,2.50,8);}
// Same free-standing fin as at the board sides. It takes up the slack in the length
// direction, then the solid stop beside it carries the load.
module push_fins(){
 f=push_flex;
 sides()across_at(5.1,3.0,[[max_face-1.40,.80],[max_face-.40,.80],[max_face-.45,2.4],[push_tip-.62-f*.6,5.2],
   [push_tip-f,6.2],[push_tip-f,6.9],[push_tip-.75-f,8.1],[max_face-1.25-f,8.1],[max_face-1.40-f*.5,5.0],[max_face-1.40,2.4]]);
}
module max_stop(){
 sides(){
  across_at(4.6,I-4.6+.12,[[max_face,bottom-.15],[max_face,Q-.10],[max_face-3.2,Q-.10],
    [max_face-6.6,Q-3.4],[max_face-6.6,bottom-.15]]);
  // Spine joining the two sets of stops, clear of the wire path in the middle.
  box(9.6,E+4,bottom-.15,4.5,max_face-E-5,Q-.10-bottom+.15);
  box(13.9,E+4,bottom-.15,I-13.9+.12,max_face-E-5,Q-.10-bottom+.15);
  // Side catches, just past the lid latch. They also guide the board edge.
  strip_at(74.35,2.4,[[I+.12,bottom-.15],[15.9,bottom-.15],[15.9,Q+catch_gap],[15.55,Q+catch_gap],
    [14.40,Q+catch_gap+1.15],[14.40,Q+catch_gap+1.55],[15.3,Q+catch_gap+2.45],[I+.12,Q+catch_gap+2.45]]);
 }
 // Wide catch on the side without the pin header.
 z=Q+catch_gap;
 across_at(-14.15,5.75,[[max_face,bottom-.15],[max_face,z],[max_face+.35,z],[max_face+1.35,z+1.0],
   [max_face+1.35,z+1.4],[max_face+.45,z+2.3],[max_face-5.4,z+2.3],[max_face-6.6,z+1.1],[max_face-6.6,bottom-.15]]); // backs onto the ESP tower
}
fins=[80.5,89.5];
module fin_wells(){sides()for(y=fins)box(15.28,y-2.85,.90,1.82,5.7,1.2);}
module max_fins(){
 sides()for(y=fins){
  strip_at(y,4.7,[[15.62,.80],[16.72,.80],[16.56,2.3],[16.56,8.1],[16.3,8.7],[15.98,8.7],
    [serial_fin,7.5],[serial_fin,6.4],[15.72,5.5],[15.72,2.3]]);
  // Solid backstop. A fin can move 0.45 mm, then the wall takes over.
  strip_at(y,4.7,[[I+.12,3.9],[I+.12,8.5],[17.01,8.0],[17.01,4.5]]);
 }
}
module serial_supports(){
 max_stop(); max_fins();
 sides()box(max_w/2+seat_gap,M-3.05,bottom-.1,I-max_w/2-seat_gap+.15,2.5,Q-bottom+.1);
 // DB9 end pad, with the two sockets for the rear magnet lock.
 pad(0,M-1.43,bottom-.05,15,2.86,max_z-bottom+.05);
 box(-14.5,M+.35,bottom-.1,29,1.40,Q-bottom-.28); // backup only. The front lips touch first
}
// Paired USB bezels split at the socket centres. Both halves stay open to
// the build direction. The pocket around the plug clears both overmoulds.
usb_z=P+1.65;
module openings(){
 sides()translate([usb_pitch/2,2.4,usb_z])rotate([90,0,0])
 linear_extrude(height=3.2)rr(usb_width,usb_height,1.72);
}
module recess(){
 hull()for(d=[0,usb_setback+.12])
  translate([0,usb_setback-d,usb_z])rotate([90,0,0])
    linear_extrude(height=.04)rr(31.4+2*d,12.3+2*d,1.5+d);
}
module usb_cap(){
 difference(){
  box(-12.55,0,usb_z+.10,25.1,1.8,Z-usb_z+.06);
  openings(); recess();
 }
}
// Flush DB9 seat. The lower jaw is also the PCB end stop.
// There is no plastic in front of the plate, even at the corners.
// The top opening clears both the flange and the black backing on the YL-97.
C=Q+flange_h/2;
seat_lo=C-flange_h/2-edge_play;
base_step=19.95;    // side step just below the lid edge
seat_hi=db_seat;
assert(seat_hi>=Q+flange_h+.1 && db_bar>Q+flange_h-.5);
echo("DB9 plate projection",flange_center+flange_thick/2-L,"Opening",seat_hi-seat_lo);
assert(seat_lo>Q-.36 && seat_hi<Z);
module across(width,pts){
 translate([-width/2,0,0])rotate([90,0,90])linear_extrude(height=width)polygon(pts);
}
grab_y=plate_front+grab_gap;
// Front outline of the grab, low at the shell, high in the four corners beside the hex posts.
// All of it lies outside the D shell and the posts, so it can stay in place around them.
shell_h=5.60; post_h=3.20; shell_w=9.90; corner_w=10.35;
module grab_low(){polygon([[-post_x-.2,seat_lo-1.2],[post_x+.2,seat_lo-1.2],[post_x+.2,C-post_h],[corner_w,C-post_h],[shell_w-.3,C-shell_h],
  [-shell_w+.3,C-shell_h],[-corner_w,C-post_h],[-post_x-.2,C-post_h]]);}
module grab_high(x=post_x-.12){polygon([[-x,Z+.2],[x,Z+.2],[x,C+post_h],[corner_w+.1,C+post_h],[shell_w+.1,C+shell_h],
  [-shell_w-.1,C+shell_h],[-corner_w-.1,C+post_h],[-x,C+post_h]]);}
module front(y0,y1){translate([0,y1,0])rotate([90,0,0])linear_extrude(height=y1-y0)children();}
module lower_collar(){
 box(-db_w/2+.1,M+.50,Q-1,db_w-.2,grab_y-M-.4,seat_lo-Q+1);
 difference(){
  front(grab_y,Lf)grab_low();
  // Lead-in, so the plate slides down behind the lip.
  for(k=[-1,1])scale([k,1,1])across_at(corner_w-.6,post_x-corner_w+1,[[grab_y-.1,C-post_h-.45],[grab_y+.40,C-post_h+.05],[grab_y-.1,C-post_h+.05]]);
  across_at(-shell_w,2*shell_w,[[grab_y-.1,C-shell_h-.30],[grab_y+.25,C-shell_h+.05],[grab_y-.1,C-shell_h+.05]]);
 }
}
// Rack magnets, two discs per pocket. Each stack drops into the open bay, slides under a solid
// roof, and a loose lock bar fills the bay behind it. Nothing in the floor has to flex.
// [x, y, diameter, slide direction to seat, x offset while dropping in, roof thickness]
skin=.40;             // two 0.20 mm layers
disc_t=2;
stack_h=4.40;         // room for two discs up to 2.05 mm
radial=.17;
bay=.60;              // floor of the loading bay, three layers
fr=[[8.20,10.90,15,1.20],[-8.20,10.90,15,1.20]];
bk=[[5.20,79.00,10,.80],[-9.20,79.00,10,.80]]; // ends at y=84.5, ahead of the DB9 solder tails
roof_past=1.0;        // roof reaches this far past the disc centre
function drop_y(m)=m[1]+roof_past+.35+m[2]/2;
function drop_x(m)=m[2]>14?sign(m[0])*6.8:m[0];
wall_y=[40.0,80.7];
wall_d=12;
wall_t=.46;
wall_slot=2.30;
wall_seat=14.60;      // disc centre stays at z=20.6, level with R8 and R9 cases
module magnet_housings(){
 for(m=concat(fr,bk))intersection(){
  translate([m[0],m[1],bottom-.2])cylinder(r=m[2]/2+radial+(m[2]>14?1.1:.95),h=skin+stack_h+m[3]-bottom+.2,$fn=96);
  // Stay clear of the header solder tails at x=11.5.
  box(m[2]>14?-30:-15.3,m[1]-12,0,m[2]>14?60:26.2,12+roof_past,9);
 }
 // PCB rests on the roofs of the rear pair.
 for(x=[[-12.2,4.5],[1.4,3.6],[6.4,3.6]])box(x[0],76.4,skin+stack_h+.7,x[1],3.4,max_z-skin-stack_h-.7);
}
module magnet_cavities(){
 for(m=concat(fr,bk)){
  r=m[2]/2+radial; top=skin+stack_h;
  // Seat. The steep edge at the closed side presses a thin stack down.
  difference(){
   translate([m[0],m[1],skin])cylinder(r=r,h=stack_h,$fn=96);
   translate([m[0],m[1],0])across_at(-r,2*r,[[-r-.1,top-.95],[-r-.1,top+.1],[-r+.55,top+.1]]);
  }
  // Slide path under the roof edge, then open sky above the bay.
  hull(){translate([m[0],m[1],skin])cylinder(r=r,h=stack_h,$fn=96);translate([drop_x(m),drop_y(m),bay])cylinder(r=r,h=stack_h-(bay-skin),$fn=96);}
  intersection(){
   hull(){translate([m[0],m[1]+2,bay])cylinder(r=r,h=5.3,$fn=96);translate([drop_x(m),drop_y(m),bay])cylinder(r=r,h=5.3,$fn=96);}
   box(-20,m[1]+roof_past,0,40,30,20);
  }
 }
 // Room for the lock bars.
 box(-13.1,17.6,bay,26.2,lock_y-17.6,5);
 box(-14.75,86.6,bay,28.05,M-2.86-86.6,5);
}
// Low wall behind the front bay. It holds the front lock and joins the two front posts.
lock_y=27.40;
module lock_wall(){
 box(-14.5,lock_y,bottom-.15,29,3.1,6.2-bottom+.15);
}
module lock_sockets(){
 for(x=[-8.2,8.2])box(x-3.6,lock_y-.1,bay,7.2,1.10,4.10);
 for(x=[-4.2,4.2])box(x-2.6,M-2.96,bay,5.2,1.06,1.95);
}
// Loose lock bars, printed flat. Folded springs press the discs home and push the two
// tongues into their sockets. The block behind each spring is the real stop.
// path = centreline of one spring, from root to tip
module spring(path,t=.90){for(i=[0:len(path)-2])hull()for(j=[i,i+1])translate(path[j])circle(d=t,$fn=20);}
module lock_front_2d(squeeze=0){
 y=lock_y-.08; q=squeeze;
 translate([-12.8,y-3.4])square([25.6,3.4]);
 for(x=[-8.2,8.2])translate([x-3.3,y-.1])square([6.6,.88]);
 sides(){
  translate([5.6,y-4.4])square([5.2,1.1]);
  spring([[.45,y-3.2],[.45,y-5.0],[1.0,y-5.55+q*.02],[11.6,y-5.55+q*.45],[12.3,y-6.2+q*.48],[12.3,y-6.8+q*.5],[11.6,y-7.45+q*.5],[4.9,y-7.45+q*.92],[3.9,y-8.2+q],[3.7,y-10.55+q]]);
 }
}
module lock_rear_2d(squeeze=0){
 y=M-2.86-.08; q=squeeze;
 translate([-13.2,y-4.6])square([25.2,4.6]);
 for(x=[-4.2,4.2])translate([x-2.35,y-.1])square([4.7,.88]);
 // Right stack, then left stack.
 spring([[-.4,y-4.4],[-.4,y-5.9],[.1,y-6.45],[10.8,y-6.45+q*.45],[11.4,y-7.0+q*.48],[11.4,y-7.6+q*.5],[10.8,y-8.15+q*.5],[3.4,y-8.15+q*.92],[2.4,y-8.9+q],[2.2,y-12.25+q]]);
 spring([[-3.2,y-4.4],[-3.2,y-5.9],[-3.7,y-6.45],[-13.3,y-6.45+q*.45],[-13.9,y-7.0+q*.48],[-13.9,y-7.6+q*.5],[-13.3,y-8.15+q*.5],[-7.3,y-8.15+q*.92],[-6.3,y-8.9+q],[-6.2,y-12.25+q]]);
 for(x=[2.0,-11.4])translate([x,y-5.45])square([5.6,1]);
}
lock_front_h=3.60; lock_rear_h=1.60;
module lock_front(q=0){translate([0,0,bay+.05])linear_extrude(height=lock_front_h)lock_front_2d(q);}
module lock_rear(q=0){translate([0,0,bay+.05])linear_extrude(height=lock_rear_h)lock_rear_2d(q);}
module locks_flat(){translate([0,-lock_y+12,0])linear_extrude(height=lock_front_h)lock_front_2d();
 translate([0,-M+33,0])linear_extrude(height=lock_rear_h)lock_rear_2d();}
if(part=="lock_front")lock_front();
if(part=="lock_rear")lock_rear();
if(part=="locks")locks_flat();
module front_pier(){
 // Support a board directly behind the USBs, clear of the loading wells.
 box(-9.2,1.55,bottom-.15,18.4,1.26,esp_z-bottom+.15);
 box(-1.55,1.62,bottom-.15,3.10,3.55,esp_z-bottom+.15);
}
// Side magnets, one 12 x 2 mm disc each. A second disc would need the space the MAX3232
// board passes through. The finger leans on the disc, so any thickness from 1.6 to 2.1 is held.
gate_width=3.4;
gate_open=0;       // inspection only, 1.05 for full release
seat_x=w-wall_t-wall_slot; // inside slot face
gate_z=wall_seat+wall_d+.14;
gate_lean=.75;
module side_saddles(){
 sides()for(y=wall_y){
   strip_at(y,2*(wall_d/2+.19)+1.5,[[17.72,wall_seat-3.28],[17.72,Z],[15.60,Z],[15.60,wall_seat-1]]);
   // Keep the full wall thickness through the outside rim chamfer.
   box(w-wall_t-.08,y-wall_d/2-.55,Z-.68,wall_t+.07,wall_d+1.1,.68);
 }
}
module side_slots(){
 sides()for(y=wall_y){
   difference(){
    box(seat_x,y-wall_d/2-.19,wall_seat-.7,wall_slot,wall_d+.38,Z-wall_seat+.9);
    // Sloped foot moves the lower edge of the disc against the outer skin.
    strip_at(y,wall_d+2,[[seat_x-.1,wall_seat-.8],[seat_x+.72,wall_seat-.8],[seat_x+.72,wall_seat-.7],[seat_x+.30,wall_seat],[seat_x,wall_seat+.5],[seat_x-.1,wall_seat+.5]]);
   }
   // Relief is blind from outside. Provide access above the release ramp.
   pad(15.23,y,wall_seat+.06,3.10,gate_width+1.20,Z-wall_seat+.25);
 }
}
module gates(){
 sides()for(y=wall_y){
  a=15.64; b=seat_x-.04; r=wall_seat; g=gate_z;
  m=function(z)let(u=max(0,min(1,(z-r)/(g-r))))gate_lean*pow(u,1.3)-gate_open*(3*u*u-u*u*u)/2;
  zs=[for(i=[1:8])r+(g-r)*i/8];
  tip=b+m(g)+.55;
  strip_at(y,gate_width,concat([[a,r-.33],[b,r-.33],[b,r]],[for(z=zs)[b+m(z),z]],
   [[tip,g+.22],[tip,g+.45],[b+m(g)-.05,g+1.35],[a+m(g)+.10,g+1.35]],[for(i=[7:-1:0])[a+m(zs[i]),zs[i]]],[[a,r]]));
 }
}
if(part=="gates")gates();
module rack_discs(){
 for(m=concat(fr,bk))translate([m[0],m[1]+.17,skin])cylinder(d=m[2],h=2*disc_t-.2,$fn=96);
}
module side_discs(){
 sides()for(y=wall_y)translate([w-wall_t-disc_t,y,wall_seat+wall_d/2])
    rotate([0,90,0])cylinder(d=wall_d,h=disc_t,$fn=64);
}
module discs(){rack_discs();side_discs();}
if(part=="discs")discs();
if(part=="rack_discs")rack_discs();
if(part=="side_discs")side_discs();
if(part=="rack_open"){
 color("#d9e2e5")base();
 color("silver")rack_discs();
 color("#ea9c35")side_discs();
}
// Two lid fingers behind the black flange. They press the plate forward against the front lips
// and stand behind it when a cable is pushed in.
finger_tip=97.35;   // free position. The flange back is at about 97.0 when the plate is on the lips
finger_flex=0;      // inspection only
module push_fingers(){
 f=finger_flex; b=96.85; a=b-1.9;
 q=function(z)let(u=(Z-z)/(Z-18.3))f*(3*u*u-u*u*u)/2;
 sides()across_at(9.7,4.4,[[a-.8,Z+.2],[b+.3,Z+.2],[b,28.2],[b-q(24),24],[b-q(20.4),20.4],[finger_tip-q(19.4),19.4],[finger_tip-q(18.3),18.3],
   [b-.75-q(17.1),17.1],[a+.5-q(17.1),17.1],[a-q(18),18],[a-q(21),21],[a-q(24),24],[a,27.6]]);
}
module upper_collar(){
 cw=db_w-.0; y1=L-.80;   // front wall, 2.4 thick above the plate
 box(-cw/2,y1,seat_hi,cw,Lf-y1,Z+.2-seat_hi);
 // Lip in front of the plate, with a lead-in at its lower edge.
 difference(){
  front(grab_y+.10,Lf)grab_high();
  across_at(-post_x,2*post_x,[[grab_y,C+post_h-.1],[grab_y+.50,C+post_h-.1],[grab_y+.10,C+post_h+.5],[grab_y,C+post_h+.5]]);
 }
 // Tongues behind the case corners. A pull on the lid lip ends up in the case walls.
 for(k=[-1,1])scale([k,1,1])box(cw/2-.1,M+.25,seat_hi,tongue_x-cw/2+.1,grab_y-.2-M-.25,Z+.2-seat_hi);
 push_fingers();
 // Behind the skin: a spring bar, held at both ends, with a slot above it.
 // It keeps pressure on the DB9 plate, then the skin above acts as the solid stop.
 yb=L-2.70; d=1.50; t0=db_bar+.60; t1=t0+1.75; sl=1.0; hw=12.4;
 difference(){
  box(-cw/2,yb,t0,cw,y1-yb+.01,Z+.2-t0);
  box(-hw,yb-.1,t1,2*hw,y1-yb+.12,sl);          // slot above the bar
  box(-hw,yb+d,t0-.1,2*hw,y1-yb-d+.02,t1-t0+.2);// gap between bar and skin
  box(-hw,yb-.1,t0-.1,2*hw,d+.2,t1-t0+.2);
 }
 bend=function(x)bar_flex*pow(cos(90*min(1,abs(x)/hw)),2);
 translate([0,yb+d,0])rotate([90,0,0])linear_extrude(height=d)
  polygon(concat([for(i=[-20:20])let(x=i/20*(hw+.05))[x,t0+bend(x)]],[for(i=[20:-1:-20])let(x=i/20*(hw+.05))[x,t1+bend(x)]]));
 // Two small tips. They touch the front step of the flange and can wear in if the fit is tight.
 for(x=[-3,3])across_at(x-.45,.9,[[yb+.78,t0+.1+bar_flex],[yb+d,t0+.1+bar_flex],[yb+d,db_bar+bar_flex],[yb+1.02,db_bar+bar_flex]]);
 for(x=[-7.4,-2.5,2.5,7.4])across_at(x-.9,1.8,[[yb+.1,Z+.2],[L-9.5,Z+.2],[L-9.5,Z-1],
    [L-4.9,t1+sl+.05],[yb+.1,t1+sl+.05]]);
}
module base(){
 difference(){
  union(){shell();magnet_housings();lock_wall();side_saddles();}
  magnet_cavities();side_slots();grooves();fin_wells();push_wells();lock_sockets();
 }
 gates();max_fins();push_fins();
}
// DB9 end only: board fit, rear clips, one magnet pair and one side slot, before the long print.
test_from=62.6;
module test_base(){translate([0,-test_from,0])intersection(){base();box(-25,test_from,-1,50,60,60);}}
module test_lid(){intersection(){flipped()lid();box(-25,-1,-1,50,Lf-test_from+1,60);}}
if(part=="test_base")test_base();
if(part=="test_lid")test_lid();
module shell(){
 difference(){
   body(0,Z,1,.25);
   slab(0,L/2,bottom,W-2*t,L-2*t,Z,1.6);
   // Open-top end cutouts. The stepped board seats remain below the ports.
   box(-12.76,-.1,usb_z-.10,25.52,2.3,12);
   openings(); recess();
   box(-db_w/2,L-2.1,Q-.36,db_w,grab_y-L+2.1,base_step-(Q-.36));
   box(-db_w/2-.2,L-2.1,base_step,db_w+.4,grab_y-L+2.1,32);
   box(-16.05,M-.45,bottom,32.1,1.20,Q-bottom);
   box(-post_x,grab_y-.01,Q-.36,2*post_x,4,40);
   // Slots behind the front corners for the lid tongues.
   box(-tongue_x-.2,M-.1,base_step,2*tongue_x+.4,grab_y-M+.1,32);
   cutout(); grooves();
 }
 channels();esp_supports();serial_supports();lower_collar();
}
// Buttons. One opening holds both, with a single gap between them.
// There is no strip of lid between the buttons to tear off on the plate.
mid=(B+R)/2; half=(R-B-button_slot)/2;
hinge=-12.6; tipx=button_x+3.1;
module button_cuts(){
 lo=B-half-button_slot; hi=R+half+button_slot; g=button_slot;
 // Thin both beams from behind.
 box(hinge,lo,Z-.2,tipx+g-hinge,hi-lo,H-spring-Z+.2);
 translate([0,0,Z-.2])linear_extrude(height=3){
  for(y=[lo+g/2,mid,hi-g/2])hull()for(x=[hinge,tipx+g/2])translate([x,y])circle(d=g,$fn=24);
  hull()for(y=[lo+g/2,hi-g/2])translate([tipx+g/2,y])circle(d=g,$fn=24);
 }
}
module plungers(){
 for(y=[B,R]){
  slab(button_x,y,Z,5.6,2*half-.5,H-Z-.7,1.0);
  slab(button_x,y,tip,3.4,3.2,Z-tip+.2,.8);
 }
}
// Light tunnels. Each narrow bore flares toward its LED and stops short of it.
module tunnel(at,z0,d0,d1,b){
 translate([at[0],Y+at[1],z0])difference(){
   cylinder(d1=d0,d2=d1,h=Z-z0+.17);
   translate([0,0,-.05])cylinder(d1=b,d2=led_d,h=Z-z0-.13);
   translate([0,0,Z-z0-.35])cylinder(d=led_d,h=2);
 }
}
module word(x,y,s,size,h="center"){
 translate([x,y])text(s,size=size,font=face,halign=h,valign="center",spacing=1.09);
}
module labels(){
 word(tipx-.7,B,"BOOT",3.3,"right");
 word(tipx-.7,R,"RST",3.3,"right");
 word(-usb_pitch/2-.35,5.7,usb_left,3.2);
 word(usb_pitch/2+.75,5.7,usb_right,3.2);
 word(rgb_at[0]-1.9,Y+19.4,"RGB",2.7,"right");
 word(pwr_at[0]+1.9,Y+19.4,"PWR",2.7,"left");
}
module lid_text(){translate([0,0,H-inlay])linear_extrude(height=inlay)labels();}
module lid_body(){difference(){lid();lid_text();}}
module lid(){
 difference(){
  body(Z,H,.25,.85);
  recess();
  button_cuts();
  for(p=[rgb_at,pwr_at])translate([p[0],Y+p[1],Z-.2])cylinder(d=led_d,h=3);
  for(i=[-1:1])translate([0,E-12.5+i*3.45,Z-.2])rotate([0,0,14])
   linear_extrude(height=3)rr(12-abs(i)*1.2,1.35,.66);
 }
 leaf();
 plungers();
 // Shoulders above both USB shells and above the RF shield
 sides(){
  pad(6.2,5,P+3.42,5,3.6,Z-P-3.42+.15);
  pad(5,E-5,P+3.42,4,3.4,Z-P-3.42+.15);
 }
 rails();
 tunnel(rgb_at,26.75,7.65,8.55,3.15);
 tunnel(pwr_at,25.70,4.20,4.90,2.30);
 upper_collar();usb_cap();
}
module hardware(){esp_board();max_board();}
module esp_board(){
 color("white")pad(-5.1,Y+18.4,P,5,5,1.6);
 color("red")pad(3.3,Y+19.95,P,1,1.8,.7);
 color("#ddd")for(x=[5.9,8.5])pad(x,Y+19.95,P,1,1.8,.7);
 sides()color("silver")for(i=[0:21])translate([12.7,Y+1.83+2.54*i,P])cylinder(d1=1.8,d2=.7,h=1.7,$fn=16);
 color("#202633")pad(0,Y+esp_l/2,esp_z,esp_w,esp_l,pcb);
 sides(){
  color("#e8d44c")pad(12.7,Y+esp_l/2,esp_z-2.54,2.54,55.88,2.54);
  color("gold")for(i=[0:21])pad(12.7,Y+1.83+2.54*i,esp_z-8.6,.64,.64,6.2);
  color("silver")translate([6.2,Y+5.8,P+1.645])rotate([90,0,0])linear_extrude(height=7.6)rr(9,3.3,1.45);
 }
 color("#222434")pad(0,E-7,P,18,26,1);
 color("silver")pad(0,E-10.1,P+1,17,18,2.3);
 for(y=[B,R]){
  color("silver")pad(button_x,y,P,4,3.6,switch_h-.55);
  color("#303135")translate([button_x,y,P+switch_h-.55])cylinder(d=2,h=.55);
 }
}
// Dupont plugs on the four wired pins. 3V3 and GND at the antenna end, GPIO17 and 18.
module esp_plugs(){
 for(p=[[-1,21],[1,21],[-1,12],[-1,11]])pad(p[0]*12.7,Y+1.83+2.54*p[1],esp_z-16.6,2.5,2.5,14);
}
module max_plugs(){pad(12.5,S+6,Q+2.6,2.5,10.2,14);}
module max_board(){
 color("#b98")for(x=[-4.95,.85,6.45])pad(x,S+1.75,Q,3,1.4,1.2);
 color("#17589d")box(-max_w/2,M-25.95,max_z,max_w,25.95,pcb); // length as seen in the printed seat
 color("#222831")pad(0,M-6,Q,30,12,11);
 color("#222831")pad(0,L-2.68,Q,31,2.9,12.6);
 color("silver")pad(0,flange_center,Q,31,flange_thick,flange_h);
 color("silver")pad(0,M+5,Q+1.8,17,6,9);
 sides()color("silver")translate([12.5,M+2,Q+6.3])rotate([-90,0,0])cylinder(d=5.6,h=5,$fn=6);
 color("gold")pad(12.5,S+6,Q,2.54,10.16,8.6);
 color("#292e33")pad(0,S+7,Q,10,5,2);
}
module sockets(){
 sides()pad(12.7,Y+esp_l/2,esp_z-17,2.6,55.88,14.4);
 pad(12.5,S+6,Q+2.6,2.6,10.2,14.4);
}
module flipped(){translate([0,Lf,H])rotate([180,0,0])children();}
// The front latch pair plus channel, housing and release-tool interface.
// Keep a short section of the end wall to give the gauge its correct width.
if(part=="lock_base")intersection(){base();box(-25,-1,-1,50,28,40);}
if(part=="lock_lid")translate([0,27,H])rotate([180,0,0])intersection(){lid();box(-25,-1,-1,50,28,40);}
if(part=="base")base();
if(part=="lid")flipped()lid();
if(part=="lid_body")flipped()lid_body();
if(part=="lid_text")flipped()lid_text();
if(part=="labels")labels();
if(part=="stops"){esp_stops();max_stop();max_fins();}
module esp_stops(){sides()esp_end_block();}
// Slicer modifier. Everything inside this block prints at 100% infill.
if(part=="solid_zone")box(-17.6,58.9,1.0,35.2,14.3,26);
if(part=="solid_posts")box(-11.3,27.6,1.0,22.6,28.6,21.8);
if(part=="hardware")hardware();
if(part=="esp_board")esp_board();
if(part=="max_board")max_board();
if(part=="esp_wired"){esp_board();esp_plugs();}
if(part=="max_wired"){max_board();max_plugs();}
if(part=="sockets")sockets();
if(part=="exploded"||part=="closed"){
 color("#e1e4e8")base();
 color("silver")discs();
 color("#f5b335"){lock_front(.5);lock_rear(.5);}
 if(show_boards)hardware();
 translate([0,0,part=="exploded"?28:0]){color("#4b9499")lid_body();color("#111")lid_text();}
}

// Optional flat tool. Squeeze until the flat shoulders touch the two case walls.
// Slide over either end with leads unplugged. Boss centres are 53 mm from grip edge.
module fork(){
 slab(0,2.5,0,44.5,5,3,1.25);
 sides(){
  translate([0,0,0])linear_extrude(height=3)
   polygon([[22.25,2],[22.25,47],[23.4,49],[23.4,57.5],[22.25,59],[19.65,59],
    [19.65,55.4],[17.23,53.75],[17.23,52.25],[19.65,50.6],[19.65,11],
    [19.48,9.5],[19,8],[18,6.7],[16.5,5.7],[14,5],[13,4],[13,2]]);
 }
}
if(part=="fork")fork();
