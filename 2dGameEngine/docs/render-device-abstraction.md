# Render Device Abstraction — D5 Option 2 in Detail

Companion to `resource-storage-and-cache-locality.md`. That guide says *what* the pools and handles are; this one is about the layer above them:

> A virtual `IRenderDevice` creates/destroys assets and returns **handles**. Each backend (`GLDevice`, later `VkDevice`) **owns its own concrete pools** of its own plain-struct records.

It covers how the layers depend on each other, the one real design problem (how backend-agnostic renderer code uses backend-specific data), the sub-decisions with pros/cons, prototypes, a migration order that keeps the project compiling, and pitfalls. Prototypes only; the code is yours.

---

## 0. TL;DR

1. Put the virtual boundary at the **device**, not at each asset. Virtual calls happen per create/destroy and per submitted batch, never on asset memory.
2. Only **Core** headers (`Handle`, `Desc` structs, `DrawItem`, `IRenderDevice`) are visible to the renderer. No `glad.h`, no `GLuint`, no `VkImage` in them.
3. The **hot record is backend-specific; the cold record is mostly backend-agnostic** (your `TextureDesc`/`MeshDesc`/`ShaderDesc` are already common). That split decides what can live in a shared interface.
4. The renderer doesn't read hot data. It builds a **sorted array of `DrawItem`s (handles + sort key)** and hands it to `device.Submit(...)`. The draw loop runs *inside* the backend, where it reads its own pools directly.
5. **One factory function** is the only place that switches on `RenderingAPI`. That replaces the three copy-pasted `m_backend != OpenGl` checks.
6. Bonus: a `NullDevice` (pools of trivial records, no GL) lets you test handle flow and renderer logic without a GL context.

---

## 1. Layering and dependencies

```
                ┌───────────────────────────────────────────────┐
                │ Renderer / Scene / Materials / Mesh / Camera   │   backend-agnostic
                │  holds: Handle<Tag>, DrawItem, IRenderDevice&  │
                └───────────────┬───────────────────────────────┘
                                │ includes only
                                ▼
                ┌───────────────────────────────────────────────┐
                │ Core/  Handle.h  RenderTypes.h  IRenderDevice.h│   no GL, no Vulkan, no SDL window
                └───────────────┬───────────────────────────────┘
                                │ implemented by
        ┌───────────────────────┼───────────────────────────┐
        ▼                       ▼                           ▼
 Backends/OpenGL/         Backends/Vulkan/ (later)     Backends/Null/ (tests)
  GLDevice                 VkDevice                     NullDevice
  GLTypes.h (Hot/Cold)     VkTypes.h                    trivial records
  GL*Ops.cpp               Vk*Ops.cpp
        ▲
        │ the only file that includes GLDevice.h
 Core/DeviceFactory.cpp   ← the single `switch (RenderingAPI)`
```

Why this shape matters:
- **Compile firewall.** Renderer code never includes `glad.h`, so editing GL code recompiles only the GL backend, and a Vulkan build can't accidentally call GL.
- **One dependency direction.** Backends depend on Core; Core never depends on a backend (the factory is the single, deliberate exception, and it only needs the backends' public headers).
- **ResourcePool is shared infrastructure** (a template in `Core/` or `Pool/`); each backend instantiates it with its own `Hot` type.

---

## 2. The real design problem

The previous guide's draw walkthrough read hot data from the renderer:

```cpp
const GLShaderHot* s{rm.Get(item.shader)};    // renderer needs the GL type!
```

With a backend-agnostic renderer that can't compile: `GLShaderHot` is a GL type. There are four ways out. This is the core decision of D5 #2.

### S1 — Where does the draw loop live?

| Option | How | Pros | Cons |
|---|---|---|---|
| **A. Batch submit** | Renderer sorts `DrawItem`s (handles + sort key) and calls `device.Submit(span)`. The loop runs in the backend. | One virtual call per batch/pass. Backend reads its own pools directly, perfect locality. Matches Vulkan's "record a command buffer" model. Renderer stays GL-free. | Each backend has its own loop (share redundant-bind logic through a helper). Renderer can't peek at hot fields (see 2.1 for what to do). |
| **B. Per-draw virtual** | `device.DrawIndexed(mesh, shader, texture, …)` per item. | Simplest to write and debug. The device object is one hot object, so the virtual call is cheap (a well-predicted indirect call is on the order of a direct call, minus inlining). | Backend can't see "what comes next" for batching; per-draw overhead is small but nonzero; harder to evolve into command recording. |
| **C. Recorded command stream** | Renderer writes `Cmd{opcode, handles…}` into a linear buffer (a good fit for your per-frame arena), device executes it at end of frame. | Decouples recording from execution; enables threaded recording, merging, reordering. Closest to modern APIs. | Most to build; you need an opcode set and a decoder. |
| **D. Downcast at the boundary** | Renderer holds `GLDevice&` next to `IRenderDevice&` and reads `GLDevice::Get(handle)`. | Zero ceremony for GL-only code. | Leaks the backend into the renderer; every Vulkan feature then needs a parallel path. Fine as a temporary scaffold, not as the end state. |

Lean: **A**, built so that C is a natural later step: a `DrawItem` array is already a command stream with one opcode. Use D only as a scaffold while porting.

### 2.1 "But the renderer needs some asset data"

Sort what the renderer might ask for:

| Needed by | Example | Where it lives | How the renderer gets it |
|---|---|---|---|
| Culling, bounds | Mesh AABB | Backend-agnostic metadata | Keep in the common cold record, or in the CPU-side `AssetManager` data you already have. `device.GetDesc(handle)` is a slow-path query. |
| UI / layout | Texture width/height | `TextureDesc` | `GetDesc` |
| Sorting | Which shader/texture/mesh | The handles themselves | Handle index goes straight into the sort key; no lookup at all |
| Drawing | GL ids, VAO, index count | Backend-specific hot record | Never leaves the backend; read inside `Submit` |

Rule of thumb: **if the renderer wants a hot field, either promote it into the common info struct (if every backend has it) or move that code into the backend.** If neither feels right, the logic probably belongs in the backend.

### S2 — Interface style

| Option | Pros | Cons |
|---|---|---|
| Abstract class `IRenderDevice` with typed virtuals per asset kind | Familiar, type-safe, easy to mock (`NullDevice`) | One virtual per asset kind × operation; header grows as you add asset types |
| Opaque `Device*` plus free functions (`CreateTexture(Device*, …)`), implemented by a per-backend dispatch | Same call shape as bgfx/sokol; easy to wrap in C | You write the dispatch yourself; less idiomatic C++ |
| Struct of function pointers | Swappable at runtime without inheritance | Easy to leave a pointer null; unchecked signatures |

Lean: **abstract class**. Mark concrete devices `final` (`class GLDevice final : public IRenderDevice`) so calls through a `GLDevice&` devirtualize.

### S3 — Create/destroy shape: plain virtual vs non-virtual interface (NVI)

| Option | Pros | Cons |
|---|---|---|
| Public virtuals directly | Least code | Every backend repeats validation, logging, handle checks; default arguments on virtuals are a trap (section 8) |
| **NVI**: public non-virtual `CreateTexture` validates descs and logs, then calls protected virtual `DoCreateTexture` | Shared checks in one place; no default args on virtuals; stable public API | A second layer of functions to write |

Lean: **NVI** once you have two backends or more than ~3 asset kinds. Plain virtuals while you only have GL is acceptable.

### S4 — Do you give users RAII back?

You're deleting `unique_ptr<ITexture>`. If you miss automatic cleanup:

```cpp
template <typename Tag>
class ScopedHandle {           // move-only
  IRenderDevice* m_dev{nullptr};
  Handle<Tag>    m_h{};
 public:
  ScopedHandle() = default;
  ScopedHandle(IRenderDevice& d, Handle<Tag> h);
  ScopedHandle(ScopedHandle&&) noexcept;
  ScopedHandle& operator=(ScopedHandle&&) noexcept;
  ~ScopedHandle();             // calls m_dev->Destroy(m_h) if valid
  Handle<Tag> Get() const;
  Handle<Tag> Release();
};
```

| Pros | Cons |
|---|---|
| Ownership is explicit in types, no leaks from early returns | Destructor talks to the device, so it must run on the render thread and before the device dies |
| Costs 16 bytes per owner, not an allocation per asset | Easy to over-use: most assets are owned by the pool/asset manager, not by individual objects |

Lean: skip it at first. Assets are owned by the device pools and freed in bulk or by explicit `Destroy`. Add `ScopedHandle` only where a clear single owner exists (e.g. a render target owned by a pass).

### S5 — Backend selection

One function, in one `.cpp`:

```cpp
std::unique_ptr<IRenderDevice> CreateRenderDevice(RenderingAPI api,
                                                  const DeviceDesc& desc,
                                                  std::string* errorLog);
```

`switch (api)`: `OpenGl → GLDevice::Create(desc, errorLog)`, `Vulkan → "not implemented"`, `Null → NullDevice`. Nothing else in the engine checks `RenderingAPI`.

---

## 3. Prototypes

```cpp
// ---- Core/RenderTypes.h -------------------------------------------------
namespace Eng {

enum class RenderingAPI : uint8_t { Null, OpenGl, Vulkan };

// TextureDesc, MeshDesc, ShaderDesc, TextureSource already exist; they stay backend-agnostic.

struct DrawItem {
  uint64_t      sortKey;          // renderer packs shader|texture|mesh (and depth bits) here
  MeshHandle    mesh;
  ShaderHandle  shader;
  TextureHandle texture;
  uint32_t      instanceCount{1};
  uint32_t      objectIndex{0};    // index into a per-frame object-data array (how that data
                                   // reaches the shader is a separate guide)
};

struct DeviceDesc {
  uint32_t maxTextures{4096}, maxMeshes{4096}, maxShaders{256};
  uint32_t framesInFlight{2};
  // window / context handles come from the platform layer, not here
};

// ---- Core/IRenderDevice.h ----------------------------------------------
class IRenderDevice {
 public:
  virtual ~IRenderDevice() = default;
  virtual RenderingAPI Api() const = 0;

  // Creation. Invalid handle = failure; reason goes to errorLog if provided.
  // NOTE: no default arguments on virtuals (see section 8); callers pass nullptr.
  virtual TextureHandle CreateTexture(const TextureDesc&, const TextureSource*, std::string* errorLog) = 0;
  virtual ShaderHandle  CreateShader (const ShaderDesc&,                        std::string* errorLog) = 0;
  virtual MeshHandle    CreateMesh   (const MeshDesc&,                          std::string* errorLog) = 0;

  virtual void Destroy(TextureHandle) = 0;
  virtual void Destroy(ShaderHandle)  = 0;
  virtual void Destroy(MeshHandle)    = 0;

  // Slow-path queries (cold, backend-agnostic data). nullptr if the handle is stale.
  virtual const TextureDesc* GetDesc(TextureHandle) const = 0;
  virtual const MeshDesc*    GetDesc(MeshHandle)    const = 0;
  virtual const ShaderDesc*  GetDesc(ShaderHandle)  const = 0;

  // Frame protocol.
  virtual void BeginFrame(uint64_t frameIndex) = 0;               // flushes deferred deletes
  virtual void Submit(std::span<const DrawItem> sortedItems) = 0; // the hot loop lives in the backend
  virtual void EndFrame() = 0;
};

std::unique_ptr<IRenderDevice> CreateRenderDevice(RenderingAPI, const DeviceDesc&, std::string* errorLog);

// ---- Backends/OpenGL/GLTypes.h -----------------------------------------
struct GLTextureHot  { GLuint id; uint16_t width, height; uint8_t format, mips, flags, pad; };
struct GLMeshHot     { GLuint vao; uint32_t indexCount; uint8_t indexType, topology; uint16_t pad; };
struct GLShaderHot   { GLuint program; };

// Cold records reuse the common descriptors + debug info:
struct TextureCold   { TextureDesc desc; std::string debugName; std::filesystem::path source; };
struct MeshCold      { MeshDesc    desc; std::string debugName; };
struct ShaderCold    { ShaderDesc  desc; std::string debugName; };

// ---- Backends/OpenGL/GLDevice.h ----------------------------------------
class GLDevice final : public IRenderDevice {
 public:
  static std::unique_ptr<GLDevice> Create(const DeviceDesc&, std::string* errorLog);
  ~GLDevice() override;                       // delete any leftover GL objects, warn in debug

  RenderingAPI Api() const override { return RenderingAPI::OpenGl; }
  /* … overrides of everything above … */

 private:
  // Ops: thin wrappers around what your GLTexture::Create etc. do today,
  // writing into the records instead of returning an owning object.
  bool CreateTextureObjects(const TextureDesc&, const TextureSource*, GLTextureHot&, std::string* err);
  // … same for mesh and shader …

  ResourcePool<TextureTag, GLTextureHot, TextureCold> m_textures;
  ResourcePool<MeshTag,    GLMeshHot,    MeshCold>    m_meshes;
  ResourcePool<ShaderTag,  GLShaderHot,  ShaderCold>  m_shaders;

  struct PendingDelete { enum class Kind : uint8_t { Texture, Mesh, Shader } kind; GLuint id; uint64_t retireFrame; };
  std::vector<PendingDelete> m_pending;
  uint64_t m_frame{0};
  uint32_t m_framesInFlight{2};

  // Redundant-bind elimination, used inside Submit
  GLuint m_boundProgram{0};
  GLuint m_boundVao{0};
  GLuint m_boundTexture0{0};
};
```

---

## 4. Call flows

**Create**

```
caller ──► device.CreateTexture(desc, src, &err)           (1 virtual call)
              │ GLDevice: CreateTextureObjects(...)         glCreateTextures, glTextureStorage2D, upload
              │ ok?  no → fill err, return Handle{}         (nothing inserted into the pool)
              ▼ yes
           m_textures.Insert(hot, TextureCold{desc, …})  ──► Handle{index, generation}
```

**Destroy**

```
caller ──► device.Destroy(handle)
              │ m_textures.Remove(handle) → optional<GLTextureHot>   (stale handle → nullopt, ignore + log)
              ▼
           m_pending.push_back({Texture, hot.id, m_frame + m_framesInFlight})
BeginFrame(n): delete every pending entry with retireFrame <= n   (glDeleteTextures)
```

**Submit**

```
Renderer: build DrawItems → compute sortKey → std::sort → device.Submit(span)     (1 virtual call per batch)
GLDevice::Submit:
   for item in span:
       s = m_shaders.TryGetHot(item.shader)   ┐ stale handle → skip (log once) or use a fallback asset
       t = m_textures.TryGetHot(item.texture) │
       m = m_meshes.TryGetHot(item.mesh)      ┘
       if (s->program != m_boundProgram) glUseProgram(...)
       if (t->id != m_boundTexture0)     glBindTextureUnit(0, ...)
       if (m->vao != m_boundVao)         glBindVertexArray(...)
       glDrawElementsInstanced(...)
```

---

## 5. Per-backend hot record sizes

Hot records differ per backend, so size targets are per backend:

| Backend | Texture hot (example fields) | Target size |
|---|---|---|
| OpenGL | `GLuint id`, w, h, format, mips, flags | 12 B + 2 B generation → pad to 16 B |
| Vulkan (later) | `VkImage`, `VkImageView`, allocation handle, layout, w/h/format | probably 32–64 B; keep it a power of two and `static_assert` it |

The pool template doesn't care. Each backend's `static_assert(sizeof(Slot) == N)` is how you notice a regression.

---

## 6. Step-by-step migration (always compiling)

Strangler approach: the old `ResourceManger` keeps working while the new device grows beside it.

1. **Core headers.** Create `Handle.h`, `RenderTypes.h` (move `DrawItem`, `DeviceDesc`, and the existing `*Desc`/`TextureSource` types here if they aren't already backend-agnostic), and `IRenderDevice.h`. *Check:* these compile with no `glad`/SDL includes (try compiling each in isolation).
2. **`ResourcePool.h`** with its tests (see the other guide).
3. **`NullDevice`.** Pools of a trivial `struct NullHot { uint32_t dummy; }`. `Submit` just counts items. *Check:* handle create/destroy/stale-lookup tests run with no GL context.
4. **`GLTypes.h`** with the hot/cold records and `static_assert`s.
5. **`GLDevice` for shaders only.** Smallest hot record (4 B). Port the body of `GLShader::Create` into `CreateShaderObjects`; `Destroy` → `Remove` + pending queue; `BeginFrame` → flush. Keep the old `ResourceManger::CreateShader` until its callers are moved.
6. **Move shader callers** to `device.CreateShader` and store `ShaderHandle`.
7. **Repeat for textures, then meshes.** One asset kind per commit.
8. **`DeviceFactory.cpp`.** Replace construction of `ResourceManger` with `CreateRenderDevice(api, desc, &err)`.
9. **`GLDevice::Submit`.** First version: plain loop, no bind cache. Then add the state cache. Then add sort keys in the renderer.
10. **Delete** `ITexture`, `IShader`, `IMesh`, `ResourceManger`. Rename/move files (table below).
11. **Debug teardown check:** `~GLDevice` asserts each pool is empty, or warns and deletes leftovers by `ForEachLive`.

### Folder layout and mapping

I only know the three include paths from your snippet, so treat the left column as a guess. If you paste the real tree I'll turn this into an exact move list or script.

| Now (as seen in your includes) | Target |
|---|---|
| `ResourceManger.h/.cpp` | removed; replaced by `Core/IRenderDevice.h` + `Backends/OpenGL/GLDevice.*` |
| `Engine/Renderer/DeviceAssets/Texture/GLTexture.*` | `Engine/Renderer/Backends/OpenGL/Resources/GLTextureOps.*` (+ record types in `GLTypes.h`) |
| `Engine/Renderer/DeviceAssets/Mesh/GlMesh.*` | `Engine/Renderer/Backends/OpenGL/Resources/GLMeshOps.*` |
| `Engine/Renderer/DeviceAssets/Shader/GlShader.*` | `Engine/Renderer/Backends/OpenGL/Resources/GLShaderOps.*` |
| `ITexture/IMesh/IShader` | removed |
| `TextureDesc/MeshDesc/ShaderDesc/TextureSource` | `Engine/Renderer/Core/RenderTypes.h` (or `Core/Descs/*.h`) |
| (new) | `Engine/Renderer/Core/{Handle.h, IRenderDevice.h, DeviceFactory.cpp}`, `Engine/Renderer/Pool/ResourcePool.h`, `Engine/Renderer/Backends/Null/NullDevice.*` |

---

## 7. Tests this unlocks

With `NullDevice` and no GL context:

- Create → valid handle; `GetDesc(handle)` returns the descriptor you passed.
- Destroy → `GetDesc(handle)` returns `nullptr`; creating again reuses the slot with a different generation.
- `Submit` with a stale handle in the array doesn't crash and is reported.
- Renderer sort-key code: given a set of handles, order is (shader, texture, mesh) as intended.
- Deferred delete: after N `BeginFrame` calls an object queued for deletion is actually retired (expose a counter on `NullDevice`).

GL-specific behaviour (does the texture upload work, do shaders compile) is still tested by running `GLDevice` in a real context; a small test window that creates, draws and destroys one of each is enough.

---

## 8. Pitfalls

- **Default arguments on virtual functions are bound statically.** `virtual … CreateMesh(…, std::string* errorLog = nullptr)` in the base and an override without the default (or with a different one) means the default depends on the *static type of the pointer you call through*. Scott Meyers' *Effective C++* has an item on this. Fix: no defaults on virtuals; use NVI (S3), or give callers an overload helper on the base class. This is also the root of the `= nullptr`-on-the-definition oddity in the original `CreateMesh`.
- **GL types leaking into Core.** `GLuint` in `IRenderDevice.h` drags `glad.h` into every translation unit. Keep handles opaque.
- **Pointers from pools invalidated by Create/Destroy during Submit.** Queue creates/destroys outside the draw pass.
- **Device destroyed after the GL context.** `~GLDevice` calls `glDelete*`; it must run while the context is current. Order: devices before the window/context.
- **Threading.** Every `IRenderDevice` call happens on the thread that owns the GL context. When you add loader threads, they produce CPU-side data (a `TextureSource`) and the render thread does the creation.
- **Handles across devices.** Handle indices are per-pool; handing a handle from device A to device B is a bug. In debug builds you can stamp a device id into the unused bits or an assert-only member.
- **Leaking `final`-less devices.** Mark concrete devices `final` so calls through a `GLDevice&` devirtualize, and the compiler can warn on accidental overrides.
- **Per-draw virtual calls are not a disaster**, just a missed batching opportunity. Don't contort the design to avoid them in the first working version.

---

## 9. What you gain, what you pay

| Gain | Pay |
|---|---|
| Renderer is backend-agnostic and GL-free | An interface to keep stable as asset kinds grow (typed virtuals per kind) |
| No per-asset vptr or heap block; pools stay contiguous | Backend-specific code duplicated per backend (draw loop, state cache); share helpers |
| Vulkan can slot in as a second `IRenderDevice` | Some data (hot fields) intentionally invisible outside the backend |
| `NullDevice` testing without a GPU | You must keep `NullDevice` in sync with the interface |
| One place that switches on `RenderingAPI` | A factory function and a `DeviceDesc` to maintain |

---

## 10. References

Titles and authors are from memory; search for them rather than trusting my wording.

- **bgfx** (github.com/bkaradzic/bgfx): handle-based public API (`createTexture`, `createVertexBuffer`) over per-backend renderers. Read the public header, then the renderer implementations side by side.
- **sokol_gfx.h** (github.com/floooh/sokol): C-style handles and pools per backend, and how backends sit behind one API.
- **Diligent Engine** (github.com/DiligentGraphics/DiligentCore): the contrasting design with per-object virtual interfaces (`IRenderDevice`, `IDeviceContext`, `ITexture`), useful for seeing what trade-offs that choice makes.
- **Bitsquid/Stingray**: "Stateless, layered, multi-threaded rendering" blog series (Tobias Persson): the command-stream idea behind option C.
- **Herb Sutter**, *Virtuality* (C/C++ Users Journal, 2001): the Non-Virtual Interface idiom.
- **Scott Meyers**, *Effective C++* (3rd ed.): never redefine an inherited default parameter value.
- **Christer Ericson**, *Order your graphics draw calls around!* (realtimecollisiondetection.net): sort keys for the `DrawItem` array.
- Companion guide: `resource-storage-and-cache-locality.md` (handles, pools, hot/cold split).
