#!/usr/bin/env python3
"""Packs the web page of the console into firmware/wlc_admin_console/wlc_web_assets.h.

Run it after every change below firmware/wlc_admin_console/web. With --check it only says whether the
packed file still holds the present sources (the host tests do that)."""
import base64, gzip, hashlib, pathlib, re, sys

HERE = pathlib.Path(__file__).resolve().parent.parent / "firmware/wlc_admin_console"
FILES = [("kWebPage", "web/console.html"), ("kWebTerminal", "web/vendor/xterm.js"),
         ("kWebFit", "web/vendor/addon-fit.js"), ("kWebStyle", "web/vendor/xterm.css")]
OUT = HERE / "wlc_web_assets.h"


def policy(page: str) -> str:
    """Only the page's own scripts run, so a text from the equipment can never become one."""
    scripts = re.findall(r"<script>(.*?)</script>", page, re.S)
    hashes = " ".join("'sha256-%s'" % base64.b64encode(hashlib.sha256(s.encode()).digest()).decode() for s in scripts)
    return ("default-src 'none'; script-src 'self' %s; style-src 'self' 'unsafe-inline'; img-src data:; "
            "connect-src 'self'; form-action 'none'; base-uri 'none'; frame-ancestors 'none'" % hashes)


def sources() -> dict:
    return {name: (HERE / path).read_bytes() for name, path in FILES}


def digest(data: dict) -> str:
    h = hashlib.sha256()
    for name, _ in FILES:
        h.update(name.encode() + hashlib.sha256(data[name]).digest())
    return h.hexdigest()


def main() -> int:
    data = sources()
    stamp = "// sources: " + digest(data)
    if "--check" in sys.argv:
        if OUT.exists() and stamp in OUT.read_text():
            return 0
        print("wlc_web_assets.h is older than the page: run scripts/make_web_assets.py", file=sys.stderr)
        return 1
    lines = ["// Made by scripts/make_web_assets.py. Do not change it by hand.", stamp,
             "// kWebTerminal, kWebFit and kWebStyle are xterm.js and its fit add-on, MIT: see THIRD-PARTY-NOTICES.txt.",
             "#pragma once", "#include <cstdint>", "",
             'constexpr const char kWebPagePolicy[] = "%s";' % policy(data["kWebPage"].decode())]
    for name, path in FILES:
        packed = gzip.compress(data[name], 9, mtime=0)
        lines.append("// %s: %d bytes, packed %d" % (path, len(data[name]), len(packed)))
        lines.append("const uint8_t %s[] = {" % name)
        lines += ["%s," % ",".join(str(b) for b in packed[i:i + 40]) for i in range(0, len(packed), 40)]
        lines.append("};")
    OUT.write_text("\n".join(lines) + "\n")
    print("\n".join(l for l in lines if ", packed " in l))
    return 0


sys.exit(main())
