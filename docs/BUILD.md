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

The cross-build stub headers live in the repository itself
(`shim/include`: libdrm headers plus the `sys/sysmacros.h` and
`sys/eventfd.h` stubs); `p33-build.sh` uses `SHIM=<repo>/shim` by default.

Versions the gates were built with: Python 3.12.13, meson 1.7.2, ninja
1.11.1, LLVM 19.1.7, SPIRV-Tools 2025.5, glslang 16.6.0, Bison 3.8.2,
libdrm headers 2.4.131. The iOS SDK is whatever `xcrun --sdk iphoneos
--show-sdk-path` reports (iPhoneOS18.0 at pin time); the cross file is
generated, never hard-coded.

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

# The VK tree reuses the P3.3 host tools (mesa_clc, vtn_bindgen2,
# panfrost_compile) and the v9 pregen. Configure line used:
meson setup build-ios-vk jimvulkan --cross-file scripts/ios-arm64-cross.txt \
  -Dgallium-drivers= -Dvulkan-drivers=panfrost -Dllvm=disabled \
  -Dmesa-clc=system -Dprecomp-compiler=system -Dplatforms=macos \
  -Dglx=disabled -Dspirv-tools=disabled -Dshader-cache=disabled \
  -Dbuild-tests=false -Dc_args=-I$PWD/shim/include \
  --wrap-mode=nodownload
ninja -C build-ios-vk
```

`p35-a2.patch` carries the 11 fixups the original milestone applied
(`fix_kbase` stubs, meson hooks, WSI drop, arch loop -> [9], pregen wiring,
dependency shapes). `p36-a.patch` carries the P3.6 queue/submit fixups.

Smoke apps:

```sh
MESA_DIR=./jimvulkan bash scripts/build-bench.sh vkcube3d
MESA_DIR=./jimvulkan bash scripts/build-bench.sh vkbench 1080x2400
```

## Runtime reminders

- All dylibs/exes stay in one directory; ad-hoc signed; the GL test needs
  `DYLD_LIBRARY_PATH` to that directory on iOS.
- The ICD expects the RubyGPU kernel driver (main repo, 0352/0360 lines).
  Without it `create_device` fails; this repository does not include or
  flash any kernel.