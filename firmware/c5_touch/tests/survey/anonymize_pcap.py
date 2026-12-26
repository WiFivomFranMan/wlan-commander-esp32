#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Anonymize a classic radiotap pcap for use as a test fixture.

BSSIDs, SSIDs and device names locate real places and people, so fixtures taken from field
captures go through this first. Addresses also travel inside elements, so this rewrites:

  * every unicast MAC in the 802.11 header, mapped to 00:00:5e:xx:xx:xx (keeping the I/G and
    U/L bits), and the current AP address of a reassociation request
  * BSSIDs and Short SSIDs in the Reduced Neighbor Report (a Short SSID is the CRC-32 of a
    network name, so a guess at the name confirms it)
  * the MLD address and the per-link station addresses of Multi-Link elements
  * Neighbor Report BSSIDs and the Interworking HESSID
  * SSIDs, including those in Multiple-BSSID profiles
  * the Cisco access point name element
  * WPS names, models, serial number, UUIDs and MAC address; Wi-Fi Direct names and addresses
  * the payload of every vendor element this script cannot read, which may hold any of these

Every replacement has the length of what it replaces. The same addresses are then replaced
wherever else they occur, and the file is not written if one of them is still there. The FCS is
recomputed when it was valid on input, so frames that arrived corrupt stay corrupt. Running it
on its own output changes nothing.

Not covered: elements split over Fragment elements, elements inside action frames and SAE
authentication, and names inside ANQP answers (venue names, domains). Look at those yourself.

--mark-fcs sets the radiotap "FCS at end" flag on frames whose trailing four octets are a
valid FCS the capturing driver forgot to declare (seen on a Cisco 6 GHz capture: tshark and the
survey would otherwise both parse the FCS as a bogus trailing element).

Usage: anonymize_pcap.py [--mark-fcs] in.pcap out.pcap   (convert pcapng first: editcap -F pcap)
"""
import re
import struct
import sys
import zlib

macs = {}
ssids = {}
short_ssids = {}
taken = {"mac": 0, "ssid": 0, "ap": 0}
ap_names = {}

# Vendor elements (OUI + type) that are understood and name nobody. WPS, Wi-Fi Direct and Wi-Fi Display
# are read field by field below; every other vendor payload is zeroed.
KNOWN_VENDOR = {
    "0050f201",  # WPA
    "0050f202",  # WMM
    "0050f208",  # Microsoft capability bits
    "0050f211",  # Microsoft network cost
    "00101802",  # Broadcom capabilities
    "00904c04",  # Broadcom HT capabilities
    "00139201",  # Ruckus capability bits
    "00409603",  # Cisco CCX version
    "0040960b",  # Cisco CCX
    "00409614",  # Cisco CCX
    "0040962c",  # Cisco CCX
    "506f9a10",  # Hotspot 2.0 indication
    "506f9a16",  # Multi Band Operation
}
PLACEHOLDER_SSID = re.compile(rb"s|ss|ssi|ssid[0-9]{0,3}_*")
NEIGHBOR = [zlib.crc32(b"neighbor%d" % n) for n in range(1, 1000)]


def synthetic(m):
    return m[1:3] == b"\x00\x5e" and not m[0] & 0xFC


def anon_mac(m, damaged=False):
    """Addresses of groups name nobody; in a damaged frame a "group" address may be anything."""
    if len(m) < 6 or m in (b"\x00" * 6, b"\xff" * 6) or synthetic(m) or (m[0] & 1 and not damaged):
        return m
    if m not in macs:
        n = taken["mac"] = taken["mac"] + 1
        macs[m] = bytes([m[0] & 0x02, 0x00, 0x5E, (n >> 16) & 0xFF, (n >> 8) & 0xFF, n & 0xFF])
    return macs[m]


def anon_ssid(s):
    if not s or all(b == 0 for b in s) or PLACEHOLDER_SSID.fullmatch(s):
        return s
    if s not in ssids:
        n = taken["ssid"] = taken["ssid"] + 1
        ssids[s] = ("ssid%03d" % n).ljust(len(s), "_")[: len(s)].encode()
    return ssids[s]


def anon_short_ssid(h):
    value = struct.unpack("<I", h)[0]
    if value == 0 or value in NEIGHBOR:
        return h
    if value not in short_ssids:
        short_ssids[value] = NEIGHBOR[len(short_ssids)]
    return struct.pack("<I", short_ssids[value])


def put_mac(buf, at, damaged=False):
    if at + 6 <= len(buf):
        buf[at:at + 6] = anon_mac(bytes(buf[at:at + 6]), damaged)


def blank(buf, at, n, fill=b"x"):
    buf[at:at + n] = fill * n


def walk_ies(buf, start, end, fn):
    pos = start
    while pos + 2 <= end:
        eid, ln = buf[pos], buf[pos + 1]
        if pos + 2 + ln > end:
            return
        fn(buf, eid, pos + 2, ln)
        pos += 2 + ln


def scrub_rnr(buf, off, end):
    pos = off
    while pos + 4 <= end:
        count = ((buf[pos] >> 4) & 0x0F) + 1
        info_len = buf[pos + 1]
        pos += 4
        for _ in range(count):
            if pos + info_len > end:
                return
            at = pos + 1  # after the TBTT offset
            if info_len >= 7:
                put_mac(buf, at)
                at += 6
            if info_len in (5, 6) or info_len >= 11:
                buf[at:at + 4] = anon_short_ssid(bytes(buf[at:at + 4]))
            pos += info_len


def scrub_multi_link(buf, off, end):
    """Element ID extension 107. off points at the Multi-Link Control field."""
    if off + 3 > end:
        return
    control = buf[off] | buf[off + 1] << 8
    kind = control & 0x7
    common_len = buf[off + 2]
    if kind in (0, 3, 4) or (kind == 2 and control & 0x10):
        if common_len >= 7 and off + 9 <= end:
            put_mac(buf, off + 3)
    pos = off + 2 + common_len
    while kind == 0 and pos + 2 <= end:
        sid, sl = buf[pos], buf[pos + 1]
        if pos + 2 + sl > end:
            return
        # Per-STA Profile: STA Control (bit 5: address present), STA Info length, address.
        if sid == 0 and sl >= 9 and buf[pos + 2] & 0x20:
            put_mac(buf, pos + 5)
        pos += 2 + sl


def scrub_wps(buf, off, end):
    pos = off
    while pos + 4 <= end:
        at, al = struct.unpack(">HH", bytes(buf[pos:pos + 4]))
        v = pos + 4
        if v + al > end:
            return
        if at in (0x1011, 0x1023, 0x1024, 0x1042):  # device name, model, model no., serial
            blank(buf, v, al)
        elif at in (0x1047, 0x1048):  # UUIDs, often made from the MAC address
            blank(buf, v, al, b"\x00")
        elif at == 0x1020 and al == 6:
            put_mac(buf, v)
        elif at == 0x1045:
            buf[v:v + al] = anon_ssid(bytes(buf[v:v + al]))
        pos = v + al


def scrub_p2p(buf, off, end):
    pos = off
    while pos + 3 <= end:
        at, al = buf[pos], buf[pos + 1] | buf[pos + 2] << 8
        v = pos + 3
        if v + al > end:
            return
        if at in (3, 7, 9, 15) and al >= 6:  # device ID, group BSSID, interface, group ID
            put_mac(buf, v)
            if at == 15:
                blank(buf, v + 6, al - 6)
        elif at == 13 and al >= 17:  # device info: address, ..., secondary types, name
            put_mac(buf, v)
            name = v + 17 + 8 * buf[v + 16]
            if name + 4 <= v + al:
                blank(buf, name + 4, v + al - name - 4)
        elif at == 14:  # group info: addresses and names of the members
            blank(buf, v, al, b"\x00")
        pos = v + al


def scrub_wfd(buf, off, end):
    """Wi-Fi Display subelements keep their lengths: tshark rejects an element of bare zeroes."""
    pos = off
    while pos + 3 <= end:
        at, al = buf[pos], buf[pos + 1] << 8 | buf[pos + 2]
        v = pos + 3
        if v + al > end:
            return
        if at == 1 and al == 6:  # associated BSSID
            put_mac(buf, v)
        elif at != 0:  # 0 is the device information: capability bits, port, throughput
            blank(buf, v, al, b"\x00")
        pos = v + al


def scrub_ie(buf, eid, off, ln):
    end = off + ln
    if eid == 0 and ln:
        buf[off:end] = anon_ssid(bytes(buf[off:end]))
    elif eid == 71 and ln > 1:  # Multiple BSSID: subelement 0 holds a nontransmitted profile
        pos = off + 1
        while pos + 2 <= end:
            sid, sl = buf[pos], buf[pos + 1]
            if pos + 2 + sl > end:
                break
            if sid == 0:
                walk_ies(buf, pos + 2, pos + 2 + sl, scrub_ie)
            pos += 2 + sl
    elif eid == 107 and ln in (7, 9):
        put_mac(buf, end - 6)
    elif eid == 52 and ln >= 6:
        put_mac(buf, off)
    elif eid == 133 and ln >= 26:  # Cisco: access point name, 16 octets at offset 10
        name = bytes(buf[off + 10:off + 26]).rstrip(b"\x00")
        if name and not re.fullmatch(rb"ap-[0-9]+", name):
            if name not in ap_names:
                taken["ap"] += 1
                ap_names[name] = (b"ap-%d" % taken["ap"]).ljust(16, b"\x00")
            buf[off + 10:off + 26] = ap_names[name]
    elif eid == 201:
        scrub_rnr(buf, off, end)
    elif eid == 255 and ln >= 1 and buf[off] == 107:
        scrub_multi_link(buf, off + 1, end)
    elif eid == 221 and ln >= 4:
        kind = bytes(buf[off:off + 4]).hex()
        if kind == "0050f204":
            scrub_wps(buf, off + 4, end)
        elif kind == "506f9a09":
            scrub_p2p(buf, off + 4, end)
        elif kind == "506f9a0a":
            scrub_wfd(buf, off + 4, end)
        elif kind not in KNOWN_VENDOR:
            blank(buf, off + 4, ln - 4, b"\x00")


def anonymize(frame, damaged=False):
    buf = bytearray(frame)
    if len(buf) < 10:
        return bytes(buf)
    fc = buf[0] | buf[1] << 8
    ftype, sub = (fc >> 2) & 3, (fc >> 4) & 15
    nmac = 1
    if ftype in (0, 2) and len(buf) >= 24:
        nmac = 4 if ftype == 2 and (fc & 0x0300) == 0x0300 and len(buf) >= 30 else 3
    elif ftype == 1 and len(buf) >= 16 and sub not in (12, 13):  # not CTS / ACK
        nmac = 2
    for o in [4, 10, 16, 24][:nmac]:
        put_mac(buf, o, damaged)
    if ftype == 0 and len(buf) >= 24:
        hdr = 28 if fc & 0x8000 else 24
        if sub == 2:
            put_mac(buf, hdr + 4)  # current AP address
        # Octets before the first element, by subtype. Of authentication frames only Open
        # System ones are read: the others carry fields of variable length first.
        fixed = {8: 12, 5: 12, 4: 0, 0: 4, 1: 6, 2: 10, 3: 6}.get(sub)
        if sub == 11 and bytes(buf[hdr:hdr + 2]) == b"\0\0":
            fixed = 6
        if fixed is not None:
            walk_ies(buf, hdr + fixed, len(buf), scrub_ie)
    # Any address already mapped that is repeated elsewhere (vendor elements, ANQP payloads).
    out = bytes(buf)
    for real, fake in macs.items():
        if real in out:
            out = out.replace(real, fake)
    return out


def radiotap_flags_offset(rt):
    present = struct.unpack("<I", rt[4:8])[0]
    off = 8
    word = present
    while word & 0x80000000:
        word = struct.unpack("<I", rt[off:off + 4])[0]
        off += 4
    if not present & 0x2:
        return None
    if present & 0x1:
        off = (off + 7) & ~7
        off += 8
    return off


def reserve(data):
    """Number new replacements after those the file already holds."""
    for m in re.finditer(rb"[\x00\x02]\x00\x5e(...)", data, re.S):
        n = int.from_bytes(m.group(1), "big")
        if n < 0x10000:
            taken["mac"] = max(taken["mac"], n)
    for m in re.finditer(rb"ssid([0-9]{3})", data):
        taken["ssid"] = max(taken["ssid"], int(m.group(1)))


def rewrite(data, mark_fcs):
    out = bytearray(data[:24])
    pos = 24
    while pos + 16 <= len(data):
        ts, tf, incl, orig = struct.unpack("<IIII", data[pos:pos + 16])
        rec = data[pos + 16:pos + 16 + incl]
        pos += 16 + incl
        rt_len = struct.unpack("<H", rec[2:4])[0]
        rt, mpdu = bytearray(rec[:rt_len]), rec[rt_len:]
        fcs_ok = len(mpdu) > 4 and zlib.crc32(mpdu[:-4]) == struct.unpack("<I", mpdu[-4:])[0]
        flags_at = radiotap_flags_offset(rt)
        if mark_fcs and fcs_ok and flags_at is not None:
            rt[flags_at] |= 0x10
        if fcs_ok:
            body = anonymize(mpdu[:-4])
            mpdu = body + struct.pack("<I", zlib.crc32(body))
        else:
            declared = flags_at is not None and rt[flags_at] & 0x10
            mpdu = anonymize(mpdu, damaged=bool(declared))
        rec = bytes(rt) + mpdu
        out += struct.pack("<IIII", ts, tf, len(rec), len(rec)) + rec
    return bytes(out)


def main(src, dst, mark_fcs=False):
    data = open(src, "rb").read()
    magic = data[:4]
    if magic not in (b"\xd4\xc3\xb2\xa1", b"\x4d\x3c\xb2\xa1"):
        sys.exit("expected a little-endian classic pcap; run editcap -F pcap first")
    linktype = struct.unpack("<I", data[20:24])[0]
    if linktype != 127:
        sys.exit("expected radiotap (linktype 127)")
    reserve(data)
    rewrite(data, mark_fcs)  # first pass learns every address, the second replaces it everywhere
    out = rewrite(data, mark_fcs)
    left = sum(1 for real in macs if real in out)
    if left:
        sys.exit("not written: %d real addresses remain" % left)
    open(dst, "wb").write(out)
    print("%s: %d MACs, %d SSIDs, %d short SSIDs, %d AP names anonymized"
          % (dst, len(macs), len(ssids), len(short_ssids), len(ap_names)))


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if a != "--mark-fcs"]
    main(args[0], args[1], "--mark-fcs" in sys.argv)
