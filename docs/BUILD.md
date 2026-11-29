# Build notes — two-tree recipe

This page records the exact toolchain layout and configure lines that the
P3.3 (GL) and P3.5/P3.6 (VK) milestones used, in a form that does not
depend on any private directory.

## Toolchain layout (`./toolchain`, all paths are yours)

```text
toolchain/
├── llvm/            LLVM 19.1.7 macOS-X64 static package:
│   ├── bin/llvm-config, bin/llvm-tblgen, bin/ld64.lld
│   ├── include/ lib/
├── python/          Python 3.12 portable (bin/, lib/)
├── hostdeps/        glslang, Vulkan header helpers, pkg-config:
│   ├── bin/ (pkg-config, glslang, glslangValidator)
│   ├── include/ lib/ lib/pkgconfig/
├── bison/           Bison 3.8.2 (bin/)
└── shimbin/         lipo shim (bin/lipo)
```

The build-only stubs live in the repository itself (`shim/include`: libdrm
headers, `sys/sysmacros.h`, and `sys/eventfd.h` / `sys/timerfd.h` with
`eventfd_t` and the read/write helpers). The native pregen build defines
`RUBY_HOST_BUILD`, which turns those two headers into inline ENOSYS stubs and
force-includes `ruby_host_shim.h` for `sched_setscheduler`; the iOS builds keep
declarations only, and the VK tree supplies the definitions in
`rubygpu_drm_stub.c`.
`p33-build.sh` uses `SHIM=<repo>/shim` by default.

Versions the gates were built with: Python 3.12.13, meson 1.7.2, ninja
1.11.1, LLVM 19.1.7, SPIRV-Tools 2025.5, glslang 16.6.0, Bison 3.8.2,
libdrm headers 2.4.131. The iOS SDK is whatever `xcrun --sdk iphoneos
--show-sdk-path` reports (iPhoneOS18.0 at pin time); the cross file is
generated, never hard-coded.

On a Homebrew host the native pregen build also puts the brew zstd keg on
`LIBRARY_PATH`: brew's LLVM links `-lzstd`, but that keg is not on the default
link path.

## GL tree (Mesa 49f13b7 + p33a + p33b)

```sh
sh scripts/gen-cross.sh                 # writes scripts/ios-arm64-cross.txt
sh scripts/apply-patches.sh mesa gl

# Gate A: host build for the v9 pregen (x86_64), then the iOS static libs
MESA=./mesa bash scripts/p33-build.sh pregen
MESA=./mesa bash scripts/p33-build.sh ios

# Gate B: EGL/GLES + libgallium + ruby_gl_test
MESA=./mesa WITH_EGL=1 WITH_GLES=1 bash scripts/p33-build.sh ios
```

Expected: Gate A produces `libpanfrost.a` and `libpanfrost-v9.a` in
`$BUILD/src/gallium/drivers/panfrost`, Gate B packs the three dylibs and
`ruby_gl_test` under `./build`, all ad-hoc signed.

Notes:

- The pinned Mesa forces CLC/LLVM for panfrost shader precomp, so the
  cross build cannot run `mesa_clc`; the v9 data comes from the host build
  and is injected (`pregen/` carries the last good copy).
- The iOS side needs no LLVM.

## VK tree (JimVulkan 58f2c55 + p35-a2 + p36-a)

```sh
sh scripts/apply-patches.sh jimvulkan vk

# The VK tree reuses the host tools (mesa_clc, vtn_bindgen2,
# panfrost_compile) built from the pristine Mesa tree; it ships its own
# libpan pregen. Do not overwrite jimvulkan/src/panfrost/libpan/pregen/*
# with the Mesa pregen: the VK tree needs the xfb/tess/gs entries.
meson setup build-ios-vk jimvulkan --cross-file scripts/ios-arm64-cross.txt \
  -Dgallium-drivers= -Dvulkan-drivers=panfrost -Dllvm=disabled \
  -Dmesa-clc=system -Dprecomp-compiler=system -Dplatforms=macos \
  -Dglx=disabled -Dspirv-tools=disabled -Dshader-cache=disabled \
  -Dzstd=disabled -Dbuild-tests=false -Dc_args=-I$PWD/shim/include \
  --wrap-mode=nodownload

# PanVK v9 implements a subset of the dispatch tables, so the first link
# fails on undefined entry points. Patch the generated tables, then relink.
ninja -C build-ios-vk || true
python3 scripts/vk-null-pass/apply_subset_null.py --build build-ios-vk
python3 scripts/vk-null-pass/fill_device_gaps.py --build build-ios-vk
python3 scripts/vk-null-pass/make_unimpl_stubs.py --tree jimvulkan \
  --build build-ios-vk
touch build-ios-vk/src/panfrost/vulkan/panvk_entrypoints.c \
      build-ios-vk/src/vulkan/wsi/wsi_common_entrypoints.c \
      build-ios-vk/src/vulkan/runtime/vk_common_entrypoints.c \
      build-ios-vk/src/vulkan/runtime/vk_cmd_enqueue_entrypoints.c
ninja -C build-ios-vk

# Package: ad-hoc sign the ICD and record its identity.
codesign --force --sign - --timestamp=none \
  build-ios-vk/src/panfrost/vulkan/libvulkan_panfrost.dylib
otool -L build-ios-vk/src/panfrost/vulkan/libvulkan_panfrost.dylib
dwarfdump --uuid build-ios-vk/src/panfrost/vulkan/libvulkan_panfrost.dylib
```

The generated dylib is `libvulkan_panfrost.dylib` (arm64, iOS 15.0+) and
links only Apple system libraries. The null pass prints its counts; on the
2026-11-29 CI run it nulled 9,104 slots, gap-filled 354 and stubbed 311.

`p35-a2.patch` carries the 11 fixups the original milestone applied
(`fix_kbase` stubs, meson hooks, WSI drop, arch loop -> [9], pregen wiring,
dependency shapes). `p36-a.patch` carries the P3.6 queue/submit fixups.

Smoke apps:

```sh
MESA_DIR=./jimvulkan bash scripts/build-bench.sh vkcube3d
MESA_DIR=./jimvulkan bash scripts/build-bench.sh vkbench 1080x2400
```

`vkcube3d` needs the committed `examples/cube3d_spv.h` (generated from the
four small shaders; regenerate with glslang and a u32-array script if the
shaders change).

## Runtime reminders

- All dylibs/exes stay in one directory; ad-hoc signed; the GL test needs
  `DYLD_LIBRARY_PATH` to that directory on iOS.
- The ICD expects the RubyGPU kernel driver (main repo, 0352/0360 lines).
  Without it `create_device` fails; this repository does not include or
  flash any kernel.