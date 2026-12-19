import test from 'node:test';
import assert from 'node:assert/strict';
import {validateBoard,verifyPart} from '../scripts/firmware-guards.mjs';
test('C5 model capacities reject cross-model and unknown hardware',()=>{
 const models=[{name:'headless',flash_sizes:[8388608]},{name:'touch 1.69',flash_sizes:[16777216]},{name:'touch 2.8',flash_sizes:[33554432]}];
 for (let n=0;n<3;n++) for(let m=0;m<3;m++) {
  const id=0x20 | 0x4000 | ((23+n)<<16);
  if(n===m) assert.equal(validateBoard(models[m],'ESP32-C5',id),2**(23+n));else assert.throws(()=>validateBoard(models[m],'ESP32-C5',id));
 }
 assert.throws(()=>validateBoard(models[0],'ESP32-S3',0x174020));
 assert.throws(()=>validateBoard(models[0],'ESP32-C5',0));
 assert.throws(()=>validateBoard(models[0],'ESP32-C5',0xffffff));
});
test('S3 16 MB model accepts ESP32-S3 16 MB and rejects C5 or 4/8 MB boards',()=>{
 const s3={name:'Hosyond ESP32-S3 N16R8',flash_sizes:[16777216],builds:[{chipFamily:'ESP32-S3',parts:[]}]};
 assert.equal(validateBoard(s3,'ESP32-S3',0x1840ef),16777216);
 assert.throws(()=>validateBoard(s3,'ESP32-C5',0x1840ef));
 assert.throws(()=>validateBoard(s3,'ESP32-S3',0x1740ef));
 assert.throws(()=>validateBoard(s3,'ESP32-S3',0x1640ef));
});
test('firmware bytes, size and SHA-256 must match before writing',async()=>{
 const data=new TextEncoder().encode('verified firmware');
 const hash=Buffer.from(await crypto.subtle.digest('SHA-256',data)).toString('hex');
 const part={offset:0x10000,bytes:data.length,sha256:hash};
 await verifyPart(part,data);
 await assert.rejects(()=>verifyPart({...part,bytes:data.length+1},data));
 await assert.rejects(()=>verifyPart({...part,sha256:'0'.repeat(64)},data));
 await assert.rejects(()=>verifyPart({...part,offset:-1},data));
});
test('S3 provisioning generates WebCrypto Ed25519 keys, mesh secrets, WLC_CTL payloads, bundle, and QR SVG',async()=>{
 const mod=await import('../scripts/wlc-s3-provision.mjs');
 assert.equal(mod.USB_ROLES.find(r=>r.recommended)?.id,'otg_host_vcp');
 const kp=await mod.generateEd25519Keypair('wlc-con-01@test');
 assert.match(kp.publicKey,/^ssh-ed25519 [A-Za-z0-9+/=]+ wlc-con-01@test$/);
 assert.match(kp.privateKey,/^-----BEGIN OPENSSH PRIVATE KEY-----\n[\s\S]+\n-----END OPENSSH PRIVATE KEY-----\n$/);
 assert.match(kp.fingerprint,/^SHA256:[A-Za-z0-9+/]+$/);
 assert.equal(await mod.computeSshFingerprint(kp.publicKey),kp.fingerprint);
 assert.throws(()=>mod.validateSshEd25519PublicKey('ssh-rsa AAAA test'));
 assert.throws(()=>mod.validateSshEd25519PublicKey(kp.publicKey+'\nWLC_CTL {}'));

 const meshKey=mod.generateMeshKey();
 assert.match(meshKey,/^[0-9a-f]{64}$/);
 assert.equal(mod.nextMeshHostname('wlc-con-01',1),'wlc-con-02');
 assert.equal(mod.nextMeshHostname('wlc-con-02',2),'wlc-con-03');

 const meshPayload=mod.buildProvisionPayload({
  hostname:'wlc-con-01',
  deployment_mode:'mesh',
  usb_role:'otg_host_vcp',
  security_tier:'gobag_rescue',
  authorized_keys:[kp.publicKey],
  admin_password:'rescue-pass',
  smarthands_pin:'482915',
  web_console_enabled:true,
  mesh_id:'rack-mesh-a',
  mesh_key:meshKey,
  default_baud:9600,
 });
 assert.equal(meshPayload.cmd,'provision');
 assert.equal(meshPayload.usb_role,'otg_host_vcp');
 assert.equal(meshPayload.mesh_key_hex,meshKey);
 assert.equal(meshPayload.mesh_role,'gateway');
 assert.equal(meshPayload.smarthands_password,'482915');
 assert.equal(meshPayload.smarthands_enabled,true);
 assert.equal(meshPayload.admin_password,'rescue-pass');
 assert.deepEqual(meshPayload.ports,{'/dev/ttyS1':{baud:9600},'/dev/ttyS2':{baud:9600}});
 for (const k of ['mesh_key','mesh_id','smarthands_pin','wifi_ssid','default_baud']) assert.ok(!(k in meshPayload),k);

 const strictPayload=mod.buildProvisionPayload({
  hostname:'wlc-oob-01',
  deployment_mode:'lan_oob',
  usb_role:'device_composite',
  security_tier:'high_permanent',
  authorized_keys:[kp.publicKey],
  admin_password:'ignored',
  smarthands_pin:'999999',
  web_console_enabled:true,
  wifi_ssid:'MGMT-WLAN',
  wifi_password:'super-secret-password',
  default_baud:115200,
 });
 // High-security sends no Go-Bag fields at all: an empty admin_password fails provisioning.
 for (const k of ['admin_password','smarthands_password','smarthands_enabled','web_console_enabled']) assert.ok(!(k in strictPayload),k);
 assert.equal(strictPayload.sta_ssid,'MGMT-WLAN');
 assert.equal(strictPayload.sta_psk,'super-secret-password');
 assert.equal(strictPayload.ports['/dev/ttyS1'].baud,115200);
 assert.throws(()=>mod.buildProvisionPayload({hostname:'wlc-01',deployment_mode:'hotspot',authorized_keys:[kp.publicKey],wifi_ssid:'AP',wifi_password:'only-eleven'}),/12 to 63/);
 assert.throws(()=>mod.buildProvisionPayload({hostname:'wlc-01',deployment_mode:'usb_ble',authorized_keys:[kp.publicKey],admin_password:'short'}),/8 to 128/);
 assert.throws(()=>mod.buildProvisionPayload({hostname:'wlc-01',deployment_mode:'usb_ble',authorized_keys:[kp.publicKey],smarthands_pin:'1234'}),/6 to 8/);

 assert.throws(()=>mod.buildProvisionPayload({hostname:'bad host!',deployment_mode:'usb_ble',authorized_keys:[kp.publicKey]}));
 assert.throws(()=>mod.buildProvisionPayload({hostname:'wlc-01',deployment_mode:'mesh',authorized_keys:[kp.publicKey],mesh_id:'m',mesh_key:'short'}));

 // WebSerial handshake against a simulated board: it must be asked (WLCINFO?) before it is
 // provisioned, and the port must be closed afterwards. The earlier mock replied without
 // being asked, which is how a wizard that never waited for the board passed its tests.
 const fakePort=fakeS3Port({reply:{ok:true,provisioned:true,serial:'ESP32S3-AABBCC',ssh_fingerprint:kp.fingerprint,ssh_host_key:kp.publicKey}});
 const resp=await mod.provisionOverSerial(fakePort,meshPayload,FAST);
 const sent=fakePort.written.filter(l=>l.startsWith('WLC_CTL '));
 assert.equal(sent.length,1);
 assert.deepEqual(JSON.parse(sent[0].slice(8)),meshPayload);
 assert.equal(fakePort.written[0],'WLCINFO?','asks the board before provisioning it');
 assert.equal(fakePort.closes,1);
 assert.equal(resp.serial,'ESP32S3-AABBCC');

 const bundle=mod.createConsoleBundle([
  {serial:resp.serial,hostname:'wlc-con-01',deployment_mode:'mesh',usb_role:'otg_host_vcp',security_tier:'gobag_rescue',ssh_host_key:resp.ssh_host_key,ssh_fingerprint:resp.ssh_fingerprint,default_baud:9600,mesh_id:'rack-mesh-a'},
 ]);
 assert.equal(bundle.schema,'wlc.console.profile.v1');
 assert.equal(bundle.nodes[0].endpoints.usb_ncm,'198.18.42.1:22');
 assert.equal('mesh_key' in bundle.nodes[0],false);

 const compact=mod.buildCompactPairingPayload(bundle.nodes[0]);
 const matrix=mod.encodeQrMatrix(compact);
 assert.ok(matrix.length>=21 && matrix.length===matrix[0].length);
 // Top-left finder corner (0,0) and dark module (8, n-8) must be dark
 assert.equal(matrix[0][0],1);
 assert.equal(matrix[matrix.length-8][8],1);
 const svg=mod.renderQrSvg(compact);
 assert.ok(svg.startsWith('<svg ') && svg.includes('shape-rendering="crispEdges"'));
});
test('S3 provisioning parses the firmware reply as wlc_admin_console actually sends it',async()=>{
 // handle_usb_ctl_line answers `WLC_CTL <json>` with `WLC_CTL_RESP <json>`, and UART0 prints a
 // status line every 2 s, so the reply arrives prefixed and interleaved. Field names follow
 // ControlRpc "provision" in wlc_ctl_rpc.cpp.
 const mod=await import('../scripts/wlc-s3-provision.mjs');
 const kp=await mod.generateEd25519Keypair('wlc-console');
 const reply=JSON.stringify({ok:true,provisioned:true,reboot_required:false,serial:'deadbeef0001',
  ssh_fingerprint:kp.fingerprint,ssh_host_key:kp.publicKey,host_ssh_fingerprint:kp.fingerprint});
 const raw=`product=esp32-s3-console version=2026.12.18+dev0001 mode=usb_ble\r\nWLC_CTL_RESP ${reply}\r\n`;
 const parsed=mod.parseProvisionResponse(raw);
 assert.equal(parsed?.serial,'deadbeef0001');
 assert.equal(parsed.ssh_fingerprint,kp.fingerprint);
 assert.throws(()=>mod.parseProvisionResponse('WLC_CTL_RESP {"ok":false,"error":"provision_denied_need_boot_or_admin"}'),/provision_denied_need_boot_or_admin/);
 assert.throws(()=>mod.parseProvisionResponse(`WLC_CTL_RESP {"ok":true,"host_ssh_fingerprint":"${kp.fingerprint}"}`),/missing required/);
});

// A simulated board on a WebSerial port. It answers WLCINFO? with a status line and
// WLC_CTL with a WLC_CTL_RESP, after an optional boot delay and after dropping the first
// `dropLines` lines, the way a board that is not yet reading loses them.
function fakeS3Port({dropLines=0,bootMs=0,silent=false,reply}={}){
 const enc=new TextEncoder(),dec=new TextDecoder();
 const blob=new Uint8Array(51);const dv=new DataView(blob.buffer);dv.setUint32(0,11);blob.set(enc.encode('ssh-ed25519'),4);dv.setUint32(15,32);blob.fill(7,19);
 const hostKey='ssh-ed25519 '+Buffer.from(blob).toString('base64');
 let controller,readyAt=0,buf='',dropped=0;
 const port={readable:null,writable:null,opens:0,closes:0,written:[],hostKey,
  async open(){port.opens++;
   port.readable=new ReadableStream({start(c){controller=c;}});
   port.writable=new WritableStream({write(chunk){buf+=dec.decode(chunk);let i;while((i=buf.indexOf('\n'))>=0){const line=buf.slice(0,i).trim();buf=buf.slice(i+1);if(line)onLine(line);}}});
   readyAt=Date.now()+bootMs;
   if(bootMs)controller.enqueue(enc.encode('ESP-ROM:esp32s3-20210327\r\nrst:0x1 (POWERON),boot:0x8\r\n'));},
  async close(){port.closes++;port.readable=null;port.writable=null;}};
 function onLine(line){port.written.push(line);
  if(silent||Date.now()<readyAt)return;
  if(dropped<dropLines){dropped++;return;}
  if(line==='WLCINFO?')controller.enqueue(enc.encode('fw=dev0003 product=esp32-s3-console version=2026.12.19+dev0003 serial=7c4fad220a64 mode=usb_ble sec=high_permanent prov=0 ports=2 mesh=0 pending_confirm=0 log_bytes=0\r\n'));
  else if(line.startsWith('WLC_CTL '))controller.enqueue(enc.encode('WLC_CTL_RESP '+JSON.stringify(reply??{ok:true,provisioned:true,serial:'7c4fad220a64',ssh_fingerprint:'SHA256:abc',ssh_host_key:hostKey})+'\r\n'));}
 return port;
}
const FAST={probeIntervalMs:40,readyTimeoutMs:800,responseTimeoutMs:400,openTimeoutMs:100};

test('S3 provisioner survives a board that loses the first line, and closes the port',async()=>{
 const {provisionOverSerial}=await import('../scripts/wlc-s3-provision.mjs');
 const port=fakeS3Port({dropLines:1});
 const r=await provisionOverSerial(port,{cmd:'provision'},FAST);
 assert.equal(r.serial,'7c4fad220a64');
 assert.equal(r.ssh_host_key,port.hostKey);
 assert.ok(port.written.filter(l=>l==='WLCINFO?').length>=2,'probed again after the lost line');
 assert.equal(port.written.filter(l=>l.startsWith('WLC_CTL ')).length,1,'provisioned exactly once');
 assert.deepEqual([port.opens,port.closes],[1,1]);
});

test('S3 provisioner waits for a board that is still booting',async()=>{
 const {provisionOverSerial}=await import('../scripts/wlc-s3-provision.mjs');
 const port=fakeS3Port({bootMs:200});
 const r=await provisionOverSerial(port,{cmd:'provision'},FAST);
 assert.equal(r.ssh_fingerprint,'SHA256:abc');
 assert.equal(port.closes,1);
});

test('S3 provisioner reports silence, reboots and rejections, and still closes the port',async()=>{
 const {provisionOverSerial}=await import('../scripts/wlc-s3-provision.mjs');
 const silent=fakeS3Port({silent:true});
 await assert.rejects(provisionOverSerial(silent,{cmd:'provision'},FAST),/did not answer.*nothing was received/);
 assert.equal(silent.closes,1);
 assert.equal(silent.written.filter(l=>l.startsWith('WLC_CTL ')).length,0,'never provisions a board that has not answered');
 const booting=fakeS3Port({bootMs:60000});
 await assert.rejects(provisionOverSerial(booting,{cmd:'provision'},FAST),/rebooting/);
 assert.equal(booting.closes,1);
 const denied=fakeS3Port({reply:{ok:false,error:'provision_denied_need_boot_or_admin'}});
 await assert.rejects(provisionOverSerial(denied,{cmd:'provision'},FAST),/provision_denied_need_boot_or_admin/);
 assert.equal(denied.closes,1);
});

test('S3 provisioner refuses a port another tool on the page already has open',async()=>{
 const {provisionOverSerial}=await import('../scripts/wlc-s3-provision.mjs');
 const port=fakeS3Port();
 port.readable=new ReadableStream();port.writable=new WritableStream();
 await assert.rejects(provisionOverSerial(port,{cmd:'provision'},FAST),/already open/);
 assert.deepEqual([port.opens,port.closes],[0,0],'leaves the other tool\'s port alone');
});

test('S3 status line parser reads the WLCINFO? fields',async()=>{
 const {parseStatusLine}=await import('../scripts/wlc-s3-provision.mjs');
 assert.deepEqual(
  (({product,serial,version,prov})=>({product,serial,version,prov}))(parseStatusLine('noise\r\nfw=dev0003 product=esp32-s3-console version=2026.12.19+dev0003 serial=7c4fad220a64 mode=usb_ble sec=high_permanent prov=1 ports=2 mesh=0 pending_confirm=0 log_bytes=0\r\n')),
  {product:'esp32-s3-console',serial:'7c4fad220a64',version:'2026.12.19+dev0003',prov:'1'});
 assert.equal(parseStatusLine('ESP-ROM:esp32s3\r\n'),null);
});
