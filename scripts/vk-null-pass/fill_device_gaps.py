#!/usr/bin/env python3
"""Fill panvk device-table slots that are NULL but have an implementation.

The null pass turned every unimplemented slot into NULL so the ICD would
link. The render path still needs the slots the common layer implements
(QueueSubmit, MapMemory, CreateRenderPass, CreateShaderModule, ...) to point
at those implementations instead of staying NULL.

Symbols are collected from the linked dylib when it exists, otherwise from
the archives and objects that will produce it.

Idempotent. Run after apply_subset_null.py, before ninja.

usage:
  fill_device_gaps.py [--build DIR]
"""
import argparse
import io
import os
import re
import subprocess

DEFAULT = "build-ios-vk"

PREFIXES = ("vk_common_", "panvk_v9_", "panvk_")

SYMBOL_SOURCES = [
    "src/panfrost/vulkan/libpanvk_v9.a",
    "src/panfrost/vulkan/libvulkan_panfrost.dylib.p",
    "src/vulkan/wsi/libvulkan_wsi.a",
    "src/vulkan/runtime/libvulkan_lite_runtime.a",
    "src/vulkan/runtime/libvulkan_lite_runtime.a.p",
    "src/vulkan/runtime/libvulkan_instance.a.p",
]


def collect(paths):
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
                if len(parts) >= 3 and parts[-2] in (
                        "T", "t", "D", "d", "S", "s", "W", "B", "b"):
                    have.add(parts[-1].lstrip("_"))
    return have


def defined_symbols(build):
    dylib = os.path.join(build, "src/panfrost/vulkan/libvulkan_panfrost.dylib")
    if os.path.exists(dylib):
        return collect([dylib])
    return collect([os.path.join(build, s) for s in SYMBOL_SOURCES])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default=DEFAULT)
    args = ap.parse_args()
    build = os.path.abspath(os.path.expanduser(args.build))
    entry_c = os.path.join(build, "src/panfrost/vulkan/panvk_entrypoints.c")
    if not os.path.exists(entry_c):
        raise SystemExit("missing " + entry_c)

    have = defined_symbols(build)
    c = io.open(entry_c, encoding="utf-8").read()

    m = re.search(
        r"(const struct vk_device_entrypoint_table panvk_device_entrypoints = \{)(?P<body>.*?)(\n\};)",
        c, re.DOTALL)
    if not m:
        raise SystemExit("device table not found")

    filled = [0]

    def candidates(field):
        yield field
        for suffix in ("KHR", "EXT"):
            if field.endswith(suffix):
                yield field[: -len(suffix)]
            else:
                yield field + suffix

    def repl(match):
        field = match.group("field")
        for candidate in candidates(field):
            for prefix in PREFIXES:
                impl = prefix + candidate
                if impl in have:
                    filled[0] += 1
                    return "%s.%s = %s," % (match.group("indent"), field, impl)
        return match.group(0)

    new_body = re.sub(r"(?P<indent>\s+)\.(?P<field>\w+) = (?:NULL|panvk_unimpl_\w+),", repl, m.group("body"))

    if filled[0] == 0:
        print("device gaps: nothing to fill (already done?)")
        return

    c = c[:m.start("body")] + new_body + c[m.end("body"):]
    io.open(entry_c, "w", encoding="utf-8").write(c)
    print("device gaps: filled %d slots" % filled[0])


if __name__ == "__main__":
    main()