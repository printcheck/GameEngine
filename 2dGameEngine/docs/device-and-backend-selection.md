# Device Class and Backend Selection

Companion to `gpu-binding-and-uniforms-plan.md`. That doc defines the resources, pools, shaders and pipelines. This one defines **the object that owns them (the `Device`), how a backend is chosen, and how startup, the frame loop and shutdown fit together.**

Assumptions: SDL3 for window and input, an OpenGL backend now (4.5 core), a Vulkan backend later, C++20.

---

## 1. What the Device is (and is not)

The `Device` is the engine's single entry point to the GPU. Everything below it is backend-specific; everything above it is backend-agnostic.

```
 App / Engine code  ──►  Device (interface)  ──►  GLDevice | VulkanDevice | NullDevice
                              │                        │
                              │                        ├── pools (buffers, shaders, pipelines, textures)
                              │                        ├── frame resources (ring allocator, fences, graveyard)
                              │                        ├── cached GL state / Vulkan objects
                              │                        └── SDL window + GL context (or VkInstance/swapchain)
                              ▼
                        Capabilities (read-only description of what this backend can do)
```

**The Device owns:** every GPU object (via pools), the frame loop machinery (fences, rings), the graphics context, and the capability description.

**The Device does not own:** the SDL window (the application does), scenes, materials, meshes, asset loading. Those are engine systems that *use* the device. If you find a "LoadMesh" on `Device`, it belongs in the asset layer.

---

## 2. Backend selection

### 2.1 Where the choice happens

Once, at startup, in a factory function. After that, the engine only holds `Device&`.

```cpp
enum class Backend : uint8_t { Auto, OpenGL, Vulkan, Null };

struct DeviceCreateInfo {
  Backend     backend          = Backend::Auto;
  SDL_Window* window           = nullptr;    // created by the app, with the right flags
  bool        enableValidation = false;      // GL: KHR_debug output; VK: validation layers
  bool        vsync            = true;
  uint32_t    framesInFlight   = 2;
};

struct DeviceCreateResult {
  std::unique_ptr<Device> device;            // null on failure
  Backend                 chosen = Backend::Auto;
  std::string             error;             // human readable reason on failure
};

bool                 IsBackendCompiledIn(Backend);
std::vector<Backend> CandidateBackends(Backend requested);    // Auto -> ordered preference list
SDL_WindowFlags      PrepareWindowForBackend(Backend);        // sets SDL_GL attributes, returns flags
DeviceCreateResult   CreateDevice(const DeviceCreateInfo&);
```

### 2.2 The catch: the window depends on the backend

In SDL, an OpenGL window and a Vulkan window are created with different flags (`SDL_WINDOW_OPENGL` vs `SDL_WINDOW_VULKAN`), and the flags cannot be changed afterwards. For OpenGL you must also set the context attributes **before** creating the window. That means the backend has to be decided *before* the device exists, and a fallback means **destroying the window and creating a new one**.

So the sequence is a small loop in the application, not inside the device:

```
for each candidate backend b (in preference order):
    flags  = PrepareWindowForBackend(b)      // GL: SDL_GL_SetAttribute(major 4, minor 5, core, debug flag)
    window = SDL_CreateWindow(..., flags)
    result = CreateDevice({ b, window, ... })
    if result.device: break
    log(result.error); SDL_DestroyWindow(window)
```

With only the GL backend this loop runs once. It earns its keep when Vulkan arrives.

### 2.3 What decides the preference list

| Source | Use |
|---|---|
| Hard-coded `Backend::OpenGL` | Fine today |
| Config file / `--backend=vulkan` | Testing both backends, bug reproduction |
| `Auto` | `CandidateBackends(Auto)` returns e.g. `{Vulkan, OpenGL}` filtered by `IsBackendCompiledIn` |
| `Backend::Null` | Headless runs, unit tests, CI (see section 7) |

### 2.4 Compile-time availability

Backends are separate libraries; the factory only knows which are built.

```
engine/
  gfx/            Handle.h, Pool.h, Descs.h, Device.h, CommandList.h, Capabilities.h, DeviceFactory.cpp
  gfx_gl/         GLDevice.*, GLTypes.h, GLStateCache.*, GLCommandList.*     <- only place that includes glad
  gfx_vk/         (later)
  gfx_null/       NullDevice.*
```

Each backend library exposes **one free function**, declared in a small header the factory includes. The factory never includes `GLDevice.h`, so GL headers cannot leak into `gfx/`:

```cpp
// gfx/BackendEntryPoints.h
std::unique_ptr<Device> CreateGLDevice  (const DeviceCreateInfo&, std::string& error);
std::unique_ptr<Device> CreateVKDevice  (const DeviceCreateInfo&, std::string& error);
std::unique_ptr<Device> CreateNullDevice(const DeviceCreateInfo&, std::string& error);

// gfx/DeviceFactory.cpp
DeviceCreateResult CreateDevice(const DeviceCreateInfo& info) {
  DeviceCreateResult r;  r.chosen = info.backend;
  switch (info.backend) {
#if ENGINE_HAS_GL
    case Backend::OpenGL: r.device = CreateGLDevice(info, r.error);   break;
#endif
#if ENGINE_HAS_VULKAN
    case Backend::Vulkan: r.device = CreateVKDevice(info, r.error);   break;
#endif
    case Backend::Null:   r.device = CreateNullDevice(info, r.error); break;
    default:              r.error = "backend not compiled in";
  }
  return r;
}
```

CMake sketch:

```cmake
option(ENGINE_BACKEND_GL     "Build OpenGL backend" ON)
option(ENGINE_BACKEND_VULKAN "Build Vulkan backend" OFF)

add_library(gfx STATIC gfx/DeviceFactory.cpp ...)
if(ENGINE_BACKEND_GL)
  add_library(gfx_gl STATIC gfx_gl/GLDevice.cpp ...)
  target_link_libraries(gfx_gl PUBLIC gfx PRIVATE glad SDL3::SDL3)
  target_link_libraries(gfx PUBLIC gfx_gl)               # or link in the executable
  target_compile_definitions(gfx PRIVATE ENGINE_HAS_GL=1)
endif()
```

(Mind static-library link order, or link the backends into the executable directly.)

### 2.4 Options compared

| Question | Option | Pros | Cons |
|---|---|---|---|
| **When is the backend chosen?** | Runtime enum + factory (recommended) | Switch with a flag, easy to test both, fallback possible | Every backend compiled in; tiny virtual call cost |
| | Compile time (one `Device` class per build) | Zero dispatch, simplest | One build per backend, no fallback |
| **Who creates the window?** | App, using `PrepareWindowForBackend` (recommended) | Device doesn't own platform objects, easy to have several windows later | Backend choice leaks into window creation (one function) |
| | Device creates its own window | Simplest call site | Couples device to windowing; fallback and tests are awkward |
| **How are failures reported?** | `DeviceCreateResult` with error string (recommended) | No exceptions, fallback loop is trivial, the reason is logged | Caller must check |
| | Exceptions from constructors | Compact | Hard to combine with a fallback loop; many engines disable exceptions |
| | Assert / abort | Fastest to write | No fallback, poor user experience |

---

## 3. The `Device` interface

Three groups: resources, frame control, queries. Keep it small.

```cpp
class Device {
public:
  virtual ~Device() = default;
  Device(const Device&) = delete;
  Device& operator=(const Device&) = delete;

  // ---- resources (public, non-virtual: validate once, then call the backend) ----
  BufferHandle   CreateBuffer  (const BufferDesc&,   const void* initialData = nullptr);
  void           DestroyBuffer (BufferHandle);
  TextureHandle  CreateTexture (const TextureDesc&,  const void* initialData = nullptr);
  void           DestroyTexture(TextureHandle);
  ShaderHandle   CreateShader  (const ShaderDesc&);
  void           DestroyShader (ShaderHandle);
  PipelineHandle CreatePipeline(const PipelineDesc&);
  void           DestroyPipeline(PipelineHandle);

  // ---- frame control (virtual) ----
  virtual CommandList&    BeginFrame() = 0;      // wait on frame N-2's fence, reset ring, release graveyard
  virtual void            EndFrame()   = 0;      // submit, present, signal this frame's fence
  virtual TextureHandle   GetBackbuffer() = 0;   // render-pass target for "draw to screen"
  virtual FrameAllocator& GetFrameAllocator() = 0;
  virtual void            OnResize(uint32_t pixelWidth, uint32_t pixelHeight) = 0;
  virtual void            WaitIdle() = 0;        // before shutdown or swapchain recreation

  // ---- queries ----
  virtual const Capabilities& GetCaps() const = 0;
  virtual Backend             GetBackend() const = 0;
  virtual void*               GetMappedPtr(BufferHandle) = 0;   // null if not mappable

protected:
  Device() = default;

  virtual BufferHandle   DoCreateBuffer  (const BufferDesc&,   const void*) = 0;
  virtual void           DoDestroyBuffer (BufferHandle) = 0;
  // ... one Do* per resource function
};
```

### 3.1 Why the resource functions are split into public non-virtual plus protected virtual

This is the "non-virtual interface" idiom. The base class does the checks that every backend needs, once:

```cpp
BufferHandle Device::CreateBuffer(const BufferDesc& d, const void* init) {
  assert(d.size > 0 && "empty buffer");
  assert(d.usage != BufferUsage::None && "buffer has no usage");
  assert(!(d.memory != MemoryType::DeviceLocal && init) && "initial data only for DeviceLocal via staging");
  // central place for logging, resource counters, debug name copy
  return DoCreateBuffer(d, init);
}
```

| | NVI (recommended for resources) | Plain pure virtuals |
|---|---|---|
| Validation | Written once, every backend gets it | Duplicated in each backend, drifts |
| Logging / stats | One place | Duplicated |
| Boilerplate | Two declarations per function | One |
| Per-call cost | One extra (inlinable) call | None |

Use NVI for creation and destruction (cold paths). Do **not** do it for per-draw `CommandList` calls.

### 3.2 `Device` vs `CommandList`

`CommandList` (the draw/copy/barrier interface from the plan doc) is a separate abstract class. `BeginFrame()` hands you the frame's list.

| | One fat `Device` with draw calls | `Device` + `CommandList` (recommended) |
|---|---|---|
| Maps to Vulkan/D3D12 | Poorly (they record into command buffers) | Directly |
| Multithreaded recording later | Hard | Natural: one list per thread |
| GL implementation | Direct GL calls | A `GLCommandList` that issues GL calls immediately |

In GL the "command list" is just a thin object that calls GL straight away. That is fine; the point is that your engine code is already written against the recorded-list shape.

### 3.3 The backbuffer

Rendering to the screen should look like rendering to any texture:

```cpp
cmd.BeginRenderPass({ .colors = {{ device.GetBackbuffer(), LoadOp::Clear, StoreOp::Store, {0,0,0,1} }}, ... });
```

- GL: `GetBackbuffer()` returns a handle to a pool entry marked "default framebuffer" (FBO 0).
- Vulkan: it returns a handle for the current swapchain image.

Engine code never needs to know the difference.

---

## 4. Inside a backend: `GLDevice`

### 4.1 Construction: two-phase, with a private constructor

C++ constructors cannot return "failed" without exceptions, and context creation can fail in many ways. Use a static factory plus an `Init` that returns `bool`:

```cpp
class GLDevice final : public Device {
public:
  static std::unique_ptr<GLDevice> Create(const DeviceCreateInfo&, std::string& error);
  ~GLDevice() override;                      // calls Shutdown()
  // overrides ...
private:
  GLDevice() = default;
  bool Init(const DeviceCreateInfo&, std::string& error);
  void Shutdown();                           // idempotent, safe after partial Init
  // ...
};

std::unique_ptr<Device> CreateGLDevice(const DeviceCreateInfo& info, std::string& err) {
  return GLDevice::Create(info, err);        // returns nullptr on failure
}
```

### 4.2 Members, in the order they are conceptually created

```cpp
// platform
SDL_Window*   m_Window  = nullptr;   // not owned
SDL_GLContext m_Context = nullptr;   // owned, destroyed LAST
uint32_t      m_BackbufferW = 0, m_BackbufferH = 0;

// description
Capabilities  m_Caps;
Backend       m_Backend = Backend::OpenGL;

// resources
Pool<GLBuffer,   BufferTag>   m_Buffers;
Pool<GLTexture,  TextureTag>  m_Textures;
Pool<GLShader,   ShaderTag>   m_Shaders;
Pool<GLPipeline, PipelineTag> m_Pipelines;
TextureHandle m_Backbuffer;

// per-frame machinery
struct FrameResources {
  GLsync                 fence = nullptr;
  FrameAllocator         ring;
  std::vector<GLBuffer>   bufferGraveyard;
  std::vector<GLShader>   shaderGraveyard;
  std::vector<GLPipeline> pipelineGraveyard;
};
FrameResources m_Frames[kMaxFramesInFlight];
uint32_t       m_FrameIndex = 0;

// recording / state
GLStateCache  m_State;               // currently bound program, VAO, raster/blend/depth state
GLCommandList m_Cmd{ *this };
```

### 4.3 `Init` steps, in order

1. Read `info.window`; `m_Context = SDL_GL_CreateContext(window)`. On failure, put `SDL_GetError()` in `error` and return false.
2. `SDL_GL_MakeCurrent(window, m_Context)`; `SDL_GL_SetSwapInterval(info.vsync ? 1 : 0)`.
3. Load GL function pointers with your loader using `SDL_GL_GetProcAddress`.
4. Verify the version (`GL_MAJOR_VERSION`, `GL_MINOR_VERSION`) against your minimum. Fail with a readable message if lower.
5. If `enableValidation`: enable `GL_DEBUG_OUTPUT`, install `glDebugMessageCallback`, (optionally `GL_DEBUG_OUTPUT_SYNCHRONOUS` so the breakpoint is at the offending call).
6. Fill `m_Caps` from `glGetIntegerv` (offset alignments, max block sizes) and extension checks (`ARB_bindless_texture`).
7. Create the frame rings (persistently mapped Upload buffers) and the backbuffer pool entry.
8. Set the initial viewport size from `SDL_GetWindowSizeInPixels`.

Any failure after step 1 must release what was already created (this is why `Shutdown` is written to be safe after a partial `Init`).

### 4.4 Shutdown order (this is where GL engines crash)

GL objects can only be deleted while the context is alive, and the context must be current on the calling thread.

```
Shutdown():
  1. WaitIdle()                                   // glFinish or wait on the outstanding fences
  2. delete every fence (glDeleteSync)
  3. flush all graveyards
  4. m_Buffers.ForEach(...)  glDeleteBuffers      // delete everything still alive
     m_Textures / m_Shaders / m_Pipelines the same; in debug builds, log each as a LEAK
  5. destroy the ring buffers
  6. SDL_GL_DestroyContext(m_Context)             // last (SDL2: SDL_GL_DeleteContext)
```

Because backend structs such as `GLShader` are plain data with no destructors, destroying the pools afterwards makes no GL calls, so member destruction order cannot crash. This is another benefit of keeping backend structs POD and doing all deletion in the device.

---

## 5. Frame loop and who talks to whom

```
 App                    Device (GLDevice)                         Driver / GPU
  │  BeginFrame()           │                                          │
  │────────────────────────►│ wait fence[N-2]  ──────────────────────► │ (block only if GPU is behind)
  │                         │ ring[N].Reset(); free graveyard[N]       │
  │◄──── CommandList& ──────│                                          │
  │  cmd.BeginRenderPass()  │                                          │
  │  cmd.SetPipeline(h)  ──►│ lookup pool, diff state, gl* calls ────► │
  │  cmd.DrawIndexed(...) ─►│ gl* call ───────────────────────────────►│
  │  cmd.EndRenderPass()    │                                          │
  │  EndFrame()             │                                          │
  │────────────────────────►│ fence[N] = glFenceSync ────────────────► │
  │                         │ SDL_GL_SwapWindow(window) ─────────────► │ present
  │                         │ m_FrameIndex = (N+1) % framesInFlight    │
```

Communication directions, summarised:

| Direction | Mechanism |
|---|---|
| Engine to device | Public `Device` methods and the `CommandList` it hands out |
| Device to engine | Return values: handles (invalid on failure), `Capabilities`, mapped pointers |
| Device to driver | `gl*` / `vk*` calls |
| Device to SDL | Context creation/destruction, `SDL_GL_SwapWindow`, size query, proc-address loader |
| App to device | `OnResize` from the event loop; `WaitIdle` at shutdown |

Rules:
- **Single owner thread.** Every device call comes from the thread that owns the GL context. Vulkan relaxes this later; design the API so only recording (`CommandList`) would ever be multithreaded.
- **Pass `Device&` into the systems that need it** (constructor injection). No global `GetDevice()`.
- **Handles belong to one device.** Using a handle from another device is a bug; debug builds can embed a device ID in the handle.

### 5.1 Resize

SDL reports pixel-size changes as events. The app forwards them: `device.OnResize(w, h)`. In GL this updates the cached viewport size and backbuffer description (the default framebuffer resizes itself). In Vulkan it will `WaitIdle` and recreate the swapchain. Use the **pixel** size (`SDL_GetWindowSizeInPixels`), not the window size, to be correct on high-DPI displays.

---

## 6. End-to-end `main` (outline)

```cpp
int main(int argc, char** argv) {
  EngineConfig cfg = LoadConfig(argc, argv);          // backend, size, vsync, validation
  SDL_Init(SDL_INIT_VIDEO);

  SDL_Window*        window = nullptr;
  DeviceCreateResult dev;
  for (Backend b : CandidateBackends(cfg.backend)) {
    SDL_WindowFlags flags = PrepareWindowForBackend(b) | SDL_WINDOW_RESIZABLE;
    window = SDL_CreateWindow("Engine", cfg.width, cfg.height, flags);
    if (!window) { Log(SDL_GetError()); continue; }
    dev = CreateDevice({ b, window, cfg.validation, cfg.vsync, 2 });
    if (dev.device) break;
    Log(dev.error);
    SDL_DestroyWindow(window);  window = nullptr;
  }
  if (!dev.device) return Fatal("no usable graphics backend");

  {
    Device& device = *dev.device;
    Renderer     renderer(device);        // creates pipelines, buffers via the device
    AssetManager assets(device);

    while (running) {
      PumpEvents();                       // on resize: device.OnResize(pw, ph)
      CommandList& cmd = device.BeginFrame();
      renderer.Render(cmd, scene);
      device.EndFrame();
    }
    device.WaitIdle();
  }                                       // renderer + assets destroyed here: they release their handles

  dev.device.reset();                     // device destroyed (deletes leftovers, context)
  SDL_DestroyWindow(window);
  SDL_Quit();
}
```

Lifetime order: SDL init, window, device, systems that use the device. Shutdown is the reverse. Systems must release their handles **before** the device goes away.

---

## 7. A `NullDevice`

A backend that implements every call as a no-op (pools still work, so handles behave correctly; `Draw*` does nothing).

Why it's worth the small effort:
- Unit-test renderer, asset manager and handle logic with no window or GPU.
- Run in CI.
- Proves the interface does not secretly depend on GL: if `Renderer` works against `NullDevice`, the abstraction holds.
- Selected with `Backend::Null`, so it exercises the same selection path.

---

## 8. Pitfalls

- Creating the SDL window **before** setting the GL attributes (the context request is silently ignored or fails).
- Assuming a fallback can reuse the same window (it cannot; flags are fixed at creation).
- Deleting GL objects after `SDL_GL_DestroyContext`, or from a thread without the context current.
- Letting engine code include `GLDevice.h` or glad (the abstraction leaks and the second backend becomes a refactor).
- Holding handles in static or global objects that outlive the device.
- Calling device methods from a worker thread.
- Forgetting `WaitIdle()` before shutdown (persistent-mapped memory freed while the GPU still reads it).
- Using window size instead of pixel size for the viewport on high-DPI screens.
- Putting scene or asset logic on `Device`.

---

## 9. Build order

1. `Handle`, `Pool` with unit tests (no GPU).
2. `Device`, `CommandList`, `Capabilities`, `DeviceCreateInfo` headers, **and `NullDevice`**. Write a test that creates and destroys resources through it.
3. Factory, `CandidateBackends`, `PrepareWindowForBackend`, the startup loop in `main`.
4. `GLDevice::Init`/`Shutdown` only: context, loader, version check, caps, debug callback, clear the screen with `BeginFrame`/`EndFrame`. Confirm shutdown is clean with validation on.
5. Frame resources: fences, ring, graveyard.
6. Shaders and pipelines (see the other doc), then buffers, then a triangle.
7. Resize handling.
8. Vulkan backend (later): a second `CreateVKDevice`, a new window flag, nothing else in the engine changes.

---

## 10. References

(Titles from memory; search rather than trusting exact URLs.)

- **SDL3 wiki**: `SDL_GL_SetAttribute`, `SDL_GL_CreateContext`, `SDL_GL_SwapWindow`, `SDL_GL_GetProcAddress`, `SDL_GL_DestroyContext`, `SDL_Vulkan_*` (surface creation, instance extensions), `SDL_GetWindowSizeInPixels`.
- **bgfx**: `bgfx::Init` with `RendererType::Count` for automatic backend selection, and its renderer-context classes: a mature example of the factory-plus-backends shape.
- **sokol_gfx**: small, readable source with GL / D3D11 / Metal backends selected at compile time; good for seeing pools and per-backend code organised.
- **Diligent Engine**: `CreateDeviceAndContexts` and per-backend factories; the "device vs device context" split mirrors `Device` vs `CommandList`.
- **Herb Sutter, "Virtuality"** (C/C++ Users Journal, 2001): the non-virtual interface idiom.
- **OpenGL Wiki**: "OpenGL Context", "Debug Output", "OpenGL Loading Library".
- **LearnOpenGL**, the SDL/GLFW window and context chapters (for the GL-specific startup).

---

## 11. Decisions for you

1. Minimum GL version to *require* (4.5 or 4.6)? This sets the `Init` check.
2. Do you want `NullDevice` now? (Recommended: it costs little and gives you a test harness.)
3. Config source for the backend: hard-coded, command line, or a config file?
4. NVI for resource creation, or plain pure virtuals?
5. Keep `CommandList` virtual for now, or make it a concrete per-backend class selected at compile time after profiling?
