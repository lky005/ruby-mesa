# ruby-mesa

An experimental port of Mesa to iOS on the XNU kernel, for the Mali-G68 GPU
of the MediaTek MT6877 platform. This repository carries the delta only:
patches, a v9 shader pregen, build scripts and small smoke apps. It vendors
no upstream tree; the repository itself carries no binaries, and release
assets are built by CI at the tagged commit.

> **Experimental.** The device evidence for this line lives in the
> `lky005/ruby-ios-bringup` GPU records (P3.3a/b, P3.5, P3.6). No frame-rate,
> composition or packaging guarantee is made.

## What this is

Two upstream trees are pinned and patched:

| Tree | Upstream | Pin | Patches | Result |
|---|---|---|---|---|
| GL | Mesa 27.0.0-devel | `49f13b7fd40bbd5d6659c740a79b0608ae8d28ba` | `mesa-49f13b7-p33a.patch`, `mesa-49f13b7-p33b.patch` | Panfrost GLES 3.1 (`libEGL`/`libGLESv2`/`libgallium`) |
| VK | JimVulkan mali-panvk v1.6.0 | `58f2c55854bd48b18df756edb11f187af9cd2fde` | `p35-a2.patch`, `p36-a.patch` | PanVK v9 ICD (`libvulkan_panfrost`) |

The kernel side is the RubyGPU driver in the main repository (0352/0360
lines); the userclient speaks the Panfrost kmod surface subset. The GL tree
uses the upstream `panfrost` / `libpan` code with the XNU kmod backend; the
VK tree is the JimVulkan v9 userland on top of the same backend.

Patches are hashed and checked before they are applied
(`scripts/apply-patches.sh` carries the expected sha256 values).

## Layout

```text
patches/    the pinned series (GL and VK)
pregen/     libpan v9 shader data generated on x86_64 (4 files)
scripts/    build helpers: p33-build.sh (GL Gates A/B, host pregen),
            gen-cross.sh, apply-patches.sh, build-bench.sh (VK smoke apps),
            vk-null-pass/ (dispatch-table passes for the ICD link)
examples/   ruby_gl_test.c, ruby_p34a.c, sweetfb_bridge.h, vkbench.c,
            vkcube3d.c, cube3d_spv.h
shim/       build-only Darwin stubs (libdrm headers, sysmacros/eventfd/timerfd)
docs/       BUILD.md (toolchain and two-tree recipe), LEGAL.md
```

## Quick start

```sh
# 1. Toolchain: put llvm/, python/, hostdeps/, bison/, shimbin/ under
#    ./toolchain (see docs/BUILD.md); the cross-build stub headers live in
#    the repo's ./shim. meson/ninja: python3 -m pip install meson ninja
#    (the CI pins meson 1.7.2 / ninja 1.11.1).

# 2. Cross file (needs the iOS SDK from Xcode):
sh scripts/gen-cross.sh

# 3. Patched trees:
git clone https://github.com/chaotic-cx/mesa-mirror.git mesa
git -C mesa fetch --depth 1 origin 49f13b7fd40bbd5d6659c740a79b0608ae8d28ba
git -C mesa checkout FETCH_HEAD
sh scripts/apply-patches.sh mesa gl

git clone https://github.com/JimVulkan/mali-panvk.git jimvulkan
git -C jimvulkan fetch --depth 1 origin 58f2c55854bd48b18df756edb11f187af9cd2fde
git -C jimvulkan checkout FETCH_HEAD
sh scripts/apply-patches.sh jimvulkan vk

# 4. Gates (macOS):
MESA=./mesa bash scripts/p33-build.sh pregen        # x86_64 pregen (optional)
MESA=./mesa bash scripts/p33-build.sh ios           # Gate A static libs
MESA=./mesa WITH_EGL=1 WITH_GLES=1 bash scripts/p33-build.sh ios  # Gate B

# 5. VK tree (PanVK v9 ICD): configure/build per docs/BUILD.md ("VK tree");
#    the same cross file and pregen are used, then link the smoke apps with
#    scripts/build-bench.sh.
```

CI has three jobs. `apply-check` runs on pushes that touch `patches/`,
`scripts/`, `pregen/` or the workflow, and verifies the series against the
upstream pins (plus script syntax). Two macOS jobs are manual
(`workflow_dispatch`, `full_build=true`):

- `gates` (`target=gl`): Gate A (panfrost static libs) and Gate B
  (EGL/GLES + `ruby_gl_test`), artifact `ruby-gl-ios`.
- `vk-gates` (`target=vk`): the PanVK ICD with the null/gap/stub dispatch
  passes, an ad-hoc signature, `otool -L` / `dwarfdump --uuid`, and the
  `vkcube3d` smoke build; artifact `ruby-vk-ios`.

Both macOS jobs time-box every step, tee output to `ci-logs/`, and upload the
logs with `if: always()`.

## Releases

[`v0.1.0`](https://github.com/lky005/ruby-mesa/releases/tag/v0.1.0) is an
experimental prerelease carrying the ad-hoc-signed arm64 ICD
(`libvulkan_panfrost.dylib`) and the `vkcube3d` smoke app, both built by
`vk-gates` at the tagged commit. It is not notarized and was not run on a
device for that release; see the release notes for hashes and the full
disclaimer.

## Not guaranteed

- No Metal userland here (that research is separate).
- The device currently runs Android; the GL/VK evidence comes from the lab
  line (P3.3b Gate B, P3.4/P3.5 device runs in the main repository).
- Build times, tool versions and Xcode SDK versions are pinned in docs/BUILD
  but only exercised on one host.
- The v0.1.0 binaries were built and smoke-built in CI; no device run is
  implied for that release.

## Acknowledgements

- **JimVulkan** — the mali-panvk v9 userland that the VK tree derives from.
- **lky005 (ruby-ios-bringup)** — the RubyGPU kernel driver line (0360) that
  gives this userland its kernel face.
- The Mesa/Panfrost maintainers, Khronos and the libdrm authors; details and
  pins in `NOTICE`.

## License

Original code and scripts: MIT (see `LICENSE`). The patches modify Mesa and
JimVulkan (both MIT); see `NOTICE` and `docs/LEGAL.md` for the upstream
provenance and the full compliance notes. No Apple firmware, IPSW, dyld
cache, Metal framework or device dump is included, and none may be added.