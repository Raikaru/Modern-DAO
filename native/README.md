# Native Linux build

For the native game loop, see [Build and launch the offline game](ENGINE.md). To inspect a saved area with the direct Vulkan renderer, follow [the scene guide](SCENE.md). The campaign and viewer share the Vulkan device and presentation code. The tests below exercise the viewer. See [campaign renderer tests](ENGINE.md#test-the-campaign-renderer) for the live game pipeline.

See [GPU timings and the synthetic benchmark](benchmarks/RENDER.md) for the two-frame Vulkan path. For native physics, see [the Box3D adapter and fidelity tests](PHYSICS.md) and [the side-by-side CPU benchmark](benchmarks/README.md).

The C++17 Vulkan backend has two outputs. A headless target draws to an RGBA image with a depth buffer and optional readback. An SDL2 window uses the same commands, then copies the result to a Vulkan swapchain. Neither needs a Windows runtime.

## Build and verify the backend

Install a C++17 compiler, CMake 3.18 or later, Vulkan 1.3 or newer development headers, a Vulkan 1.1 or newer driver for the viewer, glslang and the SDL2 development package (2.0.18 or later). On Debian the graphics packages are libvulkan-dev, glslang-tools, libsdl2-dev and either your GPU driver or mesa-vulkan-drivers. The validation layers are optional and recommended for development.

    cmake -S native -B ../dao-linux -DCMAKE_BUILD_TYPE=Release -DDAO_TEST_PRESENT=ON
    cmake --build ../dao-linux --parallel
    VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation \
      VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT \
      ctest --test-dir ../dao-linux -V

Without a display server, omit -DDAO_TEST_PRESENT=ON. Use -DDAO_WINDOW=OFF to also remove the SDL2 dependency from the renderer. To exercise presentation in a virtual X server, run the tests under xvfb-run. The window test renders at three sizes and verifies the center pixel before presenting. It needs an ICD with presentation support.

The raster test checks every pixel of three frames, including a 1280 by 800 target and a 1920 by 1080 target. It draws a transparent foreground, a depth occluder and a textured indexed grid. Expected color is computed from the pixel center with one level of tolerance for UNORM filtering. The suite also checks terrain blending, instance transforms, winding, material bindings, compressed mip levels on supported adapters, resize and resource reuse, and malformed input. No installation data is used. Readback waits for its submission fence. These tests measure correctness and do not estimate gameplay frame rates.

## Optional headless T4 run

After building locally, prepare a self-contained test using the Vulkan C headers. Use --include to point to the parent directory of the vulkan and vk_video directories if needed.

    python3 native/tests/prepare_t4.py ../dao-linux ../dao-t4.py

The generated script contains only the test sources, generated shader arrays and Vulkan declarations. Keep it outside the checkout. It can be run directly on a Linux T4 machine with g++, libvulkan.so.1 and the NVIDIA EGL libraries. If you choose to run on an authenticated Colab account, first check usage and budget. Running the following command consumes compute units.

    colab run --gpu T4 ../dao-t4.py

The test selects the EGL implementation using a temporary Vulkan ICD manifest scoped to the child process. It fails if the renderer reports a different adapter or a software driver. Check for the three raster results and a successful process exit. Check account usage again after the runtime stops.

## Optional Linux physics

Use an authorized Linux AMD64 PhysX 2.8.3.3 SDK with development headers, the five SDK include directories, NxuStream2 sources, the loader, the CPU runtime, cooking and the character controller. The four Debian packages can be extracted with dpkg-deb -x into one private prefix. Pass the parent of usr to CMake. The SDK is neither downloaded nor installed by the build. Its license and redistribution requirements remain separate.

    python3 -B probes/game_data.py --game "/path/to/Dragon Age" --out ../private-inputs
    cmake -S native -B ../dao-linux -DCMAKE_BUILD_TYPE=Release \
      -DDAO_PHYSX_ROOT=/path/to/physx-linux \
      -DDAO_PHYSICS_INPUTS="$PWD/../private-inputs"
    cmake --build ../dao-linux --parallel
    ctest --test-dir ../dao-linux --output-on-failure

These tests require a game installation that includes area layouts and cooked meshes. Keep the generated inputs private. The build uses a private profile directory for the loader's .PhysX.conf and sets HOME only for the physics probes. It creates links to the original shared libraries inside the build directory. Keep the SDK in place while running tests.

With the matching Windows x64 test data available, set DAO_PHYSICS_CONTROL to the directory containing its areaNNNN.csv, meshes.csv and cloth.csv files and build again. This supplies the same ray origins to both engines. The comparison checks mesh fingerprints, counts, ray hit flags and shape types, allows a 0.001 world unit difference in contact distances and reports cloth displacement differences separately. Both versions must still pass the anchor and output checks. See the Phase 6 results for the measured differences.
