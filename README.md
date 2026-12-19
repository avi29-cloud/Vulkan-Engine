# Vulkan Engine

A real-time Vulkan renderer in C++20. It loads a textured glTF model, renders it with MSAA and mipmapped textures, and has a free-fly camera. It started from the [Vulkan Tutorial](https://vulkan-tutorial.com) by Alexander Overvoorde and has been extended with glTF loading, a camera, and RenderDoc support.

![Rendered model](docs/images/render.png)

## Features

**Core Vulkan setup**
- Vulkan instance with the Khronos validation layer and a debug messenger (Debug builds only)
- Window surface through GLFW, with queue-family selection for graphics and present
- Logical device and swapchain with surface format and present mode selection (mailbox preferred, FIFO fallback)
- Swapchain recreation on window resize and minimise

**Rendering**
- Render pass with MSAA color, depth, and resolve attachments, cpusing the highest sample count the GPU supports
- Graphics pipeline with dynamic viewport and scissor, a depth test, and SPIR-V shaders loaded at runtime
- Depth buffer with automatic format selection
- Per-frame model-view-projection matrices through uniform buffers (persistently mapped)
- Descriptor set layout, pool, and sets for the uniform buffer and texture sampler

**Assets**
- glTF/GLB loading with [fastgltf](https://github.com/spnda/fastgltf)
  - Walks the scene graph and bakes node transforms into the vertices
  - Reads positions, UVs, and indices (including non-indexed primitives)
  - Loads the base color texture from embedded or external image data, with a white fallback
- Texture decoding with stb_image
- Mipmap generation on the GPU with `vkCmdBlitImage`, with trilinear sampling
- Staging buffers for GPU-local vertex, index, and texture uploads
- Image layout transitions with pipeline barriers

**Camera and input**
- Free-fly camera with mouse look and WASD movement
- Space and Left Shift to move up and down, Esc to quit
- Frame-rate independent movement using delta time

**Tooling**
- CMake build that compiles GLSL to SPIR-V with `glslc`
- fastgltf fetched automatically with `FetchContent`
- RenderDoc support on Wayland: set `ENABLE_VULKAN_RENDERDOC_CAPTURE=1` to force X11 (XWayland), because RenderDoc does not support the Wayland surface extension

## Dependencies

- CMake 3.16 or newer
- A C++20 compiler
- Vulkan SDK, including `glslc`
- GLFW 3
- GLM
- Internet access on the first configure (fastgltf is downloaded)

stb_image is included in `include/`.

## Build and run

```bash
cmake -S . -B build
cmake --build build
./build/VulkanEngine
```

Shaders are compiled into the build directory. The model and texture paths come from the project layout, so you can launch the executable from any directory.

## Controls

| Key | Action |
|---|---|
| W / A / S / D | Move forward / left / back / right |
| Space / Left Shift | Move up / down |
| Mouse | Look around |
| Esc | Quit |

## Profiling with RenderDoc

A captured frame is a single render pass with one indexed draw call of 149,970 indices (about 50,000 triangles), resolved to a B8G8R8A8_SRGB swapchain image at 800x600.

```bash
ENABLE_VULKAN_RENDERDOC_CAPTURE=1 qrenderdoc
```

![RenderDoc capture](docs/images/renderdoc-capture.png)

## Project layout

- `src/main.cpp`: the Vulkan application
- `include/`: header-only libraries (stb_image)
- `shaders/`: GLSL sources, compiled to SPIR-V by CMake
- `resource files/objects/`: the glTF/GLB model
- `resource files/textures/`: image assets

## Known limitations

- Uses a single texture, taken from the first material, for the whole model
- Uses a classic render pass and framebuffers (Vulkan 1.0 API level), not dynamic rendering
- One frame in flight
- Back-face culling is disabled

## Roadmap

- Move to Vulkan 1.3 dynamic rendering and synchronization2
- Support multiple materials and textures
- PBR shading, shadow mapping, and deferred shading
- A compute pass and per-pass GPU timing

## Credits

- [Vulkan Tutorial](https://vulkan-tutorial.com) by Alexander Overvoorde
- Model: -[Pixellabs](https://pixabay.com/3d-models/undead-grim-reaper-dark-fantasy-glb-3417/)