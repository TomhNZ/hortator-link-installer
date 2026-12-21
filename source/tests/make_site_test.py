#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Drum machine fork: 2026 DEADACTIVE
"""web/make_site.py: the site with one package, and (hortator-link) the installer page alone, which takes a .fwsc
from the phone's or computer's files. Needs a packaged build: build/felucca-UNTESTED.fwsc (DRUM_PACKAGE=1 ./build.sh)."""
import json
import re
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "web"))
import make_site  # noqa: E402

fails = 0


def check(c, what):
    global fails
    print(("ok    " if c else "FAIL  ") + what)
    fails += not c


def meta(out):
    html = (out / "webapp" / "installer" / "index.html").read_text(encoding="utf-8")
    return json.loads(re.search(r"const meta = (\{.*?\});\n", html).group(1))


pkg = ROOT / "build" / "felucca-UNTESTED.fwsc"
if not pkg.exists():
    sys.exit("make_site_test: no build/felucca-UNTESTED.fwsc (DRUM_PACKAGE=1 ./build.sh)")
with tempfile.TemporaryDirectory() as d:
    d = Path(d)
    out = d / "site"
    (out / "firmware").mkdir(parents=True)
    (out / "firmware" / "felucca-old.fwsc").write_bytes(b"old")
    make_site.main(pkg, "drum-9.9.9+abc1234", out)
    fw = sorted(f.name for f in (out / "firmware").glob("felucca-*.fwsc"))
    check(fw == ["felucca-drum-9.9.9-abc1234.fwsc"], f"one package, old ones removed: {fw}")
    m = meta(out)
    check(m == {"version": "drum-9.9.9+abc1234", "product": "FM-1_900", "pkg": "../../firmware/felucca-drum-9.9.9-abc1234.fwsc"},
          f"the installer's metadata: {m}")
    page = d / "installer.html"
    make_site.Path(page).write_text(make_site.installer_html({"version": "", "product": None, "pkg": None}), encoding="utf-8")
    html = page.read_text(encoding="utf-8")
    m = json.loads(re.search(r"const meta = (\{.*?\});\n", html).group(1))
    check(m["pkg"] is None and m["product"] is None, "the installer page alone: no package, no identity")
    check('<input id="file" type="file" accept=".fwsc' in html and "/*LIB*/" not in html and "function productOf" in html,
          "the installer page: a file picker, its scripts inlined")
    check('includes("FELUCCA-LOADER-1")' in html and "/^FM-1_9\\d\\d$/.test(id)" in html,
          "the installer page refuses a file without the Felucca loader or a Felucca identity")
    check("variants" not in html and "v_ble" not in html, "no Bluetooth version in the installer")
    bad = d / "bad.fwsc"
    bad.write_bytes(pkg.read_bytes().replace(b"FELUCCA-LOADER-1", b"XXXXXXXX-LOADER-1"))
    try:
        make_site.main(bad, "drum-9.9.9+abc1234", d / "site2")
        check(False, "a package without the Felucca loader is refused")
    except SystemExit:
        check(True, "a package without the Felucca loader is refused")
print("make_site: " + (f"{fails} FAILED" if fails else "all checks passed"))
sys.exit(fails != 0)
