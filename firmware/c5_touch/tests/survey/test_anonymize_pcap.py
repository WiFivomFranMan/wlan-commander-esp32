#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""anonymize_pcap.py must leave no address or name behind, wherever a frame carries it.

Every value here is made up. Each test fails when the script misses that place.
"""
import contextlib
import io
import os
import struct
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import anonymize_pcap as anon  # noqa: E402


def mac(last):
    return bytes([0x0A, 0x11, 0x22, 0x33, 0x44, last])


AP, CLIENT, NEIGHBOR, MLD, LINK, OLD_AP, HIDDEN = (mac(n) for n in range(1, 8))


def ie(eid, body):
    return bytes([eid, len(body)]) + body


def vendor(kind, body):
    return ie(221, bytes.fromhex(kind) + body)


def frame(subtype, fixed, elements, addr=AP):
    head = struct.pack("<HH", subtype << 4, 0) + b"\xff" * 6 + addr + addr + b"\0\0"
    return head + fixed + elements


def capture(frames):
    out = struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 127)
    for body in frames:
        radiotap = struct.pack("<BBHIB", 0, 0, 9, 0x2, 0x10)  # flags: FCS at end
        record = radiotap + body + struct.pack("<I", zlib.crc32(body))
        out += struct.pack("<IIII", 0, 0, len(record), len(record)) + record
    return out


def run(data):
    for table in (anon.macs, anon.ssids, anon.short_ssids, anon.ap_names):
        table.clear()
    anon.taken.update(mac=0, ssid=0, ap=0)
    with tempfile.TemporaryDirectory() as d:
        src, dst = os.path.join(d, "in.pcap"), os.path.join(d, "out.pcap")
        with open(src, "wb") as f:
            f.write(data)
        with contextlib.redirect_stdout(io.StringIO()):
            anon.main(src, dst)
        with open(dst, "rb") as f:
            return f.read()


class Anonymize(unittest.TestCase):
    def check(self, frames, *secrets):
        before = capture(frames)
        for secret in secrets:
            self.assertIn(secret, before)
        after = run(before)
        for secret in secrets:
            self.assertNotIn(secret, after)
        self.assertEqual(len(after), len(before), "lengths must not change")
        self.assertEqual(run(after), after, "a second run must change nothing")
        pos = 24
        while pos < len(after):
            length = struct.unpack_from("<I", after, pos + 8)[0]
            body = after[pos + 16 + 9:pos + 16 + length]
            self.assertEqual(zlib.crc32(body[:-4]), struct.unpack("<I", body[-4:])[0])
            pos += 16 + length
        return after

    def beacon(self, elements):
        return frame(8, bytes(12), ie(0, b"MadeUpNet") + elements)

    def test_header_and_name(self):
        after = self.check([self.beacon(b"")], AP, b"MadeUpNet")
        self.assertIn(b"ssid001__", after)

    def test_reduced_neighbor_report(self):
        short = struct.pack("<I", zlib.crc32(b"NeighborNet"))
        report = ie(201, struct.pack("<BBBB", 0, 12, 131, 37) + b"\0" + NEIGHBOR + short + b"\x02")
        self.check([self.beacon(report)], NEIGHBOR, short)

    def test_short_ssid_without_address(self):
        short = struct.pack("<I", zlib.crc32(b"NeighborNet"))
        report = ie(201, struct.pack("<BBBB", 0, 5, 131, 37) + b"\0" + short)
        self.check([self.beacon(report)], short)

    def test_multi_link_address(self):
        basic = ie(255, b"\x6b" + struct.pack("<HB", 0, 7) + MLD)
        self.check([self.beacon(basic)], MLD)

    def test_multi_link_station_profile(self):
        profile = ie(0, struct.pack("<HB", 0x0021, 7) + LINK)
        basic = ie(255, b"\x6b" + struct.pack("<HB", 0, 7) + MLD + profile)
        self.check([frame(1, bytes(6), basic)], MLD, LINK)

    def test_current_ap_of_a_reassociation(self):
        fixed = bytes(4) + OLD_AP
        self.check([frame(2, fixed, ie(0, b"MadeUpNet"), CLIENT)], OLD_AP)

    def test_access_point_name(self):
        name = b"site9-ap-12".ljust(16, b"\0")
        self.check([self.beacon(ie(133, bytes(10) + name + bytes(4)))], b"site9-ap-12")

    def test_wps_identifiers(self):
        uuid = bytes(range(0x40, 0x50))
        attributes = b"".join(struct.pack(">HH", at, len(v)) + v for at, v in
                              ((0x1047, uuid), (0x1011, b"Den TV"), (0x1042, b"SN12345678")))
        self.check([self.beacon(vendor("0050f204", attributes))], uuid, b"Den TV", b"SN12345678")

    def test_wifi_direct_name_and_address(self):
        name = struct.pack(">HH", 0x1011, 6) + b"Den TV"
        info = HIDDEN + bytes(2) + bytes(8) + b"\0" + name
        attribute = struct.pack("<BH", 13, len(info)) + info
        self.check([self.beacon(vendor("506f9a09", attribute))], HIDDEN, b"Den TV")

    def test_wifi_display_address(self):
        element = struct.pack(">BH", 1, 6) + HIDDEN
        self.check([self.beacon(vendor("506f9a0a", element))], HIDDEN)

    def test_unknown_vendor_payload(self):
        self.check([self.beacon(vendor("00180a07", HIDDEN + b"site9"))], HIDDEN, b"site9")

    def test_known_vendor_payload_is_kept(self):
        wpa = vendor("0050f201", b"\x01\x00\x00\x50\xf2\x02")
        self.assertIn(wpa, self.check([self.beacon(wpa)], AP))


if __name__ == "__main__":
    unittest.main()
