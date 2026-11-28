# Legal and license notes

This page describes how the repository stays inside the upstream licenses
and outside restricted material. It is engineering documentation, not legal
advice; run your own review before redistributing binaries.

## 1. License chain

```text
Mesa (MIT) ─┬─ patches (MIT derivative) ─┐
JimVulkan (MIT) ─┴─ patches (MIT derivative) ─┼─ this repo (MIT original parts)
Khronos headers (Apache-2.0 OR MIT) ────────┤
libdrm headers (MIT) ────────────────────────┘
```

- **Mesa** is MIT. Patched files remain MIT; every file keeps its SPDX
  identifier and copyright header, and the patches do not remove either.
  The MIT text in `LICENSE` covers the original contributions here and is
  compatible with the upstream grant.
- **JimVulkan mali-panvk** is MIT (GitHub `license.spdx_id` = MIT). The VK
  patches carry its headers through unchanged; `NOTICE` records the pin
  `58f2c55854bd48b18df756edb11f187af9cd2fde`.
- **Khronos Vulkan headers** are Apache-2.0 OR MIT (the per-file SPDX
  headers in the vulkan headers carry the dual grant). Only the headers
  already present in the Mesa tree at pin time are touched (`vulkan_beta.h`
  in `p35-a2.patch`); they are not relicensed. Apache-2.0/MIT obligations
  are met by keeping the license header in those files and listing the
  component in `NOTICE`.
- **libdrm** is MIT. Only headers are used, plus a stub translation unit
  (`rubygpu_drm_stub.c`) that fails at runtime; there is no libdrm runtime
  dependency and no DRM kernel interface here.
- **Original work** in this repository (the XNU kmod glue, the
  `RubyGPUUserAPI.h` UAPI header, build scripts, smoke apps, docs) is
  MIT-licensed by the contributors.

## 2. What is deliberately absent

- No Apple firmware, IPSW/DMG, dyld shared cache, root image, device dump,
  Metal.framework header or AIR/metallib dump.
- No upstream source tree vendored; the build fetches pinned trees.
- No binaries in git history. If binaries are ever published as release
  assets, they must ship the MIT text, the `NOTICE` and a statement that
  ad-hoc signing is not Apple certification.
- No serials, IMEI/MAC, account identifiers or personal absolute paths (the
  patch series is scanned for `/Users/*`, hostnames and user names before
  every release).

## 3. Trademarks and naming

The port is unofficial. "Mesa" refers to freedesktop.org's project, "Mali"
is a trademark of Arm Limited, and "Metal"/"iPhoneOS"/"Xcode" are Apple
Inc. trademarks; the names describe compatibility targets only. No party
endorses this repository.

## 4. Build-time tools

LLVM, SPIRV-Tools, glslang, Bison, Python and meson are fetched by the user
or CI at build time under their own licenses and are not vendored. Bison is
GPL, but it is used strictly as a build tool and generates no distributed
code from this repository.

## 5. Patches as derivative works

Patches are text that modifies MIT code, so they are MIT. Where a patch adds
files derived from JimVulkan's v9 userland, those files remain under the
JimVulkan/Mesa copyright lines copied verbatim in the patch. Do not strip
those lines when rebasing.

## 6. Contributions

No CLA is required. Contributions are accepted under the MIT grant of this
repository; a `Signed-off-by` line is welcome but not mandatory. Do not
contribute files that cannot be MIT-licensed (e.g. Apple SDK headers or
device extracts).

## 7. Export and patents

No cryptography or export-controlled code is included (DRM calls are
failure stubs; shader translation is not an encryption function). No patent
grant is made beyond what the upstream MIT grants imply; the Vulkan
specification's IP framework applies to implementers independently.

## 8. Compliance checklist (each release)

- [ ] `apply-patches.sh` sha256 values match the shipped patch files.
- [ ] Patch scan: no absolute paths, hostnames, user names, proxy settings
      or device identifiers.
- [ ] `NOTICE` pins match the trees CI fetched.
- [ ] No binary, firmware, dump or Apple file added to the tree.
- [ ] SPDX headers intact in every patch (spot-check the added files).