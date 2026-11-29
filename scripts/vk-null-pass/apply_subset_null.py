#!/usr/bin/env python3
"""NULL the panvk/wsi/common entrypoint slots this build does not implement.

PanVK v9 implements a subset of the dispatch tables, and this build also omits
most platform WSI. A slot whose symbol has no definition anywhere in the ICD
must become NULL so the runtime merge can skip it.

The definition set comes from everything that links into the ICD: the per-arch
archive, the dylib's own objects, and the common/wsi archives.

usage:
  apply_subset_null.py [--build DIR] [--dry]
"""
import argparse
import io
import os
import re
import subprocess
import sys

DEFAULT = "build-ios-vk"

REL_TABLES = [
    ("src/panfrost/vulkan/panvk_entrypoints.c",
     ["src/panfrost/vulkan/libpanvk_v9.a",
      "src/panfrost/vulkan/libvulkan_panfrost.dylib.p"],
     "panvk_"),
    ("src/vulkan/wsi/wsi_common_entrypoints.c",
     ["src/vulkan/wsi/libvulkan_wsi.a"],
     "wsi_"),
    ("src/vulkan/runtime/vk_common_entrypoints.c",
     ["src/vulkan/runtime/libvulkan_lite_runtime.a",
      "src/vulkan/runtime/libvulkan_lite_runtime.a.p",
      "src/vulkan/runtime/libvulkan_instance.a.p"],
     "vk_common_"),
    ("src/vulkan/runtime/vk_cmd_enqueue_entrypoints.c",
     ["src/vulkan/runtime/libvulkan_lite_runtime.a",
      "src/vulkan/runtime/libvulkan_lite_runtime.a.p",
      "src/vulkan/runtime/libvulkan_instance.a.p"],
     "vk_cmd_enqueue_"),
]


def collect(paths):
    """Defined symbols from archives and object dirs. None if nothing found."""
    have = set()
    for p in paths:
        if os.path.isdir(p):
            files = [os.path.join(p, f) for f in os.listdir(p) if f.endswith(".o")]
        elif os.path.exists(p):
            files = [p]
        else:
            continue
        for f in files:
            out = subprocess.run(["nm", f], capture_output=True, text=True)
            for line in out.stdout.splitlines():
                parts = line.split()
                if len(parts) >= 3 and parts[-2] in ("T", "t", "D", "S", "W"):
                    have.add(parts[-1].lstrip("_"))
    return have or None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default=DEFAULT)
    ap.add_argument("--dry", action="store_true")
    args = ap.parse_args()
    build = os.path.abspath(os.path.expanduser(args.build))
    if not os.path.isdir(build):
        raise SystemExit("missing build dir " + build)

    total = 0
    for rel_c, sources, prefix in REL_TABLES:
        cpath = os.path.join(build, rel_c)
        if not os.path.exists(cpath):
            print("skip (no table):", rel_c)
            continue
        have = collect([os.path.join(build, s) for s in sources])
        if have is None:
            print("skip (no symbols):", rel_c)
            continue

        c = io.open(cpath, encoding="utf-8").read()
        pat = re.compile(r"^(?P<i>\s*)\.(?P<f>\w+) = (?P<s>" + prefix +
                         r"[A-Za-z0-9_]*),$", re.MULTILINE)
        hits = pat.findall(c)
        counter = [0]

        def repl(m):
            if m.group("s") in have:
                return m.group(0)
            counter[0] += 1
            return "%s.%s = NULL," % (m.group("i"), m.group("f"))

        c2 = pat.sub(repl, c)
        if not args.dry:
            io.open(cpath, "w", encoding="utf-8").write(c2)
        total += counter[0]
        print("%-34s nulled=%-5d kept=%d%s" % (
            rel_c.split("/")[-1], counter[0], len(hits) - counter[0],
            " (dry)" if args.dry else ""))

    print("total nulled:", total)


if __name__ == "__main__":
    sys.exit(main())