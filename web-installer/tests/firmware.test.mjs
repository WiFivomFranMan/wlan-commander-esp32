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
  smarthands_pin:'1234',
  web_console_enabled:true,
  mesh_id:'rack-mesh-a',
  mesh_key:meshKey,
  default_baud:9600,
 });
 assert.equal(meshPayload.cmd,'provision');
 assert.equal(meshPayload.usb_role,'otg_host_vcp');
 assert.equal(meshPayload.mesh_key,meshKey);

 const strictPayload=mod.buildProvisionPayload({
  hostname:'wlc-oob-01',
  deployment_mode:'lan_oob',
  usb_role:'device_composite',
  security_tier:'high_permanent',
  authorized_keys:[kp.publicKey],
  admin_password:'ignored',
  smarthands_pin:'9999',
  web_console_enabled:true,
  wifi_ssid:'MGMT-WLAN',
  wifi_password:'super-secret-password',
  default_baud:115200,
 });
 assert.equal(strictPayload.admin_password,'');
 assert.equal(strictPayload.smarthands_pin,'');
 assert.equal(strictPayload.web_console_enabled,false);

 assert.throws(()=>mod.buildProvisionPayload({hostname:'bad host!',deployment_mode:'usb_ble',authorized_keys:[kp.publicKey]}));
 assert.throws(()=>mod.buildProvisionPayload({hostname:'wlc-01',deployment_mode:'mesh',authorized_keys:[kp.publicKey],mesh_id:'m',mesh_key:'short'}));

 // Mock WebSerial handshake across chunked input
 let written='';
 let openedBaud=0;
 const enc=new TextEncoder();
 const chunks=[
  enc.encode('boot log: ready\r\n'),
  enc.encode(`{"ok":true,"serial":"ESP32S3-AABBCC",`),
  enc.encode(`"ssh_fingerprint":"${kp.fingerprint}","ssh_host_key":"${kp.publicKey}"}\n`),
 ];
 const fakePort={
  readable:null,
  writable:null,
  async open({baudRate}){
   openedBaud=baudRate;
   this.writable={getWriter(){return {async write(u){written+=new TextDecoder().decode(u);},releaseLock(){}};}};
   let idx=0;
   this.readable={getReader(){return {async read(){return idx<chunks.length?{value:chunks[idx++],done:false}:{value:undefined,done:true};},async cancel(){},releaseLock(){}};}};
  },
 };
 const resp=await mod.provisionOverSerial(fakePort,meshPayload);
 assert.equal(openedBaud,115200);
 assert.ok(written.startsWith('\nWLC_CTL '));
 assert.ok(written.endsWith('\n'));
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
