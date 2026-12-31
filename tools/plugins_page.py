#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""the plugins page (app/web/plugins/) as one file, its code inlined and a plugin pack inside it

  tools/plugins_page.py OUT.html [PACK]      ./build.sh writes app/build/plugins.html with its own pack"""
import base64
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "base" / "tools"))
from make_site import ports_js, strip_module  # noqa: E402


def page(pack=None):
    """-> the page's text; pack: a loom.plugins to hold (None: the user picks one)"""
    web = ROOT / "app" / "web"
    html = (web / "plugins" / "index.html").read_text(encoding="utf-8")
    lib = "\n".join([ports_js()] + [strip_module((web / f).read_text(encoding="utf-8"))
                                    for f in ("samples/loom_samples.js", "plugins/plugins.js")])
    data = "null" if pack is None else '"' + base64.b64encode(Path(pack).read_bytes()).decode() + '"'
    for mark in ("/*LIB*/", "/*PACK*/null"):
        if html.count(mark) != 1:
            raise SystemExit(f"app/web/plugins/index.html must contain {mark} once")
    return html.replace("/*PACK*/null", data).replace("/*LIB*/", lib)


if __name__ == "__main__":
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    Path(sys.argv[1]).write_text(page(*sys.argv[2:]), encoding="utf-8")
