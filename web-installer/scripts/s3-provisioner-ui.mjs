import {
  buildCompactPairingPayload,
  buildProvisionPayload,
  createConsoleBundle,
  encodeQrMatrix,
  generateEd25519Keypair,
  generateMeshKey,
  nextMeshHostname,
  provisionOverSerial,
} from './wlc-s3-provision.mjs';

function downloadTextFile(filename, content, mimeType = 'application/json') {
  const blob = new Blob([content], { type: mimeType });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = filename;
  a.rel = 'noopener';
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

function renderQrInto(container, text, size = 220) {
  const grid = encodeQrMatrix(text);
  const n = grid.length;
  const quiet = 4;
  const total = n + quiet * 2;
  const ns = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS(ns, 'svg');
  svg.setAttribute('viewBox', `0 0 ${total} ${total}`);
  svg.setAttribute('width', String(size));
  svg.setAttribute('height', String(size));
  svg.setAttribute('role', 'img');
  svg.setAttribute('aria-label', 'Zero-TOFU Pairing QR Code');
  svg.setAttribute('shape-rendering', 'crispEdges');

  const bg = document.createElementNS(ns, 'rect');
  bg.setAttribute('width', String(total));
  bg.setAttribute('height', String(total));
  bg.setAttribute('fill', '#ffffff');
  svg.appendChild(bg);

  const paths = [];
  for (let y = 0; y < n; y++) {
    for (let x = 0; x < n; x++) {
      if (grid[y][x]) paths.push(`M${x + quiet},${y + quiet}h1v1h-1z`);
    }
  }
  const path = document.createElementNS(ns, 'path');
  path.setAttribute('d', paths.join(''));
  path.setAttribute('fill', '#101b29');
  svg.appendChild(path);

  container.replaceChildren(svg);
}

export function initS3Provisioner(root = document.querySelector('#wlc-s3-provisioner')) {
  if (!root) return null;

  const el = {
    form: root.querySelector('#s3-provision-form'),
    hostname: root.querySelector('#s3-hostname'),
    deploymentMode: root.querySelector('#s3-deployment-mode'),
    usbRole: root.querySelector('#s3-usb-role'),
    securityTier: root.querySelector('#s3-security-tier'),
    defaultBaud: root.querySelector('#s3-default-baud'),
    authorizedKey: root.querySelector('#s3-authorized-key'),
    genKeyBtn: root.querySelector('#s3-gen-key'),
    downloadPrivKeyBtn: root.querySelector('#s3-download-privkey'),
    keyFingerprint: root.querySelector('#s3-key-fingerprint'),
    gobagGroup: root.querySelector('#s3-gobag-fields'),
    adminPassword: root.querySelector('#s3-admin-password'),
    smartHandsPin: root.querySelector('#s3-smarthands-pin'),
    webConsoleEnabled: root.querySelector('#s3-web-console-enabled'),
    wifiGroup: root.querySelector('#s3-wifi-fields'),
    wifiSsid: root.querySelector('#s3-wifi-ssid'),
    wifiPassword: root.querySelector('#s3-wifi-password'),
    eapGroup: root.querySelector('#s3-eap-fields'),
    eapIdentity: root.querySelector('#s3-eap-identity'),
    eapPassword: root.querySelector('#s3-eap-password'),
    meshGroup: root.querySelector('#s3-mesh-fields'),
    meshId: root.querySelector('#s3-mesh-id'),
    meshKey: root.querySelector('#s3-mesh-key'),
    regenMeshKeyBtn: root.querySelector('#s3-regen-mesh-key'),
    meshStepStatus: root.querySelector('#s3-mesh-step'),
    provisionBtn: root.querySelector('#s3-provision-btn'),
    meshNextBtn: root.querySelector('#s3-mesh-next-btn'),
    status: root.querySelector('#s3-provision-status'),
    exportSection: root.querySelector('#s3-export-panel'),
    nodeList: root.querySelector('#s3-node-list'),
    downloadBundleBtn: root.querySelector('#s3-download-bundle'),
    copyPairingBtn: root.querySelector('#s3-copy-pairing'),
    pairingText: root.querySelector('#s3-pairing-text'),
    qrContainer: root.querySelector('#s3-qr-container'),
  };

  let generatedPrivateKey = '';
  let generatedKeyComment = 'wlc-console';
  let meshNodeIndex = 1;
  const provisionedNodes = [];

  const setStatus = (msg, isError = false) => {
    if (!el.status) return;
    el.status.textContent = msg;
    el.status.dataset.state = isError ? 'error' : 'ok';
  };

  const syncVisibility = () => {
    const mode = el.deploymentMode?.value || 'usb_ble';
    const tier = el.securityTier?.value || 'gobag_rescue';

    if (el.wifiGroup) {
      el.wifiGroup.hidden = mode === 'usb_ble';
    }
    if (el.eapGroup) {
      el.eapGroup.hidden = mode !== 'lan_oob';
    }
    if (el.meshGroup) {
      el.meshGroup.hidden = mode !== 'mesh';
    }
    if (mode === 'mesh' && el.meshKey && !el.meshKey.value.trim()) {
      el.meshKey.value = generateMeshKey();
    }
    if (mode === 'hotspot' && el.wifiSsid && !el.wifiSsid.value.trim()) {
      el.wifiSsid.value = 'WLC-Rescue-AP';
    }
    if (el.gobagGroup) {
      el.gobagGroup.hidden = tier === 'high_permanent';
    }
    if (el.meshStepStatus) {
      el.meshStepStatus.textContent = `Mesh Node ${Math.min(meshNodeIndex, 3)} of 3 (${el.hostname?.value || 'wlc-con-01'})`;
    }
    if (el.meshNextBtn) {
      el.meshNextBtn.hidden = mode !== 'mesh' || provisionedNodes.length === 0 || meshNodeIndex >= 3;
      if (!el.meshNextBtn.hidden) {
        const upcoming = nextMeshHostname(el.hostname?.value || 'wlc-con-01', meshNodeIndex);
        el.meshNextBtn.textContent = `Provision Next Node in Mesh (${el.hostname?.value} -> ${upcoming})`;
      }
    }
  };

  const renderExport = () => {
    if (!el.exportSection) return;
    if (provisionedNodes.length === 0) {
      el.exportSection.hidden = true;
      return;
    }
    el.exportSection.hidden = false;

    if (el.nodeList) {
      const items = provisionedNodes.map((node) => {
        const li = document.createElement('li');
        li.textContent = `${node.hostname} · serial ${node.serial} · ${node.deployment_mode} · ${node.ssh_fingerprint}`;
        return li;
      });
      el.nodeList.replaceChildren(...items);
    }

    const latest = provisionedNodes[provisionedNodes.length - 1];
    const compact = buildCompactPairingPayload(latest);
    if (el.pairingText) {
      el.pairingText.textContent = compact;
    }
    if (el.qrContainer) {
      renderQrInto(el.qrContainer, compact, 220);
    }
  };

  el.deploymentMode?.addEventListener('change', syncVisibility);
  el.securityTier?.addEventListener('change', syncVisibility);
  el.hostname?.addEventListener('input', syncVisibility);

  el.regenMeshKeyBtn?.addEventListener('click', () => {
    if (el.meshKey) el.meshKey.value = generateMeshKey();
    setStatus('Generated a new 256-bit hex mesh key.');
  });

  el.genKeyBtn?.addEventListener('click', async () => {
    try {
      const host = (el.hostname?.value || 'wlc-con-01').trim();
      const pair = await generateEd25519Keypair(`${host}@browser`);
      generatedPrivateKey = pair.privateKey;
      generatedKeyComment = host;
      if (el.authorizedKey) el.authorizedKey.value = pair.publicKey;
      if (el.keyFingerprint) {
        el.keyFingerprint.textContent = `Generated Ed25519 key in browser: ${pair.fingerprint}`;
      }
      if (el.downloadPrivKeyBtn) el.downloadPrivKeyBtn.hidden = false;
      setStatus('Browser Ed25519 keypair generated. Download your private key before provisioning.');
    } catch (err) {
      setStatus(`Ed25519 key generation failed: ${err.message}`, true);
    }
  });

  el.downloadPrivKeyBtn?.addEventListener('click', () => {
    if (!generatedPrivateKey) return;
    downloadTextFile(`${generatedKeyComment || 'wlc-console'}_id_ed25519`, generatedPrivateKey, 'application/x-pem-file');
  });

  el.provisionBtn?.addEventListener('click', async () => {
    let payload;
    try {
      payload = buildProvisionPayload({
        hostname: el.hostname?.value,
        deployment_mode: el.deploymentMode?.value,
        usb_role: el.usbRole?.value,
        security_tier: el.securityTier?.value,
        authorized_keys: [el.authorizedKey?.value || ''],
        admin_password: el.adminPassword?.value || '',
        smarthands_pin: el.smartHandsPin?.value || '',
        web_console_enabled: Boolean(el.webConsoleEnabled?.checked),
        wifi_ssid: el.wifiSsid?.value || '',
        wifi_password: el.wifiPassword?.value || '',
        eap_identity: el.eapIdentity?.value || '',
        eap_password: el.eapPassword?.value || '',
        mesh_id: el.meshId?.value || '',
        mesh_key: el.meshKey?.value || '',
        mesh_role: meshNodeIndex > 1 ? 'node' : 'gateway',
        default_baud: Number(el.defaultBaud?.value || 9600),
      });
    } catch (err) {
      setStatus(err.message, true);
      return;
    }

    if (!navigator.serial?.requestPort) {
      setStatus('WebSerial is not available in this browser. Use desktop Chrome or Edge over HTTPS.', true);
      return;
    }

    el.provisionBtn.disabled = true;
    try {
      setStatus('Select the flashed ESP32-S3 serial port...');
      const port = await navigator.serial.requestPort();
      setStatus(`Waiting for the board to answer, then provisioning ${payload.hostname}...`);
      // provisionOverSerial opens and always closes the port itself.
      const resp = await provisionOverSerial(port, payload);

      const nodeRecord = {
        serial: resp.serial,
        hostname: payload.hostname,
        deployment_mode: payload.deployment_mode,
        usb_role: payload.usb_role,
        security_tier: payload.security_tier,
        ssh_host_key: resp.ssh_host_key,
        ssh_fingerprint: resp.ssh_fingerprint,
        default_baud: payload.ports['/dev/ttyS1'].baud,
        ...(payload.deployment_mode === 'mesh'
          ? { mesh_id: String(el.meshId?.value || '').trim(), mesh_role: payload.mesh_role }
          : {}),
        provisioned_at: new Date().toISOString(),
      };
      const existingIdx = provisionedNodes.findIndex((n) => n.serial === nodeRecord.serial);
      if (existingIdx >= 0) provisionedNodes[existingIdx] = nodeRecord;
      else provisionedNodes.push(nodeRecord);

      setStatus(`Provisioned ${nodeRecord.hostname} (serial ${nodeRecord.serial}, ${nodeRecord.ssh_fingerprint}).`);
      renderExport();
      syncVisibility();
    } catch (err) {
      setStatus(`Provisioning failed: ${err.message}`, true);
    } finally {
      el.provisionBtn.disabled = false;
    }
  });

  el.meshNextBtn?.addEventListener('click', () => {
    if (meshNodeIndex >= 3) return;
    const current = el.hostname?.value || 'wlc-con-01';
    const next = nextMeshHostname(current, meshNodeIndex);
    meshNodeIndex += 1;
    if (el.hostname) el.hostname.value = next;
    syncVisibility();
    setStatus(`Ready for Mesh Node ${meshNodeIndex} (${next}). Flash the next board if needed, then click Connect WebSerial & Provision Node.`);
  });

  el.downloadBundleBtn?.addEventListener('click', () => {
    try {
      const bundle = createConsoleBundle(provisionedNodes);
      downloadTextFile('wlc-console.wlc-console.json', JSON.stringify(bundle, null, 2) + '\n');
    } catch (err) {
      setStatus(err.message, true);
    }
  });

  el.copyPairingBtn?.addEventListener('click', async () => {
    if (!el.pairingText?.textContent) return;
    try {
      await navigator.clipboard.writeText(el.pairingText.textContent);
      setStatus('Copied compact Zero-TOFU pairing payload to clipboard.');
    } catch (err) {
      setStatus(`Clipboard copy failed: ${err.message}`, true);
    }
  });

  syncVisibility();
  renderExport();
  return { getProvisionedNodes: () => [...provisionedNodes] };
}
