#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""the plugins page (app/web/plugins/) as one file, its code inlined, a plugin pack and the added plugins (.lplug,
PLUGINS.md) inside it: each of those an Install button on the page

  tools/plugins_page.py OUT.html [PACK [PLUG.lplug ...]]   ./build.sh writes app/build/plugins.html with its own"""
import base64
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "base" / "tools"))
from make_site import ports_js, strip_module  # noqa: E402


def page(pack=None, plugs=()):
    """-> the page's text; pack: a loom.plugins to hold (None: the user picks one); plugs: .lplug files it offers"""
    web = ROOT / "app" / "web"
    html = (web / "plugins" / "index.html").read_text(encoding="utf-8")
    lib = "\n".join([ports_js()] + [strip_module((web / f).read_text(encoding="utf-8"))
                                    for f in ("samples/loom_samples.js", "plugins/plugins.js")])
    data = "null" if pack is None else '"' + base64.b64encode(Path(pack).read_bytes()).decode() + '"'
    added = "[" + ", ".join('"' + base64.b64encode(Path(p).read_bytes()).decode() + '"' for p in plugs) + "]"
    for mark in ("/*LIB*/", "/*PACK*/null", "/*PLUGS*/[]"):
        if html.count(mark) != 1:
            raise SystemExit(f"app/web/plugins/index.html must contain {mark} once")
    return html.replace("/*PACK*/null", data).replace("/*PLUGS*/[]", added).replace("/*LIB*/", lib)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    Path(sys.argv[1]).write_text(page(*sys.argv[2:3], plugs=sys.argv[3:]), encoding="utf-8")
