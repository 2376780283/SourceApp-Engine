# Android DXVK renderer

The optional arm64 renderer reuses the engine's D3D9 shader API with DXVK-native
and SDL2 Vulkan WSI. GLES remains the default. This port follows hl2box commits
`845f014a` (renderer integration) and `c1388166` (runtime build).

## Build

Use Android NDK r28c (the CI default), Meson, Ninja, CMake, patchelf and a host
`glslangValidator`. Check out `Star1xr/dxvk-native-android` at
`83ff83a44173f66a04bda801c2839f8ac1764d64`, including any required submodules.

```sh
export ANDROID_NDK_HOME=/path/to/android-ndk-r28c
scripts/build-android-dxvk.sh /path/to/dxvk /path/to/dxvk-build /path/to/dxvk-libs
python3 waf configure -T release --android=aarch64,llvm,29 --togles \
  --build-games=hl2 --prefix=/path/to/install \
  --android-dxvk-headers=/path/to/dxvk/include/native
python3 waf build
python3 waf install --strip
```

Copy `dxvk-libs/libdxvk_d3d9.so` and DXVK's `LICENSE` into the installed
`lib/arm64-v8a` bundle. The script uses an unchanged copy of the engine's SDL
for linking and requires its SONAME to already be `libSDL2.so`. It does not
publish or patch SDL. APK assembly must retain the launcher's JNI-compatible SDL2 build,
with Vulkan enabled and the same SDL ABI. Engine and DXVK must share that SDL
instance. Do not blindly replace the launcher's SDL with the build-time copy.

The Android workflow has an opt-in `android_dxvk` input. The selected game branch
must contain this port. Its artifacts include both renderers, the DXVK runtime
and license. The runtime script applies the two pinned partial-clear patches
and `recreate-android-surface-on-resume.patch` under `tools/dxvk`, and sets a
16 KiB maximum ELF page size for DXVK. The resume patch watches SDL foreground,
focus and restore events and recreates the Vulkan presenter on the render thread;
it does not modify SDL2. Deploy the rebuilt DXVK runtime together with the engine.

## Launch

The launcher must set `SRCENG_RENDER_BACKEND=dxvk` in the native process before
loading the engine (the SDL manager initializes its window during construction).
This selects `libshaderapidx9_vk.so` and an SDL Vulkan window. Leave the variable
unset to use GLES. Renderer selection must remain fixed for the process lifetime;
restart the process to change it. This integration does not implement a
`-vulkan` flag or automatic fallback after DXVK initialization fails.

Package `libshaderapidx9_vk.so` and `libdxvk_d3d9.so` where the Android linker can
resolve them. The default GLES module and `libtogl.so` remain in the bundle.

## Compatibility and validation

Start with standard HL2 VTF assets and compiled `.vcs` shaders. Runtime HLSL
compilation is unavailable in this backend. The repository's existing ASTC
formats, conversion tables and GLES support remain intact. The pinned DXVK D3D9
backend does not implement the repository's custom ASTC FOURCC formats; ASTC
asset packs are not supported by this DXVK port. Use ordinary assets or GLES.

Local port validation used NDK r28c, Android API 29 and the HL2 configuration.
`shaderapidx9_vk`, `shaderapidx9`, `appframework`, `materialsystem` and `launcher`
compiled and linked successfully. The pinned DXVK runtime built with the partial-clear patches.
ELF inspection confirmed AArch64 output, shared SDL2 dependencies, no ToGL
dependency in the DXVK shader API, and no absolute dependency paths or RPATH.
Workflow YAML and embedded shell syntax checks passed. A full game build and
in-launcher rendering validation have not been performed.

The material system must request a D3D9 device reset when `mat_vsync` changes
under DXVK, even though the shared material system is built with the GL
abstraction enabled. Both windowed and fullscreen present parameters honor this
setting. To verify the toggle, compare DXVK's logged present mode before and after
applying it; FPS alone can also be limited by `fps_max`, DXVK configuration or the
driver's available present modes. Background/resume and VSync changes still need
device verification after these fixes.

Before shipping, verify both renderers on devices: menu and level loading,
HUD/touch colors, skinned models, flashlight shadows, water/HDR, changes in render
resolution, background/resume and Surface recreation. Check DXVK logs and Vulkan
feature support on each target driver. The Adreno partial-clear workaround is
limited to the Qualcomm proprietary driver; it is not a general driver guarantee.
