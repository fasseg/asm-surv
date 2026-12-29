# engine-asm

A 3D engine in x86-64 assembly (NASM) for Linux. It calls Vulkan 1.3 and Wayland directly, and X11 through XCB where no compositor takes Wayland windows, with no SDL, GLFW or other middleware. Games can be written in assembly or C.

- GPU-driven rendering: two-phase occlusion culling, LODs, instanced indirect draws
- PBR materials, up to 256 clustered point lights, 3 sun shadow cascades, HDR tonemapping
- AVX2 math kernels and a fork-join job system
- Asset cooker (Rust): glTF to a memory-mapped `.pak`

Needs an x86-64-v3 CPU, a Vulkan 1.3 GPU with host-visible device memory, and a Wayland compositor or an X server. Only tested on Intel Arc 140T with Mesa.

## Build
Needs nasm, binutils, gcc, make, shaderc, spirv-tools, cargo, vulkan-icd-loader and wayland.

    make            # library and demos
    make run        # cooks the demo scene, opens the demo
    make test       # kernels, ABI, jobs

Demo keys: WASD move, Q/E down/up, Shift faster, M mouse look, O timings, F fullscreen, Esc quits.

Your own scene:

    build/cooker/release/cooker scene.gltf scene.pak
    build/bin/demo --scene scene.pak

## More
- [API and tests](docs/api.md)
- [.pak format](docs/pak_format.md)
- Arch package: `packaging/arch`

## License
All rights reserved, see [LICENSE](LICENSE). Files in `third_party/` and the cooker's dependencies keep their own licenses.
