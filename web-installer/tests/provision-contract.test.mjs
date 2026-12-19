// The provisioning contract between the web wizard and the firmware.
//
// Each case is a set of wizard form inputs. This test runs them through the real
// buildProvisionPayload and requires the result to equal tests/contract/provision-contract.json.
// The firmware host tests (tests/host_console_tests, test_provision_contract) feed every payload
// in that file to ConfigStore::provision and check the config the board would keep.
//
// Before this existed each side tested against its own idea of the other: the wizard sent
// wifi_ssid, mesh_key, smarthands_pin and admin_password:"", the firmware read ap_ssid,
// mesh_key_hex, smarthands_password and rejected the empty password, and both test suites
// passed. On hardware only USB+BLE with the Go-Bag tier could provision.
//
// Changed the wizard on purpose? Regenerate, then run the host tests:
//   WLC_UPDATE_CONTRACT=1 node --test tests/provision-contract.test.mjs
//   tests/host_console_tests/run_tests.sh
import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { buildProvisionPayload } from '../scripts/wlc-s3-provision.mjs';

const FIXTURE = fileURLToPath(new URL('../../tests/contract/provision-contract.json', import.meta.url));

// A well-formed ssh-ed25519 key with a fixed point, so the fixture is stable.
function fixedPublicKey() {
  const type = Buffer.from('ssh-ed25519');
  const blob = Buffer.alloc(4 + type.length + 4 + 32);
  blob.writeUInt32BE(type.length, 0);
  type.copy(blob, 4);
  blob.writeUInt32BE(32, 4 + type.length);
  for (let i = 0; i < 32; i++) blob[8 + type.length + i] = i + 1;
  return `ssh-ed25519 ${blob.toString('base64')} contract@wlc`;
}

const KEY = fixedPublicKey();
const MESH_KEY = 'a1'.repeat(32);
const base = { usb_role: 'otg_host_vcp', authorized_keys: [KEY], default_baud: 9600 };

// `expect` is what the firmware's redacted config (DeviceConfig::to_json(true)) must show.
const CASES = [
  {
    name: 'usb_ble high-security, with Go-Bag fields left filled in',
    input: { ...base, hostname: 'wlc-con-01', deployment_mode: 'usb_ble', security_tier: 'high_permanent',
      admin_password: '', smarthands_pin: '', web_console_enabled: true },
    expect: { deployment_mode: 'usb_ble', security_tier: 'high_permanent', admin_password_set: false,
      smarthands_enabled: false, web_console_enabled: false },
  },
  {
    name: 'usb_ble Go-Bag, form defaults (no password, no PIN)',
    input: { ...base, hostname: 'wlc-con-01', deployment_mode: 'usb_ble', security_tier: 'gobag_rescue',
      admin_password: '', smarthands_pin: '', web_console_enabled: true },
    expect: { security_tier: 'gobag_rescue', admin_password_set: false, smarthands_enabled: false,
      web_console_enabled: true },
  },
  {
    name: 'usb_ble Go-Bag with admin password and Smart-Hands PIN',
    input: { ...base, hostname: 'wlc-con-02', deployment_mode: 'usb_ble', security_tier: 'gobag_rescue',
      admin_password: 'rescue-pass-1', smarthands_pin: '482915', web_console_enabled: false },
    expect: { admin_password_set: true, smarthands_enabled: true, smarthands_password_set: true,
      web_console_enabled: false },
  },
  {
    name: 'hotspot Go-Bag',
    input: { ...base, hostname: 'wlc-bag-01', deployment_mode: 'hotspot', security_tier: 'gobag_rescue',
      admin_password: '', smarthands_pin: '', web_console_enabled: true,
      wifi_ssid: 'WLC-Rescue-AP', wifi_password: 'twelve-chars-ok' },
    expect: { deployment_mode: 'hotspot', ap_ssid: 'WLC-Rescue-AP', ap_psk_set: true },
  },
  {
    name: 'lan_oob WPA2-PSK, high-security, 115200 baud',
    input: { ...base, hostname: 'wlc-oob-01', deployment_mode: 'lan_oob', security_tier: 'high_permanent',
      usb_role: 'device_composite', default_baud: 115200,
      admin_password: 'ignored-in-strict', smarthands_pin: '999999', web_console_enabled: true,
      wifi_ssid: 'MGMT-WLAN', wifi_password: 'super-secret-password' },
    expect: { deployment_mode: 'lan_oob', usb_role: 'device_composite', sta_ssid: 'MGMT-WLAN',
      sta_psk_set: true, eap_method: 'none', admin_password_set: false,
      ports: { '/dev/ttyS1': { baud: 115200 }, '/dev/ttyS2': { baud: 115200 } } },
  },
  {
    name: 'lan_oob 802.1X PEAP',
    input: { ...base, hostname: 'wlc-oob-02', deployment_mode: 'lan_oob', security_tier: 'high_permanent',
      wifi_ssid: 'CORP-8021X', wifi_password: '', eap_identity: 'svc-oob-console', eap_password: 'eap-secret' },
    expect: { sta_ssid: 'CORP-8021X', sta_psk_set: false, eap_method: 'peap',
      eap_identity: 'svc-oob-console', eap_username: 'svc-oob-console' },
  },
  {
    name: 'mesh node 1 (gateway)',
    input: { ...base, hostname: 'wlc-con-01', deployment_mode: 'mesh', security_tier: 'gobag_rescue',
      admin_password: '', smarthands_pin: '', web_console_enabled: true,
      mesh_id: 'wlc-rack-mesh', mesh_key: MESH_KEY, mesh_role: 'gateway' },
    expect: { deployment_mode: 'mesh', mesh_role: 'gateway', mesh_key_set: true },
  },
  {
    name: 'mesh node 2',
    input: { ...base, hostname: 'wlc-con-02', deployment_mode: 'mesh', security_tier: 'high_permanent',
      mesh_id: 'wlc-rack-mesh', mesh_key: MESH_KEY, mesh_role: 'node' },
    expect: { deployment_mode: 'mesh', mesh_role: 'node', mesh_key_set: true },
  },
];

function generate() {
  return {
    note: 'Generated by web-installer/tests/provision-contract.test.mjs. Do not edit by hand.',
    cases: CASES.map((c) => ({ name: c.name, payload: buildProvisionPayload(c.input), expect: c.expect })),
  };
}

test('wizard payloads match the contract the firmware host tests run', () => {
  const generated = generate();
  if (process.env.WLC_UPDATE_CONTRACT === '1') {
    writeFileSync(FIXTURE, `${JSON.stringify(generated, null, 2)}\n`);
  }
  const committed = JSON.parse(readFileSync(FIXTURE, 'utf8'));
  assert.deepEqual(committed, generated,
    'buildProvisionPayload output changed: regenerate the contract and run the firmware host tests');
});

test('every payload names only fields the firmware reads', () => {
  // DeviceConfig::apply_patch (firmware/wlc_admin_console/wlc_config.cpp) ignores unknown keys,
  // which is how a misnamed field passes silently. `cmd` is read by the RPC dispatcher.
  const known = new Set(['cmd', 'hostname', 'deployment_mode', 'usb_role', 'security_tier',
    'authorized_keys', 'admin_password', 'smarthands_password', 'smarthands_enabled',
    'web_console_enabled', 'ap_ssid', 'ap_psk', 'ap_wpa3', 'sta_ssid', 'sta_psk', 'eap_method',
    'eap_identity', 'eap_username', 'eap_password', 'mesh_role', 'mesh_channel', 'mesh_key_hex',
    'ports', 'default_port', 'stealth_led', 'ble_long_range', 'uart1_hw_flow', 'web_port', 'ssh_port']);
  const src = readFileSync(fileURLToPath(new URL('../../firmware/wlc_admin_console/wlc_config.cpp', import.meta.url)), 'utf8');
  for (const field of known) {
    if (field === 'cmd') continue;
    assert.ok(src.includes(`patch.get("${field}")`), `firmware no longer reads ${field}`);
  }
  for (const c of generate().cases) {
    for (const field of Object.keys(c.payload)) {
      assert.ok(known.has(field), `${c.name}: firmware does not read "${field}"`);
    }
    for (const [field, value] of Object.entries(c.payload)) {
      assert.notEqual(value, '', `${c.name}: empty "${field}" is a value to the firmware, not "unset"`);
    }
  }
});
