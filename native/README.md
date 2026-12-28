# Native Linux build

The C++17 Vulkan backend has two outputs. A headless target draws to an RGBA image with a depth buffer and optional readback. An SDL2 window uses the same commands, then copies the result to a Vulkan swapchain. Neither needs a Windows runtime.

## Build and verify the backend

Install a C++17 compiler, CMake 3.18 or later, the Vulkan development package, a Vulkan 1.1 or newer driver, glslang and the SDL2 development package (2.0.18 or later). On Debian the graphics packages are libvulkan-dev, glslang-tools, libsdl2-dev and either your GPU driver or mesa-vulkan-drivers. The validation layers are optional and recommended for development.

    cmake -S native -B ../dao-linux -DCMAKE_BUILD_TYPE=Release -DDAO_TEST_PRESENT=ON
    cmake --build ../dao-linux --parallel
    VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation \
      VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT \
      ctest --test-dir ../dao-linux -V

Without a display server, omit -DDAO_TEST_PRESENT=ON. Use -DDAO_WINDOW=OFF to also remove the SDL2 dependency from the renderer. To exercise presentation in a virtual X server, run the tests under xvfb-run. The window test renders at three sizes and verifies the center pixel before presenting. It needs an ICD with presentation support.

The raster test checks every pixel of three frames, including a 1280 by 800 target and a 1920 by 1080 target. It draws a transparent foreground, a depth occluder and a textured indexed grid. Expected color is computed from the pixel center with one level of tolerance for UNORM filtering. It also rejects an invalid index, truncated texture, invalid draw range and missing texture. No installation data is used. Frame submission is synchronous. These tests measure correctness and do not estimate gameplay frame rates.

## Optional headless T4 run

After building locally, prepare a self-contained test using the Vulkan C headers. Use --include to point to the parent directory of the vulkan and vk_video directories if needed.

    python3 native/tests/prepare_t4.py ../dao-linux ../dao-t4.py

The generated script contains only the test sources, generated shader arrays and Vulkan declarations. Keep it outside the checkout. It can be run directly on a Linux T4 machine with g++, libvulkan.so.1 and the NVIDIA EGL libraries. If you choose to run on an authenticated Colab account, first check usage and budget. Running the following command consumes compute units.

    colab run --gpu T4 ../dao-t4.py

The test selects the EGL implementation using a temporary Vulkan ICD manifest scoped to the child process. It fails if the renderer reports a different adapter or a software driver. Check for the three raster results and a successful process exit. Check account usage again after the runtime stops.
