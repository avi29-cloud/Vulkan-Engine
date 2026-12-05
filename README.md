# Vulkan Engine

A C++ Vulkan learning project following the [Vulkan Tutorial](https://vulkan-tutorial.com) by Alexander Overvoorde, extended with a GPU-computed particle simulation.

## Dependencies

- CMake 3.16 or newer
- A C++17 compiler
- Vulkan SDK, including `glslc`
- GLFW 3
- GLM

## Hardware and Vulkan requirements

The engine can run on different GPUs and operating systems, but a device must
provide a Vulkan 1.3 implementation with dynamic rendering, synchronization2,
and `shaderDemoteToHelperInvocation`. It must also have a queue family that
supports both graphics and compute, plus a presentation-capable swapchain for
the windowed application. The engine checks these requirements when selecting
a physical device and reports an error if no suitable device is found.

Install a Vulkan driver/loader appropriate for the target GPU and operating
system. NVIDIA, AMD, and Intel devices may work when their installed Vulkan
drivers expose the required features; support and performance vary by GPU,
driver, and available memory. On hybrid-graphics systems, the engine selects
the first suitable Vulkan device, which may be an integrated GPU. Select or
configure the preferred Vulkan device through the operating system or driver
settings if needed.

The default simulation uses 100,000 particles. You can lower the count on
devices with limited GPU memory or performance; the supported command-line
range is 1,000–1,000,000 particles.

## Build and run

Configure and build from the project root:

```bash
cmake -S . -B build
cmake --build build
./build/VulkanEngine
```

CMake compiles the GLSL files in `shaders/` to SPIR-V in the build directory. The executable loads those shaders and the model and texture from paths based on the project layout, so it can be launched from any working directory. To choose a particle count, pass a value from 1,000 to 1,000,000:

```bash
./build/VulkanEngine 200000
```

Press **P** to pause, **Q/A** to adjust stiffness, **W/S** to adjust damping, **E/D** to adjust gravity, and **R** to toggle the Viking room. The window title reports the particle count and average simulation time.

## Project layout

- `src/main.cpp` contains the Vulkan application.
- `include/` contains the particle system and header-only image and OBJ-loading libraries.
- `shaders/` contains the graphics and compute GLSL sources and precompiled SPIR-V files.
- `test/headless_test.cpp` validates particle simulation without opening a window.
- `resource files/objects/` contains the OBJ model.
- `resource files/textures/` contains the model texture and other image assets.
- `docs/` contains particle-system notes and the supplied validation report.

## Current features

- Creates a Vulkan instance and enables the validation layer in debug builds.
- Selects a device with graphics and presentation queues and swapchain support.
- Creates a swapchain, dynamic-rendering graphics pipeline, and depth buffer.
- Loads GLSL shaders as compiled SPIR-V at runtime.
- Uses staging buffers, uniform buffers, descriptor sets, and a sampled texture.
- Loads and deduplicates OBJ model vertices.
- Updates model, view, and projection matrices through uniform buffers.
- Simulates and renders particles entirely on the GPU using compute shaders and a bounded spatial grid.
- Builds `headless_test`, a standalone GPU correctness and synchronization validation executable.

Run the headless test on a Vulkan 1.3 device with the Khronos validation layer
installed. This test does not need a display or swapchain:

```bash
./build/headless_test 8000 build/shaders 300
```
