# Renderer Plan: OpenGL now, Vulkan later, no abstraction refactor

You write the code. This document gives you the order of work, the SDL3 / GL / Vulkan types involved, the prototypes to aim for, and the trade-offs at each decision.

**Goal:** get a triangle on screen in OpenGL using an API shaped like Vulkan, so adding a Vulkan backend later means writing a new backend and nothing above it changes.

---

## Contents

1. [Part 1: Fix what you have](#part-1-fix-what-you-have)
2. [Part 2: The core idea](#part-2-the-core-idea)
3. [Part 3: The API surface (descriptors, handles, commands)](#part-3-the-api-surface)
4. [Part 4: How each concept maps to GL and Vulkan](#part-4-how-each-concept-maps-to-gl-and-vulkan)
5. [Part 5: Design decisions with pros and cons](#part-5-design-decisions-with-pros-and-cons)
6. [Part 6: Folder layout](#part-6-folder-layout)
7. [Part 7: Milestones](#part-7-milestones)
8. [Part 8: Vulkan-readiness checklist](#part-8-vulkan-readiness-checklist)
9. [References](#references)

---

## Part 1: Fix what you have

Do these first. Most of Part 2 onward assumes they are done, and they are small.

### 1.1 `RendererCore::Create`

| # | Fix | Why |
|---|-----|-----|
| 1 | Call `SDL_GL_SetAttribute` for version, profile, depth size and debug flag **before** `SDL_CreateWindow` | The pixel format is chosen at window creation. Without a request you get a driver-chosen context. |
| 2 | `glEnable(GL_DEPTH_TEST)` (or leave it to the pipeline state later) | You clear a depth buffer that never participates. |
| 3 | Remove global `glEnable(GL_BLEND)` | Blend should be per-pipeline state (see 5.5). |
| 4 | Use `m_viewport.x/y` in `glViewport`, delete the unused `int x, y` | Dead state and warnings. |
| 5 | Destroy the context on failure paths and add `Destroy()` | You leak the context if `MakeCurrent` or GLAD fails. |
| 6 | Feed `Resize` from `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` | `RESIZED` is in window units, wrong on high-DPI. |
| 7 | `SDL_GL_SetSwapInterval(1)` and check the result | Otherwise swap behaviour is driver-default. |
| 8 | Register `glDebugMessageCallback` with `GL_DEBUG_OUTPUT_SYNCHRONOUS` | The driver tells you what you did wrong. Biggest learning win. |

**SDL3 types and prototypes involved:**

```cpp
bool SDL_GL_SetAttribute(SDL_GLAttr attr, int value);
//   SDL_GL_CONTEXT_MAJOR_VERSION, SDL_GL_CONTEXT_MINOR_VERSION,
//   SDL_GL_CONTEXT_PROFILE_MASK (= SDL_GL_CONTEXT_PROFILE_CORE),
//   SDL_GL_DEPTH_SIZE, SDL_GL_CONTEXT_FLAGS (SDL_GL_CONTEXT_DEBUG_FLAG)
SDL_Window*   SDL_CreateWindow(const char* title, int w, int h, SDL_WindowFlags flags); // SDL_WINDOW_OPENGL
SDL_GLContext SDL_GL_CreateContext(SDL_Window* window);   // also makes it current
bool          SDL_GL_DestroyContext(SDL_GLContext context);
bool          SDL_GL_SetSwapInterval(int interval);
bool          SDL_GetWindowSizeInPixels(SDL_Window* window, int* w, int* h);
```

**Debug callback prototype (GL 4.3+ / KHR_debug):**

```cpp
void GLAPIENTRY GlDebugCallback(GLenum source, GLenum type, GLuint id,
                                GLenum severity, GLsizei length,
                                const GLchar* message, const void* userParam);
```

### 1.2 `Shader`

Fix order:

1. Remove the duplicated block (redefinition error if it is really in the file twice).
2. Add `GLuint m_id = 0;` default initializer.
3. Replace the two `case`s with a helper `GLenum ToGLEnum(OGLShader)` returning `0` for unknown.
4. After compile, **read `status`**. On failure: query `GL_INFO_LOG_LENGTH`, size the buffer from it, print the log, `glDeleteShader`, return failure.
5. Add a `default` path so every code path returns.
6. Change `!m_id == 0` to `m_id != 0`.
7. `= delete` the copy constructor and copy assignment, add move assignment (delete the current id, steal the other's, zero it, self-assignment guard).
8. Pick one call style (`glX`, not `glad_glX`).

**Error-return options:**

| Option | Pros | Cons |
|--------|------|------|
| `std::optional<Shader>` + log printed inside | Lightest. Easy to check. | Caller never sees the log. |
| `std::expected<Shader, std::string>` (C++23) | Log travels with the failure. Clean call sites. | Needs C++23 (check your compiler). |
| `bool Create(Shader& out, ...)` + log out-param | Works on any standard. | Out-params are clunkier, and a half-built `Shader` exists on failure. |

For a learning project, `std::expected` is the nicest if your toolchain has it, otherwise `optional` plus printing the log inside `Create`.

**Prototypes:**

```cpp
static GLenum ToGLEnum(OGLShader stage);                    // 0 = unknown
static std::expected<Shader, std::string> Create(OGLShader stage, const char* source);
Shader(Shader&&) noexcept;
Shader& operator=(Shader&&) noexcept;
Shader(const Shader&) = delete;
Shader& operator=(const Shader&) = delete;
```

> Note: In Part 3 this class turns into a private implementation detail of the GL backend. The fixes still matter because you will use it in milestones 2 and 3.

---

## Part 2: The core idea

The reason GL → Vulkan normally forces a rewrite is that GL's *natural* API is a **global state machine** (`glEnable`, `glUseProgram`, `glUniform1f`, `glBindTexture`) while Vulkan's is **explicit objects plus recorded commands**. If your renderer's public API looks like GL, every caller is written in GL's style and must change.

So invert it: **design the public API in Vulkan's shape, and make GL the thing that pretends.** GL can emulate a Vulkan-shaped API easily. Vulkan cannot emulate a GL-shaped one without heavy state tracking.

Three rules do most of the work:

1. **Handles, not API objects.** Public code never sees `GLuint`, `VkBuffer` or `SDL_GPUBuffer*`. It sees `BufferHandle`, a small POD (index + generation).
2. **Descriptors, not calls.** Resources are created by filling a plain struct (`BufferDesc`, `PipelineDesc`) and passing it to `Device::Create*`. Pipelines bake all state in one immutable object, as Vulkan does.
3. **Commands, not immediate state.** Drawing happens inside a `CommandList` between `BeginRenderPass` and `EndRenderPass`. No global `glEnable`.

This is the same layering used by WebGPU, bgfx, Diligent, and SDL3's own GPU API, so there is plenty of prior art to read.

```
 Game / Scene code
        │   (only handles, descriptors, command calls)
        ▼
 ┌─────────────────────────────┐
 │  Renderer API (headers)     │   Device, CommandList, *Desc, *Handle
 └─────────────┬───────────────┘
        selected at build time (or runtime)
      ┌────────┴─────────┐
      ▼                  ▼
  GL backend         Vulkan backend
  (GLuint, VAO,      (VkBuffer, VkPipeline,
   FBO, state cache)  VkDescriptorSet, VkCommandBuffer)
```

Your existing SDL3 GPU project already follows this idea (the `Device` wrapper, generational handles, a GPU asset manager). The new renderer can reuse the same handle pool pattern, so you are not designing it from scratch.

---

## Part 3: The API surface

Keep this small. Everything here is a prototype for you to flesh out, not finished code.

### 3.1 Handles

```cpp
template <typename Tag>
struct Handle {
    uint32_t index      = 0;
    uint32_t generation = 0;
    bool IsValid() const { return generation != 0; }
    bool operator==(const Handle&) const = default;
};

using BufferHandle          = Handle<struct BufferTag>;
using TextureHandle         = Handle<struct TextureTag>;
using ShaderHandle          = Handle<struct ShaderTag>;
using PipelineHandle        = Handle<struct PipelineTag>;
using BindGroupLayoutHandle = Handle<struct BindGroupLayoutTag>;
using BindGroupHandle       = Handle<struct BindGroupTag>;
```

Each backend owns a pool (`Pool<GLBuffer>`, `Pool<VkBufferEntry>`) that resolves a handle to the native object. Generation counters catch use-after-destroy.

### 3.2 Descriptors

```cpp
enum class BufferUsage : uint32_t {
    Vertex = 1, Index = 2, Uniform = 4, Storage = 8, CopySrc = 16, CopyDst = 32
};   // bit flags, define operator| for them

enum class MemoryAccess { GpuOnly, CpuToGpu, GpuToCpu };

struct BufferDesc {
    uint64_t     size   = 0;
    BufferUsage  usage  = BufferUsage::Vertex;
    MemoryAccess access = MemoryAccess::GpuOnly;
    const char*  debugName = nullptr;
};

enum class Format { R32G32_Float, R32G32B32_Float, R32G32B32A32_Float,
                    R8G8B8A8_Unorm, D24S8, D32_Float /* ... */ };

struct VertexBindingDesc  { uint32_t binding; uint32_t stride; bool perInstance; };
struct VertexAttribDesc   { uint32_t location; uint32_t binding; Format format; uint32_t offset; };

struct RasterDesc  { CullMode cull; FrontFace front; PolygonMode mode; };
struct DepthDesc   { bool test; bool write; CompareOp op; };
struct BlendDesc   { bool enable; BlendFactor srcColor, dstColor, srcAlpha, dstAlpha; BlendOp colorOp, alphaOp; };

struct PipelineDesc {
    ShaderHandle vertex, fragment;
    VertexBindingDesc bindings[4];  uint32_t bindingCount = 0;
    VertexAttribDesc  attribs[16];  uint32_t attribCount  = 0;
    Topology   topology = Topology::TriangleList;
    RasterDesc raster;
    DepthDesc  depth;
    BlendDesc  blend[4];            // per color attachment
    Format     colorFormats[4];  uint32_t colorCount = 1;
    Format     depthFormat = Format::D32_Float;
    BindGroupLayoutHandle bindGroupLayouts[4];  uint32_t layoutCount = 0;
};
```

Use fixed-size arrays inside descriptors. They are trivially copyable and need no allocation, and the numbers (4 bindings, 16 attributes) are the real Vulkan-ish limits you care about early.

### 3.3 Binding resources: the "bind group" idea

This is the piece that hides Vulkan descriptor sets. It is the concept that WebGPU calls a *bind group*.

```cpp
enum class BindingType { UniformBuffer, StorageBuffer, SampledTexture, Sampler };

struct BindGroupLayoutEntry { uint32_t binding; BindingType type; OGLShaderFlags stages; };
struct BindGroupLayoutDesc  { BindGroupLayoutEntry entries[8]; uint32_t entryCount; };

struct BindGroupEntry {
    uint32_t      binding;
    BufferHandle  buffer;   uint64_t offset = 0, size = 0;   // for buffer bindings
    TextureHandle texture;                                    // for texture bindings
};
struct BindGroupDesc {
    BindGroupLayoutHandle layout;
    BindGroupEntry entries[8];  uint32_t entryCount;
};
```

Group by update frequency, as Vulkan guidance recommends:

| Set | Contents | Changes |
|-----|----------|---------|
| 0 | Camera, time, lights | Once per frame |
| 1 | Material (textures, params) | Per material |
| 2 | Object transform | Per draw |

### 3.4 The device and command list

```cpp
struct RenderPassDesc {
    TextureHandle colorTarget;     // invalid handle = swapchain image
    TextureHandle depthTarget;
    LoadOp  colorLoad = LoadOp::Clear;   StoreOp colorStore = StoreOp::Store;
    float   clearColor[4] = {0.1f, 0.1f, 0.1f, 1.0f};
    LoadOp  depthLoad = LoadOp::Clear;   float clearDepth = 1.0f;
};

class CommandList {
public:
    void BeginRenderPass(const RenderPassDesc&);
    void EndRenderPass();
    void BindPipeline(PipelineHandle);
    void BindVertexBuffer(uint32_t slot, BufferHandle, uint64_t offset = 0);
    void BindIndexBuffer(BufferHandle, IndexType, uint64_t offset = 0);
    void SetBindGroup(uint32_t set, BindGroupHandle,
                      const uint32_t* dynamicOffsets = nullptr, uint32_t dynamicCount = 0);
    void SetViewport(float x, float y, float w, float h);
    void SetScissor(int x, int y, int w, int h);
    void Draw(uint32_t vertexCount, uint32_t instanceCount = 1,
              uint32_t firstVertex = 0, uint32_t firstInstance = 0);
    void DrawIndexed(uint32_t indexCount, uint32_t instanceCount = 1,
                     uint32_t firstIndex = 0, int32_t vertexOffset = 0, uint32_t firstInstance = 0);
};

class Device {
public:
    // lifetime
    bool Create(Window&);   void Destroy();
    // resources
    BufferHandle          CreateBuffer(const BufferDesc&);
    ShaderHandle          CreateShader(OGLShader, const void* code, size_t size);
    PipelineHandle        CreatePipeline(const PipelineDesc&);
    BindGroupLayoutHandle CreateBindGroupLayout(const BindGroupLayoutDesc&);
    BindGroupHandle       CreateBindGroup(const BindGroupDesc&);
    void Destroy(BufferHandle);  /* + one per handle type */
    // data
    void UploadBuffer(BufferHandle, uint64_t offset, const void* data, uint64_t size);
    // frame
    CommandList& BeginFrame();    // acquires the swapchain image
    void         EndFrame();      // submits and presents
    void         Resize(int pixelW, int pixelH);
};
```

`Device` here is what your current `RendererCore` becomes, specifically the GL backend's implementation of it.

---

## Part 4: How each concept maps to GL and Vulkan

This table is the heart of the plan. Every row is a place where "just write GL" would have leaked into your API.

| Concept | OpenGL backend | Vulkan backend |
|---------|----------------|----------------|
| `BufferHandle` | `glCreateBuffers` + `glNamedBufferStorage` (4.5) | `VkBuffer` + `VkDeviceMemory` (use VMA) |
| `UploadBuffer` | `glNamedBufferSubData` | Staging buffer, `vkCmdCopyBuffer`, barrier |
| `ShaderHandle` | Compiled shader object, held until link | `VkShaderModule` |
| `PipelineHandle` | Link a program, create a VAO from the vertex descs, store raster/depth/blend state in a struct | `VkPipeline` (all state baked), `VkPipelineLayout` |
| Vertex layout | `glVertexArrayAttribFormat`, `glVertexArrayAttribBinding`, `glVertexArrayBindingDivisor` | `VkVertexInputBindingDescription` + `VkVertexInputAttributeDescription` (nearly identical to your descs) |
| `BindGroupLayout` / `BindGroup` | A table `(set, binding) → flat GL binding index`; the group stores (type, buffer, offset, size) | `VkDescriptorSetLayout`, `VkDescriptorSet` from a pool |
| `SetBindGroup` | Loop entries: `glBindBufferRange(GL_UNIFORM_BUFFER, flat, ...)`, `glBindTextureUnit(flat, tex)` | `vkCmdBindDescriptorSets` |
| `BindPipeline` | `glUseProgram`, `glBindVertexArray`, apply state **diffed against a cache** | `vkCmdBindPipeline` |
| `BeginRenderPass` | Bind an FBO (or default framebuffer), `glClearNamedFramebuffer*` for load ops | `vkCmdBeginRendering` (1.3) or render pass + framebuffer |
| `Draw*` | `glDrawArraysInstancedBaseInstance`, `glDrawElementsInstancedBaseVertexBaseInstance` | `vkCmdDraw`, `vkCmdDrawIndexed` |
| `BeginFrame` / `EndFrame` | Nothing to acquire. `SDL_GL_SwapWindow` | `vkAcquireNextImageKHR`, submit, `vkQueuePresentKHR`, fences and semaphores for frames in flight |
| `Destroy(handle)` | Queue, delete at frame boundary | Queue, delete after the GPU is done with the frame (hard requirement) |
| Window creation | `SDL_WINDOW_OPENGL` + GL attributes | `SDL_WINDOW_VULKAN` + `SDL_Vulkan_*` |

### Things GL does differently that you must absorb in the GL backend

- **Clip space.** Vulkan: Y down, depth 0..1. GL: Y up, depth −1..1. Call `glClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE)` (4.5) so GL behaves like Vulkan, and your projection matrices and shaders are written once.
- **Texture origin.** Vulkan's is top-left. GL's is bottom-left when loading images. Decide a convention at the asset-loading layer and stick to it.
- **Winding and culling.** With the clip-control change above, front-face winding then matches Vulkan's convention. Test it with a single triangle first.
- **Push constants.** Vulkan has them, GL does not. Emulate with a small UBO updated per draw. Leave it out of the API until you need it.
- **Uniforms by name.** `glUniform*` and `glGetUniformLocation` do not exist in Vulkan. Use **uniform blocks only**, with explicit `binding`.

### SDL3 Vulkan entry points (for later, but they affect window creation now)

```cpp
// Window must be created with SDL_WINDOW_VULKAN instead of SDL_WINDOW_OPENGL
char const* const* SDL_Vulkan_GetInstanceExtensions(Uint32* count);
bool SDL_Vulkan_CreateSurface(SDL_Window*, VkInstance, const VkAllocationCallbacks*, VkSurfaceKHR*);
bool SDL_Vulkan_GetPresentationSupport(VkInstance, VkPhysicalDevice, Uint32 queueFamilyIndex);
SDL_FunctionPointer SDL_Vulkan_GetVkGetInstanceProcAddr(void);
```

> **Consequence:** the `Window` class should not hardcode `SDL_WINDOW_OPENGL`. Have it accept the window flags from the backend (for example `Backend::RequiredWindowFlags()`), so switching backends does not touch window code.

---

## Part 5: Design decisions with pros and cons

### 5.1 How the backend is selected

| Option | Pros | Cons |
|--------|------|------|
| **A. Compile-time**: one header, one `.cpp` per backend, CMake links exactly one | No virtual calls, simplest code, handles are plain PODs, easy to debug | One backend per build; cannot switch at runtime |
| **B. Virtual interface** (`class IDevice`) | Runtime switching, easy to add a mock/null backend for tests | A virtual call per command; temptation to leak backend types through the interface |
| **C. Function-pointer table** | Runtime switching, no inheritance | More boilerplate, easy to get out of sync |

**Suggested:** A. It is the least code, and a runtime switch is not required for your goal. You can wrap A in B later without changing the API, since the API is already just handles and descriptors.

### 5.2 OpenGL version

| Version | Pros | Cons |
|---------|------|------|
| **3.3 core** | Runs everywhere, including macOS | No DSA, no `glBufferStorage`, no separate attrib format, no `glClipControl`. You write more GL-isms that Vulkan lacks. |
| **4.5 core** | DSA, immutable storage, separate attrib format, `glClipControl`. The closest GL gets to Vulkan's model. | macOS stops at 4.1 |
| **4.6 core** | Everything in 4.5 plus SPIR-V shader loading (5.3) | Same macOS limitation; slightly fewer older GPUs |

**Suggested:** 4.5 (or 4.6 if you want one shader pipeline). If you only target Windows/Linux, it costs you nothing.

### 5.3 Shader source and format

| Option | Pros | Cons |
|--------|------|------|
| **A. GLSL 450 written Vulkan-style** (`layout(set=, binding=)`), compiled offline to SPIR-V with `glslc`; GL loads SPIR-V (4.6) | One shader source, same binary both backends, matches what Vulkan needs | Needs GL 4.6, and a build step for shaders |
| **B. Separate GLSL per backend** | No tooling | Two copies to keep in sync, drifts quickly |
| **C. Author Vulkan GLSL, compile to SPIR-V, use SPIRV-Cross to emit GLSL for GL** | Works on GL 4.5 and below, one source | Extra dependency; generated GLSL is harder to read when debugging |

**Suggested:** A if your GPU and driver support 4.6, otherwise C. Avoid B.

### 5.4 Resource lifetime

GL frees immediately. Vulkan must not free anything the GPU still uses. If your API says "destroy now" and you implement it as immediate deletion, Vulkan will need a rewrite of every call site. So define it up front:

- `Destroy(handle)` **marks for deletion**; the backend deletes after N frames (N = frames in flight).
- In GL, the queue just flushes at the frame boundary. Cost: a few lines now. Benefit: identical semantics later.

### 5.5 Pipeline state: baked, with a GL state cache

| Option | Pros | Cons |
|--------|------|------|
| Bake raster/depth/blend into `PipelineDesc` (as Vulkan) | Matches Vulkan; no scattered state calls | Many pipeline variants (blend on/off, depth on/off) |
| Keep `SetBlend()` / `SetDepthTest()` calls | Fewer pipelines | Does not exist in Vulkan (except limited dynamic state) → refactor |

**Suggested:** bake. In the GL backend, keep a `GLStateCache` and on `BindPipeline` only call `glEnable`/`glBlendFunc`/etc. for fields that changed. Vulkan's dynamic state (viewport, scissor) is already separate in your `CommandList` (`SetViewport`, `SetScissor`).

### 5.6 Frames in flight

Vulkan needs 2 or 3 frames in flight with per-frame resources (command pool, fences, uniform buffer regions). GL does not need any. Put the frame index **inside the device**: `BeginFrame()` knows which frame it is on, and the per-frame uniform buffer takes a `frameIndex` internally. Game code never sees it.

### 5.7 Uploads

| Option | Pros | Cons |
|--------|------|------|
| `UploadBuffer(handle, offset, data, size)` | Simple, maps to `glNamedBufferSubData` and to staging+copy in Vulkan | Hides when the transfer happens; for large uploads you may want a batched copy pass |
| Explicit `CopyPass` (as SDL3 GPU does) | Exact Vulkan model, batch-friendly | More API surface for a first triangle |

**Suggested:** start with `UploadBuffer`. Add a copy pass only if you hit a real need.

---

## Part 6: Folder layout

You said you would rather have me restructure folders, so here is the target shape. Tell me what your current tree looks like and I will give you the exact move/rename list.

```
src/
  renderer/
    include/renderer/        # the ONLY headers game code includes
      handles.h              # Handle<Tag> and the *Handle aliases
      types.h                # enums, Format, BufferUsage, etc.
      descriptors.h          # BufferDesc, PipelineDesc, BindGroupDesc...
      device.h               # Device
      command_list.h         # CommandList
    backends/
      gl/
        gl_device.cpp        # Device implementation (your RendererCore evolves here)
        gl_command_list.cpp
        gl_pools.h           # Pool<GLBuffer>, Pool<GLPipeline>...
        gl_state_cache.h
        gl_shader.h/.cpp     # your Shader RAII wrapper lives here, privately
        gl_debug.cpp         # debug callback
      vulkan/                # empty until you start it
    CMakeLists.txt           # picks backend via RENDERER_BACKEND=GL|VULKAN
  platform/
    window.h/.cpp            # takes SDL_WindowFlags from the backend
  shaders/
    triangle.vert  triangle.frag
```

The rule that keeps the design honest: **nothing under `include/renderer/` may include `glad`, `vulkan.h`, or any backend header.** If it needs to, the API is leaking.

---

## Part 7: Milestones

Each one ends with something you can run and check.

| # | Goal | Done when |
|---|------|-----------|
| **M0** | Part 1 fixes | Clear colour works, debug callback prints on a deliberately bad call, shader compile errors print with line numbers |
| **M1** | `Handle<Tag>`, a generational pool, the descriptor structs (headers only) | Compiles, no GL includes in public headers |
| **M2** | GL backend: `CreateBuffer`, `UploadBuffer`, `CreateShader`, `Destroy` + deferred delete queue | A buffer with 3 vertices can be created and destroyed without GL errors |
| **M3** | `CreatePipeline` (link + VAO + state), `CommandList` Begin/End pass, `BindPipeline`, `BindVertexBuffer`, `Draw` | **Triangle on screen.** Y-flip and winding verified |
| **M4** | `BindGroupLayout` / `BindGroup`, one UBO for camera (set 0) | Triangle moves with a matrix from a uniform block, with no `glUniform` calls |
| **M5** | Index buffer, depth buffer, `DrawIndexed`, per-object set 2 | A rotating cube with correct depth |
| **M6** | Textures + samplers in a bind group | Textured cube |
| **M7** | GL state cache, `Resize` through pixel-size event, offscreen render target | Resizing works, a render-to-texture pass works |
| **M8** | Start `backends/vulkan/`: instance, device, swapchain, then clear colour only | Clear colour via Vulkan **with zero changes above the backend** |

M8 is the real test. If something above the backend has to change, record what leaked and fix the API.

---

## Part 8: Vulkan-readiness checklist

Review these before and after M5. Any "no" is a future refactor.

- [ ] No public header includes `glad`, `GL/gl.h`, `vulkan.h` or a backend header
- [ ] No public type contains `GLuint`, `GLenum` or other native types
- [ ] No `glUniform*` or uniform-by-name anywhere; uniform blocks with explicit `binding` only
- [ ] All render state lives in `PipelineDesc`, no global `Enable/Disable` calls from game code
- [ ] Drawing happens only through `CommandList` inside a render pass
- [ ] `Destroy` is deferred, not immediate
- [ ] Frame index is hidden inside the device
- [ ] Shaders are written once (SPIR-V or Vulkan-style GLSL), with `set` and `binding` on every resource
- [ ] Clip space is controlled by `glClipControl`, not by flipping in game code
- [ ] `Window` does not hardcode `SDL_WINDOW_OPENGL`
- [ ] Vertex layouts are described by `VertexBindingDesc` / `VertexAttribDesc`, not by `glVertexAttribPointer` in game code
- [ ] Resize is handled in the device from pixel-size events

---

## Common traps

1. **Exposing `GLuint` "just for now".** It spreads. Use handles from the first buffer.
2. **Letting the GL backend decide semantics Vulkan cannot match**, like immediate destruction or implicit synchronisation. Define the stricter rule in the API.
3. **Over-designing before the first triangle.** M1–M3 are deliberately small. Leave out textures, push constants, compute, multi-attachment passes and a copy pass until a milestone needs them.
4. **Skipping the debug callback.** In GL it is your validation layer. In Vulkan you will use the validation layers, so build the habit now.
5. **Copying Vulkan too literally.** Do not model `VkRenderPass`, queue families or explicit memory types in the public API. Dynamic rendering (1.3) and a `MemoryAccess` enum are enough.

---

## References

- **SDL3 wiki:** `SDL_GL_SetAttribute`, `SDL_GL_CreateContext`, `SDL_GL_DestroyContext`, `SDL_Vulkan_CreateSurface`, and the SDL_gpu category. SDL3's GPU API is a worked example of this exact design (descriptors + handles + command buffers).
- **Khronos OpenGL Wiki:** "Debug Output", "Direct State Access", "Vertex Specification" (separate attribute format), "SPIR-V", "Shader Compilation", "Uniform Buffer Object"
- **Khronos Vulkan docs:** "Vulkan Guide" (descriptor sets, pipelines, synchronisation), and the `VK_KHR_dynamic_rendering` page
- **`ARB_clip_control`**: how GL can match Vulkan's clip space
- **`ARB_gl_spirv`**: GL consuming SPIR-V
- **WebGPU spec / wgpu docs:** the bind group concept, a good model for the descriptor layer
- **Prior art to read (not copy):** bgfx, Diligent Engine, SDL_gpu source
- **Tools:** `glslc` (shaderc) or `glslangValidator`, SPIRV-Cross, Vulkan Memory Allocator (VMA), RenderDoc (works for both GL and Vulkan, and is the best way to check the two backends draw identically)
- **learnopengl.com:** "Depth testing", "Blending", "Shaders", for the GL-side behaviour behind Part 1
