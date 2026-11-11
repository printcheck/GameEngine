# GPU Abstraction Plan: Resources, Shaders, Pipelines, Binding and Uniforms

**Targets:** an OpenGL backend now, a Vulkan backend later (D3D12 optional much later).
**Shape:** the API is modelled on Vulkan/D3D12 (handles, pipeline objects, explicit frame resources), and the GL backend implements it with the best modern GL available. SDL3 is only used for the window and GL context, not for rendering.

> Platform caveat: everything marked "GL 4.5" assumes a desktop driver on Windows or Linux. macOS stops at GL 4.1 (no SSBOs, no persistent mapping, no DSA), so this baseline will not run there. Check each GL feature against the context you actually get (`glGetIntegerv(GL_MAJOR_VERSION ...)`, `GL_ARB_*` extension strings).

---

## 1. Big picture

```
 Engine code (renderer, GPUAssetManager, materials)
        │   only sees: handles + Desc structs + CommandList
        ▼
 ┌──────────────────────────── Device interface ─────────────────────────────┐
 │ CreateBuffer / CreateTexture / CreateShader / CreatePipeline / frame ctrl │
 └────────────────┬───────────────────────────────────────┬──────────────────┘
                  ▼                                       ▼
          GL backend (now)                        Vulkan backend (later)
   Pool<GLBuffer>, Pool<GLPipeline> ...     Pool<VKBuffer>, Pool<VKPipeline> ...
```

Rules that keep the Vulkan backend from forcing a refactor:

1. The engine never holds a backend object. It holds **generational handles** (you already have `Registry<T>`).
2. Everything the GPU needs to know is in a **Desc struct** (plain data, aggregate, no virtuals).
3. There is no "bind a shader". There is "set a pipeline", because that is what exists in Vulkan and D3D12.
4. Per-draw data goes through one small, fixed **binding contract** (section 6) that both backends implement differently.

---

## 2. Resource model

### 2.1 Handles

```cpp
struct BufferHandle   { uint32_t index = 0, generation = 0; };
struct TextureHandle  { uint32_t index = 0, generation = 0; };
struct ShaderHandle   { uint32_t index = 0, generation = 0; };
struct PipelineHandle { uint32_t index = 0, generation = 0; };
```

Make one `template<typename Tag> struct Handle` and alias it, so the types are distinct but the code is written once. Passing a `BufferHandle` where a `TextureHandle` is expected then fails to compile.

Each backend owns the pools:

```cpp
// GL backend, internal (never exposed)
struct GLBuffer   { GLuint id; uint64_t size; BufferUsage usage; MemoryType memory; void* mapped; };
struct GLShader   { GLuint id; ShaderStage stage; };
struct GLPipeline { GLuint program; GLuint vao; GLenum topology; GLRenderState state; };
Pool<GLBuffer> m_Buffers;  // stores generation, validates handles on lookup
```

### 2.2 Buffer description

```cpp
enum class BufferUsage : uint32_t {
  None        = 0,
  Vertex      = 1u << 0,
  Index       = 1u << 1,
  Indirect    = 1u << 2,   // draw / dispatch arguments
  Constant    = 1u << 3,   // uniform block (UBO / VkUniformBuffer)
  ShaderRead  = 1u << 4,   // read-only storage (SSBO / structured buffer)
  ShaderWrite = 1u << 5,   // read-write storage
  CopySrc     = 1u << 6,
  CopyDst     = 1u << 7,
};

enum class MemoryType : uint8_t {
  DeviceLocal,   // GPU-preferred, CPU cannot map
  Upload,        // CPU writes sequentially, GPU reads; persistently mapped
  Readback,      // GPU writes, CPU reads; persistently mapped
};

struct BufferDesc {
  uint64_t    size         = 0;
  BufferUsage usage        = BufferUsage::None;   // None = validation error
  MemoryType  memory       = MemoryType::DeviceLocal;
  uint32_t    structStride = 0;                   // 0 = raw bytes
  const char* debugName    = nullptr;             // copied by the backend (glObjectLabel / VK debug utils)
};
```

Why not virtual or templated: a Desc is data. Virtuals and concepts belong on the *device* that consumes it (section 8). Concepts are useful for flag enums (generate `|`, `&`, `~` once, constrained to enums that opt in) and for constraining uniform structs (section 9).

### 2.3 How the memory types map

| Engine concept | OpenGL 4.5 | Vulkan |
|---|---|---|
| `DeviceLocal` | `glCreateBuffers` + `glNamedBufferStorage(buf, size, data, 0 or GL_DYNAMIC_STORAGE_BIT)`; the driver decides residency | `VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT` |
| `Upload` | `glNamedBufferStorage(..., GL_MAP_WRITE_BIT \| GL_MAP_PERSISTENT_BIT \| GL_MAP_COHERENT_BIT)` then map once with the same flags | `HOST_VISIBLE \| HOST_COHERENT` (or `HOST_VISIBLE` + explicit flush), mapped once |
| `Readback` | `GL_MAP_READ_BIT \| GL_MAP_PERSISTENT_BIT` (+ `GL_CLIENT_STORAGE_BIT` as a hint) | `HOST_VISIBLE \| HOST_CACHED` |
| Upload to a DeviceLocal buffer | `glCopyNamedBufferSubData` from an Upload buffer | `vkCmdCopyBuffer` from a staging buffer |

Important difference: GL cannot force a buffer into VRAM. These flags are hints. In Vulkan you choose the memory type yourself, which is why Vulkan needs an allocator (section 3) and GL does not.

Buffer storage is **immutable** in GL (`glNamedBufferStorage` cannot be re-specified). That matches Vulkan and is good: size and flags are decided at creation.

---

## 3. Memory allocation

| | OpenGL | Vulkan |
|---|---|---|
| Who owns device memory | Driver | You (`VkDeviceMemory`) |
| Allocation count limit | None you care about | `maxMemoryAllocationCount` (often 4096) |
| What you still want | Big buffers you suballocate yourself | Same, plus an allocator for `VkDeviceMemory` |

Even on GL, avoid one buffer per mesh. Use one large vertex buffer and one large index buffer, and suballocate ranges with your own allocator. It reduces binds, enables multi-draw, and is the same thing you will do in Vulkan.

| Allocator | Use for |
|---|---|
| Linear / bump | Per-frame scratch data |
| Ring | Streaming uploads, fence-guarded |
| Free-list / TLSF | Mesh megabuffers, long-lived resources |

The allocator works on `{offset, size}` ranges and never touches memory, so it is the same code for GL and Vulkan. This is the natural place to apply your custom-allocator work. For the Vulkan backend you can use VMA first and replace it later.

---

## 4. Per-frame data: the upload ring and frame sync

You already decided on **2 frames in flight**. Each frame owns a region of one persistently mapped Upload buffer, or its own small buffer.

```cpp
struct UploadAllocation {
  void*        cpuPtr;      // write here
  BufferHandle buffer;      // which buffer
  uint32_t     offset;      // where in it
  uint64_t     gpuAddress;  // 0 unless the backend supports device addresses
};

class FrameAllocator {
public:
  UploadAllocation Allocate(uint32_t size, uint32_t alignment);
  void Reset();    // only after this frame's fence has signalled
};
```

Frame loop:

```
BeginFrame(N):  wait on frame N-2's fence  ->  FrameAllocator[N].Reset()  ->  release deferred frees
record commands, allocate per-frame data from the ring
EndFrame(N):    submit, present, signal frame N's fence
```

How the fence is implemented:

| | OpenGL | Vulkan |
|---|---|---|
| Signal | `GLsync s = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0)` | `vkQueueSubmit` with a fence / timeline semaphore |
| Wait | `glClientWaitSync(s, GL_SYNC_FLUSH_COMMANDS_BIT, timeoutNs)` then `glDeleteSync(s)` | `vkWaitForFences` / `vkWaitSemaphores` |

This wait is not optional in GL when using persistent mapping. If you overwrite ring memory the GPU has not finished reading, you get corruption that only shows up under load. (With `GL_MAP_COHERENT_BIT` you do not need `glFlushMappedNamedBufferRange`. Without it, you do.)

Alignment: query `GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT` and `GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT` (Vulkan: `minUniformBufferOffsetAlignment`, `minStorageBufferOffsetAlignment`). Values vary by vendor. Use 256 as a safe default and read the real number into `Capabilities`.

**Deferred destruction.** `DestroyBuffer(h)` invalidates the CPU handle immediately (generation bump), but the GPU object must outlive in-flight frames. GL's driver already defers deletion of objects still in use by queued commands, so on GL the graveyard is mostly a formality. Vulkan has no such safety, so build the graveyard into the API now (per-frame list, released after that frame's fence).

---

## 5. Shaders and pipelines

### 5.1 Why not `ShaderBase` with `bind()`

The current class hierarchy models OpenGL's `glUseProgram`. Vulkan and D3D12 have no such concept. They have a **pipeline state object** containing the compiled shaders *and* the fixed-function state, and you bind that. Design for the thing that exists on all APIs:

| Concept | GL | Vulkan | D3D12 |
|---|---|---|---|
| **Shader** (compiled stage, pure data) | `GLuint` from `glCreateShader` | `VkShaderModule` | `D3D12_SHADER_BYTECODE` (DXIL blob) |
| **Pipeline** (what gets bound) | linked program + VAO + state struct | `VkPipeline` | `ID3D12PipelineState` |
| Bind | `glUseProgram` + `glBindVertexArray` + apply state | `vkCmdBindPipeline` | `SetPipelineState` |
| Vertex layout lives in | VAO (`glVertexArrayAttribFormat`) | pipeline | pipeline (input layout) |
| Blend / depth / raster | `glEnable`, `glBlendFunc`, ... | pipeline | pipeline |
| Color/depth formats | FBO attachments | pipeline (dynamic rendering formats) | pipeline (RTV formats) |

### 5.2 Class hierarchy vs handles and pools

| | `ShaderBase` / `OGLShader` hierarchy | Handles + backend structs in pools (recommended) |
|---|---|---|
| Ownership | Raw pointer from `Create`, caller must delete | Device owns everything, no raw owners |
| Lifetime bugs | Dangling pointers | Stale handle fails the generation check |
| Backend swap | Every call site sees a virtual object | Call sites see only handles |
| Deferred destruction | Hard (object is already gone) | Trivial (graveyard holds the backend struct) |
| Matches your `Registry<T>` | No | Yes |
| Cost | n/a | One pool lookup per call (cheap, cache friendly) |
| Debuggability | Can inspect objects directly | Needs a debug helper to look up a handle |

### 5.3 Descriptions

```cpp
enum class ShaderStage  : uint8_t { Vertex, Fragment, Compute };
enum class ShaderFormat : uint8_t { GLSLSource, SPIRV };

struct ShaderDesc {
  ShaderStage            stage;
  ShaderFormat           format;
  std::span<const std::byte> code;      // source text or SPIR-V; backend copies/consumes during Create
  const char*            entryPoint = "main";
  const char*            debugName  = nullptr;
};

enum class VertexFormat : uint8_t { Float32x2, Float32x3, Float32x4, UNorm8x4, UInt32, /* ... */ };
enum class InputRate    : uint8_t { PerVertex, PerInstance };

struct VertexBinding   { uint32_t binding; uint32_t stride; InputRate rate; };
struct VertexAttribute { uint32_t location; uint32_t binding; VertexFormat format; uint32_t offset; };

enum class Topology : uint8_t { TriangleList, TriangleStrip, LineList, PointList };
enum class CullMode : uint8_t { None, Front, Back };
enum class CompareOp: uint8_t { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };

struct RasterState { CullMode cull = CullMode::Back; bool frontCCW = true; bool wireframe = false; };
struct DepthState  { bool test = true; bool write = true; CompareOp op = CompareOp::Less; };
struct BlendState  { bool enable = false; /* src/dst factors, ops */ uint8_t writeMask = 0xF; };

struct PipelineDesc {
  ShaderHandle vertex;
  ShaderHandle fragment;
  std::span<const VertexBinding>   vertexBindings;
  std::span<const VertexAttribute> vertexAttributes;
  Topology    topology = Topology::TriangleList;
  RasterState raster;
  DepthState  depth;
  BlendState  blend[8];
  Format      colorFormats[8];  uint32_t colorCount = 0;
  Format      depthFormat = Format::Undefined;
  const char* debugName = nullptr;
};
```

Spans are only valid during `CreatePipeline`. The backend must copy what it needs (GL builds the VAO immediately, Vulkan builds the `VkPipeline` immediately), so the caller can use temporary arrays.

### 5.4 GL backend implementation notes

**CreateShader:** `glCreateShader(stage)`, `glShaderSource`, `glCompileShader`, check `GL_COMPILE_STATUS`, print `glGetShaderInfoLog` on failure. Return an invalid handle (or `std::expected`) on failure rather than throwing from a half-built object. For `SPIRV` input, use `glShaderBinary(..., GL_SHADER_BINARY_FORMAT_SPIR_V, ...)` + `glSpecializeShader` (GL 4.6 / `ARB_gl_spirv`).

**CreatePipeline:**
1. `glCreateProgram`, attach both shader stages, `glLinkProgram`, check `GL_LINK_STATUS` and the info log, then `glDetachShader` both.
2. `glCreateVertexArrays` and, per attribute: `glEnableVertexArrayAttrib`, `glVertexArrayAttribFormat`, `glVertexArrayAttribBinding`; per binding: `glVertexArrayBindingDivisor` for instanced rate. (The vertex buffers themselves are attached at draw time with `glVertexArrayVertexBuffer`. This separation of format and buffer is the same split Vulkan uses.)
3. Translate the state enums to `GLenum` once and store them, so binding does no translation.

A `ShaderHandle` can be used by several pipelines (variants with different blend states), so do not delete the shader's GL object when linking; delete it in `DestroyShader`.

**SetPipeline (bind):** apply state **diffed against a cached current state**:

```cpp
void GLDevice::SetPipeline(PipelineHandle h) {
  GLPipeline& p = m_Pipelines.Get(h);
  if (m_Cur.program != p.program) { glUseProgram(p.program); m_Cur.program = p.program; }
  if (m_Cur.vao != p.vao)         { glBindVertexArray(p.vao); m_Cur.vao = p.vao; }
  ApplyRaster(p.state.raster);   // each helper compares against m_Cur and only calls GL on change
  ApplyDepth(p.state.depth);
  ApplyBlend(p.state.blend);
}
```

GL state calls are cheap individually but add up over thousands of draws. Sorting draws by pipeline, then material, keeps the cache hit rate high.

### 5.5 Vulkan backend notes (for later)

- `ShaderDesc` -> `VkShaderModule` (SPIR-V only).
- `PipelineDesc` -> `VkGraphicsPipelineCreateInfo` with **dynamic rendering** (`VkPipelineRenderingCreateInfo` takes your color/depth formats), so no `VkRenderPass` objects are needed (core in Vulkan 1.3).
- **One shared `VkPipelineLayout`** for every pipeline: the push-constant range plus the one global descriptor set(s). This is what makes the binding contract in section 6 work.
- Pipeline creation is expensive (milliseconds to hundreds of ms). Use a `VkPipelineCache`, and create pipelines at load time, not at first draw. The same advice applies to GL link times (`KHR_parallel_shader_compile` helps).

### 5.6 Shader source: one language or two

| Option | Pros | Cons |
|---|---|---|
| **GLSL 450 text for GL, compile to SPIR-V offline for Vulkan** | Simple now; Vulkan arrives without rewriting shaders if you keep to a shared subset | Need `#ifdef` for `layout(set=, binding=)` and push constants; two compile paths |
| **GLSL 450 -> SPIR-V for both** (GL 4.6 `ARB_gl_spirv`) | One binary format, one pipeline | Requires GL 4.6; SPIR-V for GL has restrictions (no push constants, binding rules differ); extra build tooling (glslang / shaderc) |
| **Slang (or HLSL via DXC) -> SPIR-V / GLSL** | Single source, can share structs with C++ | New toolchain to learn; GL output is the weakest path |

Recommendation: GLSL 450 text on GL now with a tiny shared header (`#define`s for binding slots), and add a SPIR-V compile step when the Vulkan backend starts. Revisit Slang when you want shared struct definitions with C++.

---

## 6. The binding contract (how data reaches shaders)

GL has no push constants and no bindless descriptors in the Vulkan sense, so define a fixed contract that both backends can implement and that shaders are written against:

| Slot | Name | Contents | Size | Changes |
|---|---|---|---|---|
| 0 | `Push` | drawId, a few indices/offsets | <= 128 B | per draw |
| 1 | `Frame` | viewProj, camera pos, time | ~1 KB | per frame/pass |
| 2 | `Instances` | per-object transforms and IDs | N x 64-128 B | per frame |
| 3 | `Materials` | per-material constants (+ texture refs) | N x ~64 B | on change |

### 6.1 Three tiers

**Tier 0: GL 4.5 baseline (build this first)**
- Slot 0 `Push`: a small UBO block at binding 0. `PushConstants(data, size)` allocates from the frame ring and calls `glBindBufferRange(GL_UNIFORM_BUFFER, 0, ringBuffer, offset, size)`. One range bind per draw, no `glUniform` calls.
- Slot 1 `Frame`: UBO at binding 1, bound once per pass from the ring.
- Slots 2 and 3: SSBOs (`GL_SHADER_STORAGE_BUFFER`, GL 4.3) at bindings 2 and 3.
- Textures: fixed texture units, bound per material (`glBindTextureUnit`).
- Per-draw object lookup: use `firstInstance` as the draw ID (`glDrawElementsInstancedBaseVertexBaseInstance`, GL 4.2) and read it in the shader as `gl_BaseInstance` (GL 4.6 or `ARB_shader_draw_parameters`); or pass the draw ID in the Push block.

**Tier 1: Vulkan, same contract**
- Slot 0 -> real push constants. Slots 1 to 3 -> one fixed descriptor set (UBO + two SSBOs, with dynamic offsets for the per-frame ring). Shader code is unchanged.
- Use Vulkan's `gl_BaseInstance` (with the `shaderDrawParameters` feature) or the push block for the draw ID.

**Tier 2: bindless (capability-gated)**
- Vulkan: descriptor indexing (core in 1.2) gives one big array of textures/buffers addressed by a `uint32` in the Material struct; `VK_KHR_buffer_device_address` gives raw GPU pointers.
- GL: `ARB_bindless_texture` exists but is not universal (support has historically been uneven across vendors and drivers), gives **64-bit texture handles**, and has no buffer-index equivalent. Treat it as an optional fast path, not a baseline.
- Because the GL texture handle is 64-bit and the Vulkan index is 32-bit, store a `uint64`-sized texture reference in Material structs (or `uvec2`) if you want both to work.

### 6.2 Why this ordering

| Tier | Gain | Cost |
|---|---|---|
| 0 | Works now, teaches the contract, no per-draw `glUniform` | Texture binds per material |
| 1 | Vulkan backend without needing bindless to work | Descriptor set design and dynamic offsets |
| 2 | Lowest CPU cost, GPU-driven rendering fits naturally | Raw indices (no validation), `NonUniformResourceIndex`/`nonuniformEXT` pitfalls, hardware gating |

Each tier is a superset of the previous in what the abstraction can express; the engine picks a path from `Capabilities`.

### 6.3 Where each kind of data lives

| Data | Storage | Reaches shader via |
|---|---|---|
| Draw ID, small per-draw values | Push block | slot 0 |
| Camera, time | Frame ring allocation | slot 1 |
| Transforms | SSBO (ring or persistent) | `instances[drawId]` |
| Materials | Persistent SSBO | `materials[materialId]` |
| Meshes | Suballocated vertex/index buffers | VAO / vertex buffers |
| Textures | DeviceLocal | texture unit (tier 0/1), handle/index (tier 2) |

---

## 7. Command list and synchronisation

Design the command interface the way Vulkan wants it, even if GL ignores some calls.

```cpp
enum class LoadOp  : uint8_t { Load, Clear, DontCare };
enum class StoreOp : uint8_t { Store, DontCare };

struct ColorAttachment { TextureHandle target; LoadOp load; StoreOp store; float clear[4]; };
struct RenderPassDesc  { ColorAttachment colors[8]; uint32_t colorCount; /* depth ... */ };

class CommandList {
public:
  void BeginRenderPass(const RenderPassDesc&);
  void EndRenderPass();
  void SetPipeline(PipelineHandle);
  void SetVertexBuffer(uint32_t binding, BufferHandle, uint64_t offset);
  void SetIndexBuffer(BufferHandle, uint64_t offset, IndexType);
  void PushConstants(const void* data, uint32_t size);
  void SetFrameData(const UploadAllocation&);
  void DrawIndexed(uint32_t indexCount, uint32_t instanceCount,
                   uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance);
  void CopyBuffer(BufferHandle dst, uint64_t dstOff, BufferHandle src, uint64_t srcOff, uint64_t size);
  void Barrier(BufferHandle,  ResourceState before, ResourceState after);
  void Barrier(TextureHandle, ResourceState before, ResourceState after);
};
```

GL mapping:

| Call | OpenGL | Vulkan |
|---|---|---|
| `BeginRenderPass` | bind FBO; `glClearNamedFramebufferfv` for `Clear` | `vkCmdBeginRendering` |
| `EndRenderPass` | `glInvalidateNamedFramebufferData` for `DontCare` stores | `vkCmdEndRendering` |
| `SetVertexBuffer` | `glVertexArrayVertexBuffer(vao, binding, buf, offset, stride)` | `vkCmdBindVertexBuffers` |
| `DrawIndexed` | `glDrawElementsInstancedBaseVertexBaseInstance` | `vkCmdDrawIndexed` |
| `Barrier` | mostly no-op; `glMemoryBarrier(...)` after shader writes (SSBO/image), `GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT` for GPU writes read by CPU through a persistent map | `vkCmdPipelineBarrier2` |

GL tracks hazards for ordinary operations, so you only need `glMemoryBarrier` for incoherent accesses (image load/store, SSBO writes, compute). Vulkan needs them everywhere, so state transitions belong in the API from day one. Start with a simple per-resource state tracker; a render graph (section 12 references) can automate it later.

---

## 8. Device interface

Resource creation is a cold path. A virtual interface costs nothing measurable here, and it is the easiest way to swap backends.

```cpp
struct Capabilities {
  bool     bindlessTextures;        // ARB_bindless_texture / descriptor indexing
  bool     bindlessBuffers;         // descriptor indexing on VK; false on GL
  bool     bufferDeviceAddress;
  bool     persistentMapping;
  bool     explicitBarriers;        // true on VK, false on GL (barriers are mostly no-ops)
  uint32_t maxPushBytes;            // VK: >=128 guaranteed; GL emulated via UBO range
  uint32_t uniformAlignment;
  uint32_t storageAlignment;
};

class Device {
public:
  virtual ~Device() = default;
  Device(const Device&) = delete;  Device& operator=(const Device&) = delete;

  virtual BufferHandle   CreateBuffer(const BufferDesc&, const void* init = nullptr) = 0;
  virtual void           DestroyBuffer(BufferHandle) = 0;       // deferred
  virtual ShaderHandle   CreateShader(const ShaderDesc&) = 0;   // invalid handle on failure
  virtual void           DestroyShader(ShaderHandle) = 0;
  virtual PipelineHandle CreatePipeline(const PipelineDesc&) = 0;
  virtual void           DestroyPipeline(PipelineHandle) = 0;

  virtual void*          GetMappedPtr(BufferHandle) = 0;        // null if not mappable
  virtual FrameContext&  BeginFrame() = 0;
  virtual CommandList&   GetCommandList(FrameContext&) = 0;
  virtual void           EndFrame(FrameContext&) = 0;
  virtual const Capabilities& GetCaps() const = 0;

protected:
  Device() = default;
};

std::unique_ptr<Device> CreateDevice(Backend backend, SDL_Window* window);
```

Choice of dispatch:

| Option | Pros | Cons |
|---|---|---|
| **Virtual `Device`** (above) | Runtime backend choice, easy to test with a mock, concrete backend classes hidden in `.cpp` files | One indirect call per API call (irrelevant on cold paths; per-draw `CommandList` calls are worth keeping non-virtual or batched if profiling says so) |
| Compile-time backend (one `Device` class, `Device_GL.cpp` / `Device_VK.cpp` selected by the build) | Zero dispatch cost, simplest API | No runtime switching, one build target per backend |
| Templates + concepts (`Renderer<Backend>`) | Zero-cost, compiler-checked backend interface | Template parameter spreads everywhere, compile times, noisy errors |

Recommendation: virtual `Device` now. If a profiler later shows `CommandList` calls are hot, make `CommandList` a concrete class per backend selected at compile time.

---

## 9. Data layout rules (UBO / SSBO / push block)

- **std140** (UBO): `vec3` is aligned to 16 bytes, array elements are rounded up to 16 bytes, structs are rounded to 16. A `vec3` followed by a `float` packs into 16 bytes; two `vec3`s in a row do not.
- **std430** (SSBO): arrays of scalars/small vectors pack tightly, but `vec3` is **still** 16-byte aligned. Do not assume std430 fixes `vec3`.
- Safest convention: only use `vec4`/`mat4`/scalars in shared structs and add explicit named padding fields. Avoid `vec3` in shared data.
- `alignas(16)` on C++ vectors and matrices, and `static_assert(sizeof(T) == N)` plus `offsetof` checks on every shared struct.
- Keep one shared header (or generated code) as the source of truth for C++ and shader.

```cpp
template<typename T>
concept GpuData =
    std::is_trivially_copyable_v<T> &&
    std::is_standard_layout_v<T> &&
    (sizeof(T) % 16 == 0);

template<GpuData T>
UploadAllocation FrameAllocator::Allocate(const T& v);   // memcpy into the ring
```

---

## 10. Options compared

| Option | Description | Pros | Cons |
|---|---|---|---|
| A. GL-shaped API | `Shader::bind()`, `glUniform` wrappers, GL types in the interface | Fastest to a triangle | Every call site changes when Vulkan arrives |
| **B. Vulkan-shaped API, GL baseline (recommended)** | This document | Pipelines, handles, render passes, ring allocation and barriers already match Vulkan; Vulkan arrives as a new backend | GL backend emulates some things (push constants, no-op barriers); slightly more code before first triangle |
| C. Vulkan only | Skip GL | One path, full control | Large upfront cost (instance, swapchain, sync, pipelines); GL work so far is discarded |

---

## 11. Suggested build order

1. **Rename enums and descs** (section 2.2), add `Handle<Tag>` types. Convert existing buffers to `Pool` + handles.
2. **Shader and pipeline split** (section 5): `CreateShader`, `CreatePipeline`, `SetPipeline` in the GL backend with state diffing. Delete `ShaderBase`/`OGLShader`.
3. **Check compile/link status** with logs on both.
4. **`LinearAllocator` + `FrameAllocator`** over a persistently mapped Upload buffer; unit test offsets and alignment without a GPU.
5. **Frame fences** (2 frames in flight) with `glFenceSync`/`glClientWaitSync`; reset rings after the wait.
6. **Binding contract tier 0**: Push UBO via ring range, Frame UBO, Instances SSBO, Materials SSBO.
7. **Suballocated mesh buffers** (one big vertex and index buffer, TLSF or free-list allocator).
8. **Command list wrapper** (`BeginRenderPass`, `SetPipeline`, `DrawIndexed`, `Barrier` as GL no-op).
9. **Vulkan backend** against the same interfaces (tier 1 first, tier 2 after).
10. Optional extras: bindless, render graph, indirect draws, GPU culling.

Steps 1 to 8 are worth doing even if the Vulkan backend never happens.

---

## 12. Pitfalls

- Overwriting ring memory before the frame's fence has signalled.
- `Upload` memory read back by the CPU (write-combined memory is very slow to read). Only write sequentially.
- Alignment assumptions: always use queried values.
- `vec3` in shared structs.
- Setting GL state outside the pipeline path, which breaks the cached-state diff. Route all state changes through the device.
- Deleting a GL shader object while a pipeline still needs it for relinking (GL: link once, keep the program).
- Pipeline/link cost at first draw (hitches). Create pipelines at load time.
- Bindless: `NonUniformResourceIndex`/`nonuniformEXT` missing when the index varies across a wave.
- Assuming a capability exists. Always read `Capabilities`.

---

## 13. Review of the current `ShaderBase` / `OGLShader` code

Kept here as a record of why section 5 replaces it.

**Compile/link errors**
1. `virtual ~ShaderBase() = 0;` has no definition. Derived destructors call it, so it fails at link time. Use `= default`.
2. Declaring a move constructor on the base removes its default constructor, and the deleted copy constructor on `OGLShader` removes its default and move constructors. There is no way to construct an `OGLShader`. Define the special members explicitly (rule of five).
3. `m_ShaderID` is `private` in the base, so `OGLShader::bind()` cannot use it for `glUseProgram`.
4. `m_ShaderID` is uninitialized. Use `uint32_t m_ShaderID = 0;`.

**Logic problem**
5. Parameter order flips: base `Create(Vertex, Fragment)` vs derived `Create(Fragment, Vertex)`. Both are `ShaderDesc&`, so it still overrides and the compiler is silent. Callers through the base pass them in the wrong order. (In the new design, `PipelineDesc` names the fields so this cannot happen.)

**Design problems**
6. `Create` as a virtual member needs an object to call before it exists, and returns an owning raw pointer. The device creates objects and returns handles.
7. `bind()`/`unbind()` model GL only. Vulkan and D3D12 bind pipelines.
8. The base holds a `uint32_t` ID. A Vulkan shader is a 64-bit handle. The base should hold nothing, or not exist.
9. A public move constructor on a polymorphic base invites slicing.

If you keep an RAII wrapper anywhere (for example around a `GLuint` inside the GL backend), the move pattern you wrote is correct: steal the ID, zero the source. For move assignment, delete the current resource first, then steal, and guard against self-assignment.

---

## 14. References

(Titles and authors from memory; search for them rather than relying on exact links.)

- **OpenGL Wiki** (khronos.org/opengl/wiki): "Buffer Object" (persistent mapping, `glBufferStorage`), "Buffer Object Streaming", "Interface Block (GLSL)" (std140/std430 rules), "Bindless Texture", "Sync Object", "Vertex Specification" (separate attribute format and binding), "SPIR-V".
- **"Approaching Zero Driver Overhead in OpenGL"** (GDC 2014, Cass Everitt, Tim Foley, John McDonald, Graham Sellers): persistent mapping, multi-draw indirect, bindless; the case for the modern GL path.
- **vkguide.dev**: dynamic rendering, per-frame resources, buffer device address, descriptor indexing.
- **Khronos Vulkan docs**: `VK_KHR_buffer_device_address`, descriptor indexing, synchronization2 (the "Synchronization Examples" wiki page is the most useful).
- **Microsoft DirectX-Specs**: "Resource Binding", Shader Model 6.6 dynamic resources.
- **Wicked Engine dev blog**: graphics abstraction layer and bindless descriptors; a real engine with an API shaped like this one.
- **Sebastian Aaltonen**, "No Graphics API": argues for a simpler pointer-based model; useful for seeing where APIs are heading.
- **Yuriy O'Donnell**, "FrameGraph: Extensible Rendering Architecture in Frostbite" (GDC 2017): render graph reference.
- **VMA / D3D12MA documentation**: allocation strategy sections (linear, ring, TLSF).
- **Slang** (shader-slang.org): single-source shaders and shared struct definitions with C++.

---

## 15. Decisions for you

1. Which minimum GL version do you require? 4.5 gives DSA and persistent mapping; 4.6 adds SPIR-V and `gl_DrawID`/`gl_BaseInstance`. Decide before step 1.
2. Shader source: GLSL text only for now, or SPIR-V from the start (section 5.6)?
3. Virtual `Device` now (recommended), or compile-time backend selection?
4. Write your own TLSF for mesh buffers, or use a simple free-list first?
5. Do you want the bindless tier on GL at all, given it is optional hardware support?
