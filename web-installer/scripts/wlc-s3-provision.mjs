// Browser & Node pure-ES-module provisioning, WebCrypto Ed25519 keygen,
// 3-pack mesh sequencing, WebSerial WLC_CTL handshake, and pure-JS SVG QR export.

export const DEPLOYMENT_MODES = [
  {
    id: 'usb_ble',
    label: 'Field Cable: USB + BLE Only (WIPS-Safe, Wi-Fi Off)',
    shortLabel: 'USB + BLE Only',
    description: 'Keeps the Wi-Fi radio completely off to avoid enterprise WIPS alarms. Console over USB-C and BLE 5.0.',
  },
  {
    id: 'hotspot',
    label: 'Go-Bag / Smart-Hands Rescue Hotspot (WPA2/WPA3 SoftAP + Offline Web Console)',
    shortLabel: 'Rescue Hotspot',
    description: 'Broadcasts a local WPA2/WPA3 rescue AP with an offline browser terminal for smart-hands technicians.',
  },
  {
    id: 'lan_oob',
    label: 'Permanent LAN Out-of-Band Console Server (WPA2/3 or 802.1X EAP)',
    shortLabel: 'LAN OOB Server',
    description: 'Joins your management WLAN via WPA2/WPA3 PSK or 802.1X EAP for permanent out-of-band SSH console access.',
  },
  {
    id: 'mesh',
    label: 'Multi-Rack Mesh Kit (Sequential 3-Pack Flasher)',
    shortLabel: '3-Pack Rack Mesh',
    description: 'Provisions up to three nodes sequentially (wlc-con-01 -> wlc-con-02 -> wlc-con-03) with a shared 256-bit mesh key.',
  },
];

export const USB_ROLES = [
  {
    id: 'otg_host_vcp',
    label: 'Easy Option: USB-OTG Host (USB-to-Serial Cables, Switch USB-C Consoles & USB Hubs)',
    recommended: true,
    description: 'USB Port 2 acts as a USB Host for FTDI/CP2102/CH340/PL2303 console cables, switch USB-C ports, and USB hubs.',
  },
  {
    id: 'device_composite',
    label: 'Wired Client: iPhone / iPad / Laptop USB-C (CDC-NCM 198.18.42.1 Ethernet + USB Serial)',
    recommended: false,
    description: 'Presents a CDC-NCM Ethernet link at 198.18.42.1 alongside USB Serial for direct wired phone/tablet tethering.',
  },
  {
    id: 'device_hid_kvm',
    label: 'Crash-Cart USB HID Keyboard + Serial',
    recommended: false,
    description: 'Acts as a USB HID keyboard + serial console bridge for crash-cart recovery workflows.',
  },
];

export const SECURITY_TIERS = [
  {
    id: 'gobag_rescue',
    label: 'Go-Bag & Smart-Hands Rescue (Ed25519 Key + Admin Password + Optional Smart-Hands PIN & Offline Web Terminal)',
    description: 'Requires an Ed25519 key and enables optional admin password, Smart-Hands PIN, and offline web terminal.',
  },
  {
    id: 'high_permanent',
    label: 'High-Security Permanent Install (Strict Ed25519 SSH/BLE Key Only)',
    description: 'Disables passwords, Smart-Hands PIN, and offline web terminal; SSH and BLE accept Ed25519 keys only.',
  },
];

export const ALLOWED_BAUD_RATES = [1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600];

const DEPLOYMENT_MODE_IDS = new Set(DEPLOYMENT_MODES.map((m) => m.id));
const USB_ROLE_IDS = new Set(USB_ROLES.map((r) => r.id));
const SECURITY_TIER_IDS = new Set(SECURITY_TIERS.map((t) => t.id));
const HOSTNAME_RE = /^[a-zA-Z0-9](?:[a-zA-Z0-9-]{0,30}[a-zA-Z0-9])?$/;
const MESH_KEY_RE = /^[0-9a-f]{64}$/;
const CONTROL_CHAR_RE = /[\r\n\x00-\x1f\x7f]/;

function assertNoControlChars(value, field) {
  if (typeof value !== 'string') {
    throw new Error(`${field} must be a string.`);
  }
  if (CONTROL_CHAR_RE.test(value)) {
    throw new Error(`${field} contains invalid control or newline characters.`);
  }
}

export function validateHostname(hostname) {
  const clean = String(hostname || '').trim();
  if (!HOSTNAME_RE.test(clean)) {
    throw new Error('Hostname must be 1-32 characters using letters, digits, or hyphens (cannot start or end with a hyphen).');
  }
  return clean;
}

function bytesToBase64(bytes) {
  let binary = '';
  for (let i = 0; i < bytes.length; i++) binary += String.fromCharCode(bytes[i]);
  return btoa(binary);
}

function base64ToBytes(b64) {
  const binary = atob(b64);
  const out = new Uint8Array(binary.length);
  for (let i = 0; i < binary.length; i++) out[i] = binary.charCodeAt(i);
  return out;
}

function concatBytes(...arrays) {
  const total = arrays.reduce((sum, a) => sum + a.length, 0);
  const out = new Uint8Array(total);
  let offset = 0;
  for (const arr of arrays) {
    out.set(arr, offset);
    offset += arr.length;
  }
  return out;
}

function uint32be(n) {
  const out = new Uint8Array(4);
  new DataView(out.buffer).setUint32(0, n >>> 0, false);
  return out;
}

function sshString(input) {
  const bytes = typeof input === 'string' ? new TextEncoder().encode(input) : input;
  return concatBytes(uint32be(bytes.length), bytes);
}

function wrapLines(str, width = 70) {
  const lines = [];
  for (let i = 0; i < str.length; i += width) lines.push(str.slice(i, i + width));
  return lines.join('\n');
}

export function validateSshEd25519PublicKey(keyStr) {
  assertNoControlChars(keyStr, 'SSH public key');
  const trimmed = keyStr.trim();
  const parts = trimmed.split(/\s+/);
  if (parts.length < 2 || parts[0] !== 'ssh-ed25519') {
    throw new Error('Authorized key must start with "ssh-ed25519 ".');
  }
  let blob;
  try {
    blob = base64ToBytes(parts[1]);
  } catch {
    throw new Error('Authorized ssh-ed25519 key has invalid base64.');
  }
  // Wire format: uint32(11) + "ssh-ed25519" + uint32(32) + 32-byte key = 51 bytes
  if (blob.length !== 51) {
    throw new Error('Authorized ssh-ed25519 key blob must decode to 51 bytes.');
  }
  const view = new DataView(blob.buffer, blob.byteOffset, blob.byteLength);
  const typeLen = view.getUint32(0, false);
  const typeName = new TextDecoder().decode(blob.slice(4, 4 + typeLen));
  const keyLen = view.getUint32(4 + typeLen, false);
  if (typeLen !== 11 || typeName !== 'ssh-ed25519' || keyLen !== 32) {
    throw new Error('Authorized key blob is not a valid ssh-ed25519 key.');
  }
  return trimmed;
}

export async function computeSshFingerprint(publicKey) {
  const normalized = validateSshEd25519PublicKey(publicKey);
  const blob = base64ToBytes(normalized.split(/\s+/)[1]);
  const digest = new Uint8Array(await crypto.subtle.digest('SHA-256', blob));
  return 'SHA256:' + bytesToBase64(digest).replace(/=+$/, '');
}

function extractEd25519SeedFromPkcs8(pkcs8Bytes) {
  // Standard PKCS#8 Ed25519 private key ends with OCTET STRING (0x04 0x20) + 32-byte seed.
  if (pkcs8Bytes.length < 34) {
    throw new Error('Exported Ed25519 PKCS#8 private key is unexpectedly short.');
  }
  const seedOffset = pkcs8Bytes.length - 32;
  if (pkcs8Bytes[seedOffset - 2] !== 0x04 || pkcs8Bytes[seedOffset - 1] !== 0x20) {
    throw new Error('Unexpected Ed25519 PKCS#8 key encoding.');
  }
  return pkcs8Bytes.slice(seedOffset);
}

export function formatOpenSshPublicKey(rawPub32, comment = 'wlc-console') {
  if (!(rawPub32 instanceof Uint8Array) || rawPub32.length !== 32) {
    throw new Error('Ed25519 public key must be 32 bytes.');
  }
  assertNoControlChars(comment, 'Key comment');
  const pubBlob = concatBytes(sshString('ssh-ed25519'), sshString(rawPub32));
  const suffix = comment.trim() ? ` ${comment.trim()}` : '';
  return `ssh-ed25519 ${bytesToBase64(pubBlob)}${suffix}`;
}

export function formatOpenSshPrivateKey(rawPub32, seed32, comment = 'wlc-console') {
  if (!(rawPub32 instanceof Uint8Array) || rawPub32.length !== 32) {
    throw new Error('Ed25519 public key must be 32 bytes.');
  }
  if (!(seed32 instanceof Uint8Array) || seed32.length !== 32) {
    throw new Error('Ed25519 private seed must be 32 bytes.');
  }
  assertNoControlChars(comment, 'Key comment');

  const pubBlob = concatBytes(sshString('ssh-ed25519'), sshString(rawPub32));
  const check = crypto.getRandomValues(new Uint8Array(4));
  const privPayload = concatBytes(
    check,
    check,
    sshString('ssh-ed25519'),
    sshString(rawPub32),
    sshString(concatBytes(seed32, rawPub32)),
    sshString(comment.trim())
  );
  const padLen = (8 - (privPayload.length % 8)) % 8;
  const padding = new Uint8Array(padLen);
  for (let i = 0; i < padLen; i++) padding[i] = i + 1;
  const paddedPriv = concatBytes(privPayload, padding);

  const fullBlob = concatBytes(
    new TextEncoder().encode('openssh-key-v1\0'),
    sshString('none'),
    sshString('none'),
    sshString(new Uint8Array(0)),
    uint32be(1),
    sshString(pubBlob),
    sshString(paddedPriv)
  );
  return `-----BEGIN OPENSSH PRIVATE KEY-----\n${wrapLines(bytesToBase64(fullBlob), 70)}\n-----END OPENSSH PRIVATE KEY-----\n`;
}

export async function generateEd25519Keypair(comment = 'wlc-console@browser') {
  if (!crypto?.subtle?.generateKey) {
    throw new Error('WebCrypto SubtleCrypto is unavailable in this context.');
  }
  const keyPair = await crypto.subtle.generateKey({ name: 'Ed25519' }, true, ['sign', 'verify']);
  const rawPub = new Uint8Array(await crypto.subtle.exportKey('raw', keyPair.publicKey));
  const pkcs8 = new Uint8Array(await crypto.subtle.exportKey('pkcs8', keyPair.privateKey));
  const seed = extractEd25519SeedFromPkcs8(pkcs8);
  const publicKey = formatOpenSshPublicKey(rawPub, comment);
  const privateKey = formatOpenSshPrivateKey(rawPub, seed, comment);
  const fingerprint = await computeSshFingerprint(publicKey);
  return { publicKey, privateKey, fingerprint, comment };
}

export function generateMeshKey() {
  const bytes = crypto.getRandomValues(new Uint8Array(32));
  return Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');
}

export function nextMeshHostname(currentHostname, nodeIndex = 1) {
  const clean = String(currentHostname || 'wlc-con-01').trim();
  const match = clean.match(/^(.*?)(\d+)$/);
  if (match) {
    const prefix = match[1];
    const width = match[2].length;
    const nextNum = Number(match[2]) + 1;
    return `${prefix}${String(nextNum).padStart(width, '0')}`;
  }
  return `${clean}-${String(nodeIndex + 1).padStart(2, '0')}`;
}

export function buildProvisionPayload(config) {
  const hostname = validateHostname(config?.hostname);
  const deployment_mode = String(config?.deployment_mode || '');
  if (!DEPLOYMENT_MODE_IDS.has(deployment_mode)) {
    throw new Error(`Unsupported deployment mode: ${deployment_mode}`);
  }
  const usb_role = String(config?.usb_role || 'otg_host_vcp');
  if (!USB_ROLE_IDS.has(usb_role)) {
    throw new Error(`Unsupported USB Port 2 role: ${usb_role}`);
  }
  const security_tier = String(config?.security_tier || 'gobag_rescue');
  if (!SECURITY_TIER_IDS.has(security_tier)) {
    throw new Error(`Unsupported security tier: ${security_tier}`);
  }

  const rawKeys = Array.isArray(config?.authorized_keys) ? config.authorized_keys : [];
  const authorized_keys = rawKeys
    .map((k) => String(k || '').trim())
    .filter(Boolean)
    .map((k) => validateSshEd25519PublicKey(k));
  if (authorized_keys.length === 0) {
    throw new Error('At least one valid ssh-ed25519 authorized public key is required.');
  }

  const default_baud = Number(config?.default_baud ?? 9600);
  if (!Number.isInteger(default_baud) || !ALLOWED_BAUD_RATES.includes(default_baud)) {
    throw new Error(`Unsupported default baud rate: ${config?.default_baud}`);
  }

  // The payload is a patch for the firmware's ConfigStore (wlc_config.cpp), in its own
  // field names, carrying each setting only where it applies. An empty string is not "unset"
  // to the firmware: `admin_password: ""` is a password shorter than 8 characters and fails
  // provisioning. The wizard used its own names (wifi_ssid, mesh_key, smarthands_pin) and
  // sent every field always, so only USB+BLE could ever provision, and not in high-security
  // mode (found on hardware 2026-12-19). provision-contract.json, read by the firmware host
  // tests, pins these exact payloads.
  const isStrict = security_tier === 'high_permanent';
  const payload = {
    cmd: 'provision',
    hostname,
    deployment_mode,
    usb_role,
    security_tier,
    authorized_keys,
    ports: {
      '/dev/ttyS1': { baud: default_baud },
      '/dev/ttyS2': { baud: default_baud },
    },
  };

  if (!isStrict) {
    const admin_password = String(config?.admin_password ?? '');
    assertNoControlChars(admin_password, 'Admin password');
    if (admin_password) {
      if (admin_password.length < 8 || admin_password.length > 128) {
        throw new Error('Admin password must be 8 to 128 characters.');
      }
      payload.admin_password = admin_password;
    }
    const smarthands_pin = String(config?.smarthands_pin ?? '').trim();
    if (smarthands_pin) {
      if (!/^\d{6,8}$/.test(smarthands_pin)) {
        throw new Error('Smart-Hands PIN must be 6 to 8 digits when provided.');
      }
      payload.smarthands_enabled = true;
      payload.smarthands_password = smarthands_pin;
    }
    payload.web_console_enabled = Boolean(config?.web_console_enabled);
  }

  const wifi_ssid = String(config?.wifi_ssid ?? '').trim();
  const wifi_password = String(config?.wifi_password ?? '');
  assertNoControlChars(wifi_ssid, 'Wi-Fi SSID');
  assertNoControlChars(wifi_password, 'Wi-Fi password');
  const ssidOk = wifi_ssid && new TextEncoder().encode(wifi_ssid).length <= 32;

  if (deployment_mode === 'hotspot') {
    if (!ssidOk) throw new Error('Hotspot SSID must be 1 to 32 UTF-8 bytes.');
    if (wifi_password.length < 12 || wifi_password.length > 63) {
      throw new Error('Hotspot passphrase must be 12 to 63 characters.');
    }
    payload.ap_ssid = wifi_ssid;
    payload.ap_psk = wifi_password;
  }

  if (deployment_mode === 'lan_oob') {
    if (!ssidOk) throw new Error('LAN Wi-Fi SSID must be 1 to 32 UTF-8 bytes.');
    payload.sta_ssid = wifi_ssid;
    const eap_identity = String(config?.eap_identity ?? '').trim();
    const eap_password = String(config?.eap_password ?? '');
    assertNoControlChars(eap_identity, '802.1X EAP identity');
    assertNoControlChars(eap_password, '802.1X EAP password');
    if (eap_identity) {
      if (!eap_password) throw new Error('802.1X needs a password with the identity.');
      payload.eap_method = 'peap';
      payload.eap_identity = eap_identity;
      payload.eap_username = eap_identity;
      payload.eap_password = eap_password;
    } else if (wifi_password) {
      if (wifi_password.length < 8 || wifi_password.length > 63) {
        throw new Error('LAN Wi-Fi passphrase must be 8 to 63 characters.');
      }
      payload.sta_psk = wifi_password;
    }
  }

  if (deployment_mode === 'mesh') {
    // mesh_id names the 3-pack in the exported bundle; the firmware has no field for it.
    const mesh_id = String(config?.mesh_id ?? '').trim();
    assertNoControlChars(mesh_id, 'Mesh ID');
    if (!mesh_id || mesh_id.length > 32) {
      throw new Error('Mesh ID must be 1 to 32 characters.');
    }
    const mesh_key = String(config?.mesh_key ?? '').trim().toLowerCase();
    if (!MESH_KEY_RE.test(mesh_key)) {
      throw new Error('Mesh key must be a 64-character lowercase hex string (256-bit).');
    }
    payload.mesh_key_hex = mesh_key;
    // Node 1 of the 3-pack is the gateway; the firmware defaults to gateway if omitted.
    payload.mesh_role = config?.mesh_role === 'node' ? 'node' : 'gateway';
  }

  return payload;
}

export function parseProvisionResponse(raw) {
  const lines = String(raw || '').split(/\r?\n/);
  for (const line of lines) {
    const trimmed = line.trim();
    if (!trimmed) continue;
    // The firmware answers `WLC_CTL <json>` with `WLC_CTL_RESP <json>` on UART0 / CDC-ACM
    // (wlc_admin_console.ino handle_usb_ctl_line). Accept bare JSON and the request prefix too.
    const candidate = trimmed.startsWith('WLC_CTL_RESP ')
      ? trimmed.slice(13).trim()
      : trimmed.startsWith('WLC_CTL ') ? trimmed.slice(8).trim() : trimmed;
    if (!candidate.startsWith('{')) continue;
    try {
      const obj = JSON.parse(candidate);
      if (typeof obj.ok !== 'boolean') continue;
      if (!obj.ok) {
        throw new Error(obj.error || 'Device rejected provisioning payload.');
      }
      if (!obj.serial || !obj.ssh_fingerprint || !obj.ssh_host_key) {
        throw new Error('Device response missing required serial, ssh_fingerprint, or ssh_host_key.');
      }
      return {
        ok: true,
        serial: String(obj.serial),
        ssh_fingerprint: String(obj.ssh_fingerprint),
        ssh_host_key: validateSshEd25519PublicKey(String(obj.ssh_host_key)),
      };
    } catch (err) {
      if (err instanceof SyntaxError) continue;
      throw err;
    }
  }
  return null;
}

// Parses the board's `WLCINFO?` status line (`fw=… product=… version=… serial=…`).
export function parseStatusLine(raw) {
  for (const line of String(raw || '').split(/\r?\n/)) {
    if (!line.includes('product=') || !line.includes('serial=')) continue;
    const fields = {};
    for (const tok of line.trim().split(/\s+/)) {
      const eq = tok.indexOf('=');
      if (eq > 0) fields[tok.slice(0, eq)] = tok.slice(eq + 1);
    }
    if (fields.product && fields.serial) return fields;
  }
  return null;
}

// What the port said, for an error message: a reboot, nothing, or the last printable text.
function describeReceived(raw) {
  if (raw.includes('ESP-ROM')) return ' (it was rebooting while we waited)';
  const printable = raw.replace(/[^\x20-\x7e]+/g, ' ').replace(/\s+/g, ' ').trim();
  if (!printable) return ' (nothing was received)';
  return ` (last received: "${printable.slice(-120)}")`;
}

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

// Opens the port, waits until the board answers `WLCINFO?`, sends the provisioning line and
// waits for its `WLC_CTL_RESP`. Always closes a port it opened, whatever happens.
//
// The readiness probe exists because a line written before the board's loop is reading is
// simply lost: the board may still be booting from the installer's reset, or from a reset
// the port's control lines cause on open. Without it the wizard wrote once, straight after
// opening, and reported a bare timeout (seen on hardware 2026-12-19). A port this page
// already has open (the installer dialog keeps it) is refused rather than shared, since its
// reader belongs to the other tool.
export async function provisionOverSerial(port, payload, options = {}) {
  if (!port?.open) throw new Error('No openable WebSerial port selected.');
  if (port.readable || port.writable) {
    throw new Error('That serial port is already open in this page, most likely by the installer dialog. Close the dialog (or reload the page) and try again.');
  }
  const openBy = Date.now() + (options.openTimeoutMs ?? 6000);
  for (;;) {
    try {
      await port.open({ baudRate: options.baudRate ?? 115200, bufferSize: 8192 });
      break;
    } catch (err) {
      if (Date.now() >= openBy) throw new Error(`Could not open the serial port: ${err?.message || err}. Close any other program using it and try again.`);
      await sleep(250);
    }
  }
  try {
    return await provisionOnOpenPort(port, payload, options);
  } finally {
    await port.close().catch(() => {});
  }
}

async function provisionOnOpenPort(port, payload, options) {
  const probeIntervalMs = options.probeIntervalMs ?? 700;
  const encoder = new TextEncoder();
  const decoder = new TextDecoder();
  const reader = port.readable.getReader();
  let raw = '';
  let readerDone = false;
  const pump = (async () => {
    try {
      for (;;) {
        const { value, done } = await reader.read();
        if (done) break;
        raw += decoder.decode(value, { stream: true });
        if (raw.length > 65536) raw = raw.slice(-32768);
      }
    } catch {
      // Cancelled when we finish, or the device went away; readerDone says which matters.
    } finally {
      readerDone = true;
    }
  })();
  const write = async (text) => {
    const writer = port.writable.getWriter();
    try {
      await writer.write(encoder.encode(text));
    } finally {
      writer.releaseLock();
    }
  };

  try {
    // 1. Wait for the board to answer.
    const readyBy = Date.now() + (options.readyTimeoutMs ?? 10000);
    const probeStart = raw.length;
    let status = null;
    while (!status && !readerDone && Date.now() < readyBy) {
      await write('\nWLCINFO?\n');
      const nextProbe = Date.now() + probeIntervalMs;
      while (!status && !readerDone && Date.now() < nextProbe) {
        status = parseStatusLine(raw.slice(probeStart));
        if (!status) await sleep(25);
      }
    }
    if (!status) {
      throw new Error(`The board did not answer on this port${describeReceived(raw.slice(probeStart))}. Check that you picked the board's COM (USB-serial) port, press RST, and try again.`);
    }
    if (status.product !== 'esp32-s3-console') {
      throw new Error(`This port is a ${status.product} board, not an ESP32-S3 Admin & Console.`);
    }

    // 2. Provision.
    const sentAt = raw.length;
    await write(`\nWLC_CTL ${JSON.stringify(payload)}\n`);
    const doneBy = Date.now() + (options.responseTimeoutMs ?? 8000);
    while (!readerDone && Date.now() < doneBy) {
      const parsed = parseProvisionResponse(raw.slice(sentAt)); // throws on a rejection
      if (parsed) return parsed;
      await sleep(25);
    }
    const parsed = parseProvisionResponse(raw.slice(sentAt));
    if (parsed) return parsed;
    throw new Error(`Timed out waiting for WLC_CTL JSON confirmation from the ESP32-S3${describeReceived(raw.slice(sentAt))}.`);
  } finally {
    await reader.cancel().catch(() => {});
    await pump;
    reader.releaseLock();
  }
}

export function createConsoleBundle(nodes, now = new Date()) {
  if (!Array.isArray(nodes) || nodes.length === 0) {
    throw new Error('At least one provisioned node is required to export .wlc-console.json.');
  }
  return {
    // The file names no product: programs recognise a console file by this text. Never change it.
    schema: 'wlc.console.profile.v1',
    created_at: now.toISOString(),
    nodes: nodes.map((n) => ({
      serial: n.serial,
      hostname: n.hostname,
      deployment_mode: n.deployment_mode,
      usb_role: n.usb_role,
      security_tier: n.security_tier,
      ssh_host_key: n.ssh_host_key,
      ssh_fingerprint: n.ssh_fingerprint,
      default_baud: n.default_baud,
      ...(n.mesh_id ? { mesh_id: n.mesh_id } : {}),
      endpoints: {
        usb_ncm: '198.18.42.1:22',
        mdns: `${n.hostname}.local:22`,
        ble_name: n.hostname,
      },
      provisioned_at: n.provisioned_at || now.toISOString(),
    })),
  };
}

export function buildCompactPairingPayload(node) {
  return JSON.stringify({
    v: 1,
    serial: node.serial,
    hostname: node.hostname,
    ssh_fingerprint: node.ssh_fingerprint,
    deployment_mode: node.deployment_mode,
  });
}

// ---------------------------------------------------------------------------
// Pure-JS ISO/IEC 18004 QR Code Generator (Byte mode, ECC M, Versions 1-12)
// Zero external dependencies; CSP-safe SVG output.
// ---------------------------------------------------------------------------

const QR_EXP = new Uint8Array(512);
const QR_LOG = new Uint8Array(256);
{
  let x = 1;
  for (let i = 0; i < 255; i++) {
    QR_EXP[i] = x;
    QR_EXP[i + 255] = x;
    QR_LOG[x] = i;
    x <<= 1;
    if (x & 0x100) x ^= 0x11d;
  }
}

function gfMul(a, b) {
  return a === 0 || b === 0 ? 0 : QR_EXP[QR_LOG[a] + QR_LOG[b]];
}

function rsGeneratorPoly(degree) {
  let poly = new Uint8Array([1]);
  for (let i = 0; i < degree; i++) {
    const next = new Uint8Array(poly.length + 1);
    const root = QR_EXP[i];
    for (let j = 0; j < poly.length; j++) {
      next[j] ^= poly[j];
      next[j + 1] ^= gfMul(poly[j], root);
    }
    poly = next;
  }
  return poly;
}

function rsComputeEcc(data, ecLen) {
  const gen = rsGeneratorPoly(ecLen);
  const res = new Uint8Array(ecLen);
  for (let i = 0; i < data.length; i++) {
    const factor = data[i] ^ res[0];
    res.copyWithin(0, 1);
    res[ecLen - 1] = 0;
    for (let j = 0; j < ecLen; j++) {
      res[j] ^= gfMul(gen[j + 1], factor);
    }
  }
  return res;
}

// [version, ecPerBlock, g1Count, g1Data, g2Count, g2Data, alignCenters]
const QR_M_SPECS = [
  null,
  [1, 10, 1, 16, 0, 0, []],
  [2, 16, 1, 28, 0, 0, [6, 18]],
  [3, 26, 1, 44, 0, 0, [6, 22]],
  [4, 18, 2, 32, 0, 0, [6, 26]],
  [5, 24, 2, 43, 0, 0, [6, 30]],
  [6, 16, 4, 27, 0, 0, [6, 34]],
  [7, 18, 4, 31, 0, 0, [6, 22, 38]],
  [8, 22, 2, 38, 2, 39, [6, 24, 42]],
  [9, 22, 3, 36, 2, 37, [6, 26, 46]],
  [10, 26, 4, 43, 1, 44, [6, 28, 50]],
  [11, 30, 1, 50, 4, 51, [6, 30, 54]],
  [12, 22, 6, 36, 2, 37, [6, 32, 58]],
];

function bchFormatBits(data5) {
  let d = data5 << 10;
  for (let i = 4; i >= 0; i--) {
    if ((d >>> (i + 10)) & 1) d ^= 0x537 << i;
  }
  return ((data5 << 10) | d) ^ 0x5412;
}

function bchVersionBits(ver) {
  let d = ver << 12;
  for (let i = 5; i >= 0; i--) {
    if ((d >>> (i + 12)) & 1) d ^= 0x1f25 << i;
  }
  return (ver << 12) | d;
}

function selectQrSpec(byteLen) {
  for (let v = 1; v < QR_M_SPECS.length; v++) {
    const [, , g1c, g1d, g2c, g2d] = QR_M_SPECS[v];
    const totalDataBits = (g1c * g1d + g2c * g2d) * 8;
    const headerBits = 4 + (v >= 10 ? 16 : 8);
    if (headerBits + byteLen * 8 <= totalDataBits) {
      return QR_M_SPECS[v];
    }
  }
  throw new Error('Pairing payload too large for QR Version 12.');
}

function buildQrCodewords(bytes, spec) {
  const [ver, ecPerBlock, g1c, g1d, g2c, g2d] = spec;
  const totalDataBytes = g1c * g1d + g2c * g2d;
  const bits = [];
  const pushBits = (val, len) => {
    for (let i = len - 1; i >= 0; i--) bits.push((val >>> i) & 1);
  };
  pushBits(0b0100, 4); // Byte mode
  pushBits(bytes.length, ver >= 10 ? 16 : 8);
  for (const b of bytes) pushBits(b, 8);
  const terminator = Math.min(4, totalDataBytes * 8 - bits.length);
  for (let i = 0; i < terminator; i++) bits.push(0);
  while (bits.length % 8 !== 0) bits.push(0);
  const data = new Uint8Array(totalDataBytes);
  for (let i = 0; i < bits.length; i += 8) {
    let byte = 0;
    for (let j = 0; j < 8; j++) byte = (byte << 1) | bits[i + j];
    data[i >>> 3] = byte;
  }
  const padBytes = [0xec, 0x11];
  for (let i = bits.length >>> 3, p = 0; i < totalDataBytes; i++, p++) {
    data[i] = padBytes[p & 1];
  }

  const blocks = [];
  const eccBlocks = [];
  let offset = 0;
  for (let i = 0; i < g1c; i++) {
    const blk = data.slice(offset, offset + g1d);
    blocks.push(blk);
    eccBlocks.push(rsComputeEcc(blk, ecPerBlock));
    offset += g1d;
  }
  for (let i = 0; i < g2c; i++) {
    const blk = data.slice(offset, offset + g2d);
    blocks.push(blk);
    eccBlocks.push(rsComputeEcc(blk, ecPerBlock));
    offset += g2d;
  }

  const out = [];
  const maxDataLen = Math.max(g1d, g2d);
  for (let i = 0; i < maxDataLen; i++) {
    for (const blk of blocks) {
      if (i < blk.length) out.push(blk[i]);
    }
  }
  for (let i = 0; i < ecPerBlock; i++) {
    for (const ec of eccBlocks) out.push(ec[i]);
  }
  return new Uint8Array(out);
}

function penaltyScore(grid) {
  const n = grid.length;
  let score = 0;
  for (let y = 0; y < n; y++) {
    let runColor = grid[y][0];
    let runLen = 1;
    let colColor = grid[0][y];
    let colLen = 1;
    for (let x = 1; x < n; x++) {
      if (grid[y][x] === runColor) {
        runLen++;
      } else {
        if (runLen >= 5) score += 3 + (runLen - 5);
        runColor = grid[y][x];
        runLen = 1;
      }
      if (grid[x][y] === colColor) {
        colLen++;
      } else {
        if (colLen >= 5) score += 3 + (colLen - 5);
        colColor = grid[x][y];
        colLen = 1;
      }
    }
    if (runLen >= 5) score += 3 + (runLen - 5);
    if (colLen >= 5) score += 3 + (colLen - 5);
  }
  for (let y = 0; y < n - 1; y++) {
    for (let x = 0; x < n - 1; x++) {
      const c = grid[y][x];
      if (c === grid[y][x + 1] && c === grid[y + 1][x] && c === grid[y + 1][x + 1]) score += 3;
    }
  }
  const patA = [1, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0];
  const patB = [0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1];
  for (let y = 0; y < n; y++) {
    for (let x = 0; x <= n - 11; x++) {
      let ma = true, mb = true, ca = true, cb = true;
      for (let k = 0; k < 11; k++) {
        if (grid[y][x + k] !== patA[k]) ma = false;
        if (grid[y][x + k] !== patB[k]) mb = false;
        if (grid[x + k][y] !== patA[k]) ca = false;
        if (grid[x + k][y] !== patB[k]) cb = false;
      }
      if (ma || mb) score += 40;
      if (ca || cb) score += 40;
    }
  }
  let dark = 0;
  for (let y = 0; y < n; y++) for (let x = 0; x < n; x++) dark += grid[y][x];
  const pct = (dark * 100) / (n * n);
  const k5 = Math.floor(Math.abs(pct - 50) / 5);
  return score + k5 * 10;
}

export function encodeQrMatrix(text) {
  const bytes = new TextEncoder().encode(String(text));
  const spec = selectQrSpec(bytes.length);
  const ver = spec[0];
  const align = spec[6];
  const size = 17 + ver * 4;
  const codewords = buildQrCodewords(bytes, spec);

  const modules = Array.from({ length: size }, () => new Uint8Array(size));
  const isFunc = Array.from({ length: size }, () => new Uint8Array(size));

  const setFunc = (x, y, dark) => {
    modules[y][x] = dark ? 1 : 0;
    isFunc[y][x] = 1;
  };

  const drawFinder = (cx, cy) => {
    for (let dy = -4; dy <= 4; dy++) {
      for (let dx = -4; dx <= 4; dx++) {
        const x = cx + dx;
        const y = cy + dy;
        if (x < 0 || x >= size || y < 0 || y >= size) continue;
        const dist = Math.max(Math.abs(dx), Math.abs(dy));
        setFunc(x, y, dist !== 2 && dist !== 4);
      }
    }
  };
  drawFinder(3, 3);
  drawFinder(size - 4, 3);
  drawFinder(3, size - 4);

  for (let i = 8; i < size - 8; i++) {
    setFunc(i, 6, i % 2 === 0);
    setFunc(6, i, i % 2 === 0);
  }
  setFunc(8, size - 8, true);

  for (let i = 0; i < align.length; i++) {
    for (let j = 0; j < align.length; j++) {
      if ((i === 0 && j === 0) || (i === 0 && j === align.length - 1) || (i === align.length - 1 && j === 0)) continue;
      const cx = align[i];
      const cy = align[j];
      for (let dy = -2; dy <= 2; dy++) {
        for (let dx = -2; dx <= 2; dx++) {
          const dist = Math.max(Math.abs(dx), Math.abs(dy));
          setFunc(cx + dx, cy + dy, dist !== 1);
        }
      }
    }
  }

  for (let i = 0; i < 9; i++) {
    if (i !== 6) {
      isFunc[8][i] = 1;
      isFunc[i][8] = 1;
    }
  }
  for (let i = 0; i < 8; i++) {
    isFunc[8][size - 1 - i] = 1;
    if (i < 7) isFunc[size - 1 - i][8] = 1;
  }

  if (ver >= 7) {
    const vbits = bchVersionBits(ver);
    for (let i = 0; i < 18; i++) {
      const bit = Boolean((vbits >>> i) & 1);
      const a = Math.floor(i / 3);
      const b = i % 3;
      setFunc(size - 11 + b, a, bit);
      setFunc(a, size - 11 + b, bit);
    }
  }

  // Place data bits in zigzag
  let bitIdx = 0;
  const totalBits = codewords.length * 8;
  for (let right = size - 1; right >= 1; right -= 2) {
    if (right === 6) right = 5;
    for (let vert = 0; vert < size; vert++) {
      const upward = ((right + 1) & 2) === 0;
      const y = upward ? size - 1 - vert : vert;
      for (let dx = 0; dx < 2; dx++) {
        const x = right - dx;
        if (!isFunc[y][x]) {
          let dark = false;
          if (bitIdx < totalBits) {
            dark = Boolean((codewords[bitIdx >>> 3] >>> (7 - (bitIdx & 7))) & 1);
          }
          modules[y][x] = dark ? 1 : 0;
          bitIdx++;
        }
      }
    }
  }

  const maskFns = [
    (x, y) => (x + y) % 2 === 0,
    (x, y) => y % 2 === 0,
    (x, y) => x % 3 === 0,
    (x, y) => (x + y) % 3 === 0,
    (x, y) => (Math.floor(y / 2) + Math.floor(x / 3)) % 2 === 0,
    (x, y) => ((x * y) % 2) + ((x * y) % 3) === 0,
    (x, y) => (((x * y) % 2) + ((x * y) % 3)) % 2 === 0,
    (x, y) => (((x + y) % 2) + ((x * y) % 3)) % 2 === 0,
  ];

  let bestMask = 0;
  let bestScore = Infinity;
  let bestGrid = null;

  for (let m = 0; m < 8; m++) {
    const grid = modules.map((row) => new Uint8Array(row));
    const fn = maskFns[m];
    for (let y = 0; y < size; y++) {
      for (let x = 0; x < size; x++) {
        if (!isFunc[y][x] && fn(x, y)) grid[y][x] ^= 1;
      }
    }
    const fbits = bchFormatBits((0b00 << 3) | m); // ECC M = 00
    for (let i = 0; i < 15; i++) {
      const bit = (fbits >>> i) & 1;
      // Horizontal format strip (row 8)
      if (i <= 7) grid[8][size - 1 - i] = bit;
      if (i === 7) grid[8][8] = bit;
      else if (i === 8) grid[8][7] = bit;
      else if (i >= 9) grid[8][14 - i] = bit;

      // Vertical format strip (col 8)
      if (i <= 5) grid[i][8] = bit;
      else if (i === 6) grid[7][8] = bit;
      else if (i === 7) grid[8][8] = bit;
      else grid[size - 1 - (14 - i)][8] = bit;
    }
    const score = penaltyScore(grid);
    if (score < bestScore) {
      bestScore = score;
      bestMask = m;
      bestGrid = grid;
    }
  }

  return bestGrid;
}

export function renderQrSvg(text, options = {}) {
  const grid = encodeQrMatrix(text);
  const n = grid.length;
  const quiet = options.quietZone ?? 4;
  const total = n + quiet * 2;
  const px = options.size ?? 220;
  const paths = [];
  for (let y = 0; y < n; y++) {
    for (let x = 0; x < n; x++) {
      if (grid[y][x]) paths.push(`M${x + quiet},${y + quiet}h1v1h-1z`);
    }
  }
  return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${total} ${total}" width="${px}" height="${px}" role="img" aria-label="Zero-TOFU Pairing QR Code" shape-rendering="crispEdges"><rect width="${total}" height="${total}" fill="#ffffff"/><path d="${paths.join('')}" fill="#101b29"/></svg>`;
}
