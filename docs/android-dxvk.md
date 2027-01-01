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

## Shader diagnostics

Set `DXVK_SHADER_DUMP_PATH` to an existing writable directory before starting
DXVK. The native bytecode-dump patch exports the original D3D9 `.dxso` alongside
the existing translated `.spv` files, named by shader key. No dumping occurs
when the variable is unset. The directory is not created by DXVK; create it
first using the launcher or a file manager. Restart the game process and load
the reproducible scene so the required shaders are compiled. Export the whole
directory together with `d3d9.log`. These files describe shaders, not per-draw
vertex buffers or bone matrices, and alone cannot prove a driver defect.

For a bounded CPU-side snapshot of hardware-skinning indexed draws, set
`DXVK_DIAG_SKINNING_PATH` to an existing writable directory and restart. It
captures up to 64 draws and 4 draws per vertex shader, with per-draw vertex and
index data limits. Files are named `skin-N.txt`, `skin-N-vs-fconst.bin`,
`skin-N-vbN.bin`, and `skin-N-ib.bin`. The text file records declaration
streams, strides, offsets, draw ranges and shader names. It explicitly marks
GPU-written buffers: their CPU-side data is skipped because it may not match
the buffer the GPU used. These snapshots do not constitute GPU readback. Run the
same broken scene with hardware skinning and export this directory plus the
matching log.

For a single-variable Android diagnostic, set
`DXVK_DIAG_DISABLE_CLIP_DISTANCE=1` and restart the process. This skips DXSO
user clip-distance generation; it defaults to unchanged behavior when unset.
It is not a compatibility fix: user clip planes may render incorrectly (for
example around water/reflections or other clipped passes). Test with hardware
skinning (`mat_softwareskin 0`) and compare with the variable unset on the same
device and scene. Export each run to a separate shader directory to avoid
mixing outputs. The toggle does not disable fixed-function shader clipping.

The Adreno 730 report has a repeatable `mat_softwareskin 0/1/0` correlation:
severe NPC deformation/black appearance disappears with software skinning and
returns with hardware skinning. Facial animation and flickering shadows remain
unresolved. This isolates a rendering path, not a specific faulty instruction;
software skinning is only a temporary workaround, not a complete fix.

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
