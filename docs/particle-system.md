# GPU particle system

The simulation runs on the graphics queue using Vulkan 1.3 compute shaders. Particle state is stored in device-local ping-pong buffers. Each substep rebuilds a bounded linearized 3D grid, scans cell counts, sorts particle indices into cells, and evaluates spring-damper contacts against the 27 neighboring cells. The resulting state is rendered as instanced, camera-facing billboards.

The engine starts with 100,000 particles. An optional command-line argument selects 1,000–1,000,000 particles. Runtime controls are documented in the project README; the window title displays a smoothed compute time when the queue supports timestamp queries.

Build and run the standalone validation executable with:

```bash
cmake -S . -B build
cmake --build build
./build/headless_test 8000 build/shaders 300
```

The supplied validation output in `particle-system-validation.txt` records the results packaged with the original seminar materials; it is retained as historical reference and is not a result of the current build.
