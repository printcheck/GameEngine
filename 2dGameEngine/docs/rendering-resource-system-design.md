# Rendering Resource System: System Design and Teaching Guide

> **Direction update:** your `Handle` draft lists buffers, textures, shaders, pipelines and bind groups, which is the pipeline route rather than the mesh/program route described in sections 3.2 to 3.5 and 9. `pipelines-and-bind-groups.md` (sections 2 and 9) lists exactly what changes. The pools, contracts, validation, deferred deletion, state cache, testing ideas and milestones 0 to 3 here still apply unchanged. If the jargon is new, start with `cpp-structure-and-design-primer.md`.

This is the **canonical** design. The six earlier guides each explain one piece in depth; this one fixes the requirements, shows how the pieces connect, reconciles the places where the guides disagree, gives a build order, and teaches the C++ and software-design ideas behind each choice. Where this document and an earlier guide disagree, this one wins (section 8 lists every difference).

Code is prototype-only (you write the implementations) and uses brace initialization. `=` appears only where C++ requires it: default arguments, `= default`/`= delete`/`= 0`, `using` aliases and enumerator values.

---

## Contents

0. TL;DR and how the guides fit together
1. Requirements
2. High-level design
3. Canonical data model and API contracts
4. Deep dives
5. Scale and reliability
6. Trade-off analysis
7. Decisions that are still yours
8. Reconciliation with the earlier guides
9. Build order, with what each step teaches
10. Teaching: C++ concepts
11. Teaching: software-design principles
12. What I'd revisit as the system grows
13. References
14. Pieces not yet designed (the backlog of guides)

---

## 0. TL;DR and how the guides fit together

**The design in one paragraph.** The renderer never holds pointers to GPU things. It holds small **handles** (index plus generation). A backend-specific **device** (`GLDevice`, later `VkDevice`) owns **pools** of tiny **hot records** (what the draw loop reads) next to **cold records** (what tools and destruction need). The renderer builds a sorted array of `DrawItem`s (handles plus a sort key) and calls `device.Submit(items)` once per batch. The only virtual calls are on the device, per create/destroy and per batch, never on asset memory. Inputs are validated once at the boundary, and failures return an invalid handle plus a message.

**Five ideas to hold on to**

1. **Handles, not pointers**, so stale use is detectable and storage is free to move or be reloaded.
2. **Hot/cold split**, so the draw loop touches only what it needs.
3. **The abstraction boundary is the device**, so the renderer stays free of GL and a second backend adds code instead of edits.
4. **Validate at the edge, trust inside**, so asserts mean "bug" and errors mean "bad input".
5. **Build the smallest vertical slice first** (a triangle through the whole path), then widen.

**Reading order**

| # | Guide | Role now |
|---|---|---|
| 1 | `rendering-resource-system-design.md` (this) | Canonical contracts, flow, build order, teaching |
| 2 | `resource-storage-and-cache-locality.md` | The *why* of handles, pools, hot/cold. Concepts still valid |
| 3 | `render-device-abstraction.md` | The *why* of the device boundary and draw-loop options. Concepts valid, names superseded |
| 4 | `descriptors-review.md` | Descriptor changes (input vs storage, flags, buffers). Valid |
| 5 | `glmesh-port.md`, `glmesh-restructure.md` | Mesh port, mapped to your real code |
| 6 | `glshader-to-program-port.md` | Shader to program port |
| 7 | `cpp-tips-tricks-and-references.md` | Practical C++ habits, tooling and references |
| 8 | `cpp-custom-data-structures-and-allocators.md` | Arena, pool, ring, fixed vector, sparse set, flat hash map |
| 9 | `pipelines-and-bind-groups.md` | Handle review, pipeline route, staged plan (supersedes the mesh/program parts) |
| 0 | `cpp-structure-and-design-primer.md` | Start here if the jargon is new: structure, design habits, glossary |

---

## 1. Requirements

### 1.1 Functional

| ID | Requirement |
|---|---|
| F1 | Create and destroy textures, meshes and programs (buffers later) from backend-agnostic descriptors |
| F2 | Refer to resources by handle; detect a stale or invalid handle instead of crashing |
| F3 | Draw an ordered list of items (`DrawItem`) in one call |
| F4 | Validate descriptors and report readable errors without crashing |
| F5 | Destroy GPU objects safely (deferred), including when a frame may still use them |
| F6 | Query read-only info about a resource (size, counts, name) |
| F7 | Attach debug names; expose per-frame statistics |
| F8 | *(later)* Reload shaders and textures in place under the same handle |

### 1.2 Non-functional

| ID | Requirement | How it is met |
|---|---|---|
| N1 | Draw loop: no heap allocation, no hashing, no virtual calls on asset memory | Pool lookup by index; batch submit |
| N2 | Cache-friendly: contiguous records, hot records at most 16 bytes on GL | Hot/cold split, `static_assert` on sizes |
| N3 | Safety: use-after-destroy is detected, not undefined behaviour | Generation check on every lookup |
| N4 | Portability: renderer compiles with no GL headers; a new backend adds files | `IRenderDevice` in Core, one factory switch |
| N5 | Testability: logic runs without a GPU | `NullDevice`, pure validators |
| N6 | Debuggability: every failure has a message; GL errors are surfaced | `errorLog`, debug callback, object labels |
| N7 | Learnability and size: one developer, each piece small enough to hold in your head | Few concepts, strangler migration |

### 1.3 Constraints and assumptions

- C++20 (your descriptors already use `std::span`), OpenGL 4.5 core with DSA, GLAD, SDL3 for the window and context.
- One render thread owns the GL context. Everything in this design is single-threaded.
- Solo project where learning matters as much as shipping, so I favor designs that teach something and can be built in small steps.
- Namespace `Eng` everywhere (several descriptors are currently global).
- **Assumptions I can't verify from here:** how your `AssetId` and `AssetManager` hand data to the renderer; whether an `IMesh`-style interface is used outside the files I've seen; Windows vs Linux toolchain.

### 1.4 Non-goals for now

Multithreaded command recording, bindless textures, GPU-driven rendering, a render graph, a scene graph, async streaming, and an actual Vulkan backend. The design leaves room for each but builds none.

---

## 2. High-level design

### 2.1 Layers and the dependency rule

```
┌──────────────────────────────────────────────────────────────────┐
│ Game / Scene        objects hold MeshHandle, ProgramHandle, ...  │
│                     Transform, Camera3D                          │
├──────────────────────────────────────────────────────────────────┤
│ Asset layer (CPU)   AssetManager, AssetId, CPU copies of data    │
│                     decides WHEN to create/destroy GPU resources │
├──────────────────────────────────────────────────────────────────┤
│ Renderer            backend-agnostic: builds DrawItems, sorts,   │
│                     calls device.Submit                          │
╞══════════════════════════════════════════════════════════════════╡
│ CORE (the contract) Handle, Desc/Info types, DrawItem,           │
│                     IRenderDevice, ValidateXDesc, DeviceCaps     │
╞══════════════════════════════════════════════════════════════════╡
│ Backends            GLDevice | VkDevice (later) | NullDevice     │
│                     pools, state cache, deferred delete, GL ops  │
├──────────────────────────────────────────────────────────────────┤
│ Platform            SDL3 window and context, GLAD, driver        │
└──────────────────────────────────────────────────────────────────┘
```

**Dependency rule:** code may depend on layers *above the line it sits under* only through Core. Specifically, Game, Asset and Renderer include Core and nothing from Backends; Backends include Core and Platform; Core includes only the standard library and your math types. The single exception is `DeviceFactory.cpp`, the one file that includes backend headers.

Why it matters: the day the renderer includes `glad.h`, you have lost the ability to add Vulkan without editing the renderer, and every GL tweak recompiles the world.

### 2.2 Data flows

**Load time (rare, can be slow)**

```
file ──► Asset layer parses ──► CPU data (MeshData: bytes + layout)
         │  builds MeshDesc (spans into that CPU data)
         ▼
   device.CreateMesh(desc, &err)
         │  1. ValidateMeshDesc(desc, caps)        Core, no GL
         │  2. DoCreateMesh → GLMeshCreate         GL calls, GL error check
         │  3. pool.Insert(hot, cold)              returns {index, generation}
         ▼
   MeshHandle  ──► stored by the scene object / material (non-owning copy)
```

**Every frame (hot path)**

```
BeginFrame(n)    flush deferred deletes whose retire frame <= n
Renderer         for each visible object: DrawItem{sortKey, mesh, program, texture, instances, objectIndex}
                 sort items by sortKey              (one std::sort per frame, items live in a reused vector)
device.Submit(items)         ← one virtual call
   GLDevice::Submit          for each item: pool lookups → bind only what changed → draw
EndFrame()       hook (stats, fences later); the window swap stays in the platform layer
```

**Destroy**

```
owner ──► device.Destroy(handle)
            pool.Remove(handle) → Removed{hot, cold}        stale handle: log, return
            push {GL names, retireFrame = frame + framesInFlight} to the pending list
BeginFrame(n+k)  glDelete* calls run here
```

### 2.3 Ownership rules

| Thing | Owner | Borrowers | Lifetime |
|---|---|---|---|
| CPU asset data | Asset layer | The descriptor spans, *during* `CreateX` only | Until unloaded |
| GPU resource | A device pool slot | Anyone holding its handle (non-owning) | Until `Destroy(handle)` |
| Handle | Nobody; it is a plain value | Copied freely | A handle can outlive its resource; the generation check catches that |
| `DrawItem` array | Renderer (reused per-frame vector or arena) | `Submit`, for one call | One frame |
| `IRenderDevice` | Application (`unique_ptr`) | Everyone via reference | Must outlive every handle holder and be destroyed *before* the GL context |

**Symmetry rule:** the layer that calls `Create` is the layer that calls `Destroy`. If you can't say who destroys a resource, the design has a hole.

### 2.4 One end-to-end walkthrough (the first triangle)

1. App creates the SDL window and GL context, calls `CreateRenderDevice(RenderingAPI::OpenGl, desc, &err)`. The factory builds `GLDevice`, which loads caps and installs the debug callback.
2. Asset layer builds a `ProgramDesc` (vertex and fragment GLSL bytes) and calls `device.CreateProgram`. Validation passes; `GLProgramCreate` compiles, links, deletes the stages; the pool returns a `ProgramHandle`.
3. Asset layer builds a `MeshDesc` (three vertices, a layout) and calls `device.CreateMesh`. You get a `MeshHandle`.
4. Each frame the renderer builds one `DrawItem{mesh, program}`, then `Submit` binds the program and VAO and draws.
5. At shutdown the owner destroys its handles, runs `BeginFrame` enough times to flush, and destroys the device while the context is still current. A debug build reports any pool that still has live slots.

Everything else in this document is a refinement of one of these five steps.

---

## 3. Canonical data model and API contracts

### 3.1 Handle and pool (Core)

```cpp
namespace Eng {

template <typename Tag>
struct Handle {
  std::uint16_t index{0};
  std::uint16_t generation{0};                       // 0 means invalid
  [[nodiscard]] constexpr bool IsValid() const { return generation != 0; }
  friend constexpr bool operator==(Handle, Handle) = default;
};

using TextureHandle = Handle<struct TextureTag>;
using MeshHandle    = Handle<struct MeshTag>;
using ProgramHandle = Handle<struct ProgramTag>;
using BufferHandle  = Handle<struct BufferTag>;       // arrives at milestone 8

template <typename Hot, typename Cold>
struct Removed { Hot hot; Cold cold; };

template <typename Tag, typename Hot, typename Cold>
class ResourcePool {
 public:
  explicit ResourcePool(std::uint32_t capacity);

  Handle<Tag>                       Insert(const Hot& hot, Cold&& cold);   // invalid handle if full
  std::optional<Removed<Hot, Cold>> Remove(Handle<Tag> h);                 // moves cold out; nullopt if stale
  bool                              Contains(Handle<Tag> h) const;

  Hot*        TryGetHot(Handle<Tag> h);          // nullptr if stale
  const Hot*  TryGetHot(Handle<Tag> h) const;
  Cold*       TryGetCold(Handle<Tag> h);
  const Cold* TryGetCold(Handle<Tag> h) const;

  template <class Fn> void ForEachLive(Fn&& fn);  // slow path only
  std::uint32_t LiveCount() const;
  std::uint32_t Capacity() const;

 private:
  struct Slot { Hot hot; std::uint16_t generation{1}; };
  std::vector<Slot>          m_slots;
  std::vector<Cold>          m_cold;              // same index as m_slots
  std::vector<std::uint32_t> m_freeList;          // stack of free indices
  std::uint32_t              m_live{0};
};

}  // namespace Eng
```

### 3.2 Descriptors (input) and infos (stored)

Descriptors are **input**: spans and views are valid only during the `Create` call. Infos are **storage**: they own their data.

| Kind | Descriptor (input) | Info (cold record, owns data) | Hot record (GL) |
|---|---|---|---|
| Mesh | `MeshDesc` (vertices, indices, attributes, stride, topology, name) | `MeshInfo` (attributes copied, counts, index type, topology, bounds, name) | `GLMeshHot` 12 B |
| Texture | `TextureDesc` + `TextureSource` | `TextureInfo` (desc copy + name) | `GLTextureHot` 12 B |
| Program | `ProgramDesc` (list of `ShaderStageDesc`) | `ProgramInfo` (name, stage mask, isCompute) | `GLProgramHot` 4 B |
| Buffer | `BufferDesc` + initial data | `BufferInfo` (desc copy, name, mapped pointer) | `GLBufferHot` 12 B |

Details for each are in `descriptors-review.md` (sections 2 to 5, 8).

### 3.3 Device interface (Core)

```cpp
namespace Eng {

struct DeviceCaps {
  std::uint32_t maxVertexAttribs{0};
  std::uint32_t maxTextureSize{0};
  std::uint32_t maxTextureUnits{0};
  std::uint32_t maxUniformBlockSize{0};
  std::uint32_t maxStorageBlockSize{0};
  bool          supportsSpirv{false};
};

struct DrawItem {
  std::uint64_t sortKey{0};
  MeshHandle    mesh{};
  ProgramHandle program{};
  TextureHandle texture{};            // placeholder: becomes a MaterialHandle (section 7)
  std::uint32_t instanceCount{1};
  std::uint32_t objectIndex{0};       // index into per-frame object data (section 7)
};

class IRenderDevice {
 public:
  virtual ~IRenderDevice() = default;
  IRenderDevice(const IRenderDevice&)            = delete;
  IRenderDevice& operator=(const IRenderDevice&) = delete;

  // Public, non-virtual: validate (Core) then call the backend's DoCreate.
  [[nodiscard]] TextureHandle CreateTexture(const TextureDesc&, const TextureSource*, std::string* errorLog = nullptr);
  [[nodiscard]] MeshHandle    CreateMesh   (const MeshDesc&,                          std::string* errorLog = nullptr);
  [[nodiscard]] ProgramHandle CreateProgram(const ProgramDesc&,                       std::string* errorLog = nullptr);

  virtual RenderingAPI Api() const = 0;
  const DeviceCaps&    Caps() const { return m_caps; }

  virtual void Destroy(TextureHandle) = 0;
  virtual void Destroy(MeshHandle)    = 0;
  virtual void Destroy(ProgramHandle) = 0;

  virtual const TextureInfo* GetInfo(TextureHandle) const = 0;    // nullptr if stale
  virtual const MeshInfo*    GetInfo(MeshHandle)    const = 0;
  virtual const ProgramInfo* GetInfo(ProgramHandle) const = 0;

  virtual void BeginFrame(std::uint64_t frameIndex) = 0;
  virtual void Submit(std::span<const DrawItem> sortedItems) = 0;
  virtual void EndFrame() = 0;

 protected:
  IRenderDevice() = default;
  virtual TextureHandle DoCreateTexture(const TextureDesc&, const TextureSource*, std::string* errorLog) = 0;
  virtual MeshHandle    DoCreateMesh   (const MeshDesc&,                          std::string* errorLog) = 0;
  virtual ProgramHandle DoCreateProgram(const ProgramDesc&,                       std::string* errorLog) = 0;

  DeviceCaps m_caps;
};

std::unique_ptr<IRenderDevice> CreateRenderDevice(RenderingAPI, const DeviceDesc&, std::string* errorLog);

}  // namespace Eng
```

### 3.4 Contracts (what every caller and implementer can rely on)

| Call | Preconditions | Postconditions | Failure behaviour |
|---|---|---|---|
| `CreateX(desc, err)` | Render thread; context current; not inside `Submit`; desc spans valid for the call | Valid handle: usable in the next `Submit`. The device keeps no pointer into `desc` | Invalid handle returned; `err` set if non-null; nothing inserted into the pool; no GL object leaked |
| `Destroy(h)` | Render thread | Slot generation bumped; GL objects queued for deletion | Stale or invalid handle: log a warning and return (no crash) |
| `GetInfo(h)` | None beyond thread | Pointer valid until the next `Create` or `Destroy` | `nullptr` if stale |
| `BeginFrame(n)` | `n` strictly increasing | All pending deletes with `retireFrame <= n` have run | n/a |
| `Submit(items)` | Items already sorted by the caller; no `Create`/`Destroy` during the call | Every item with valid handles is drawn | Item with a stale handle is skipped, counted in stats, and logged once per handle |
| Device destructor | GL context still current | All pending deletes run; leftover live slots are reported (debug) and deleted | n/a |

### 3.5 GL backend records (Backends/OpenGL)

```cpp
struct GLMeshHot {            // 12 B; Slot = 16 B with the generation
  std::uint32_t drawCount{0};   // indexCount if indexed, else vertexCount
  std::uint32_t vao{0};
  IndexType     indexType{IndexType::None};
  Topology      topology{Topology::Triangles};
  std::uint8_t  flags{0};
  std::uint8_t  pad{0};
};
struct GLProgramHot { std::uint32_t program{0}; };          // slot = 8 B
struct GLTextureHot { std::uint32_t id{0}; std::uint16_t width{0}, height{0}; std::uint8_t format{0}, mips{0}, flags{0}, pad{0}; };
static_assert(sizeof(GLMeshHot) == 12 && sizeof(GLProgramHot) == 4 && sizeof(GLTextureHot) == 12);
```

---

## 4. Deep dives

### 4.1 Pool invariants (write these as asserts and as tests)

| # | Invariant |
|---|---|
| I1 | A handle is live exactly when `handle.generation != 0` and `handle.index < capacity` and `slot[index].generation == handle.generation` |
| I2 | The free list holds each dead index exactly once; a live index is never in it |
| I3 | Hot slot `i` and cold entry `i` always describe the same resource |
| I4 | `Remove` increments the slot generation; wrap-around skips 0 |
| I5 | `LiveCount == usedSlots - freeList.size()` |

### 4.2 Validation, errors and where each kind goes

There are three kinds of failure, and each gets a different tool:

| Kind | Example | Tool | Why |
|---|---|---|---|
| **Bug** (the engine is wrong) | Pool invariant broken, null device pointer | `assert` | Should never happen; crash loudly in debug |
| **Bad input** (data is wrong) | Stride 0, attribute past the stride, empty shader source | `Validate*Desc` returns false plus a message | Must work in release; files can be corrupt |
| **Environment** (the world is wrong) | Shader fails to compile on this driver, GL out of memory, pool full | Invalid handle plus message, log, then a fallback asset | Can happen to correct code |

Validation lives in Core and runs before any GL call, so it is the same code for Vulkan and testable without a GPU.

### 4.3 Frame protocol and deferred deletion

`Destroy` never calls `glDelete*`. It records `retireFrame = currentFrame + framesInFlight` and `BeginFrame` deletes everything due. On GL set `framesInFlight` to 0 or 1 and this behaves almost like immediate deletion. On Vulkan it prevents deleting something a frame still in flight reads. The mechanism costs one small vector and is much cheaper to add now than to retrofit.

All three queues (delete, upload, reload) drain at `BeginFrame` in one fixed order: **deletes, then uploads, then reloads.** A fixed order means behaviour doesn't depend on who happened to call first.

### 4.4 State cache and sorting (the hot loop)

`Submit` keeps `m_boundProgram`, `m_boundVao`, `m_boundTexture0`. It skips a bind when nothing changed. Sorting by `sortKey = program | texture | mesh` (most expensive change in the highest bits) makes equal values adjacent, so the cache hits and the pool lookups walk a few slots repeatedly.

Two gotchas:
- **External GL state.** Any library that touches GL state between your frames (a UI library, SDL's own renderer) makes the cache lie. Give the device `InvalidateStateCache()` and call it after such code.
- **Merging.** Identical consecutive items (same mesh, program, texture) can merge into one instanced draw by raising `instanceCount` before `Submit`.

### 4.5 Caches in this system

| Cache | Key | Value | Owner | Invalidated when |
|---|---|---|---|---|
| Bind/state cache | Last bound name per slot | GL name | `GLDevice` | External GL calls; context change |
| `ResourceCache` *(later)* | `AssetId` | Handle plus refcount | Asset layer, above the device | Refcount reaches 0; hot reload |
| Uniform-location cache *(only if you use named uniforms)* | Program handle plus name | Location | Per program | Program relinked |
| Pipeline cache *(Vulkan)* | Program, vertex layout id, render state, pass | `VkPipeline` | `VkDevice` | Program destroyed |

Add each only when its problem shows up (section 11, YAGNI).

### 4.6 Queues

| Queue | Producer | Consumer | When it runs |
|---|---|---|---|
| Delete queue | `Destroy` | `BeginFrame` | Start of each frame |
| Upload queue *(Vulkan staging)* | `Create*` | `BeginFrame` | Start of each frame; `Submit` only draws what is uploaded |
| Reload queue *(later)* | File watcher or tool | `BeginFrame` | Start of each frame, after deletes and uploads |

---

## 5. Scale and reliability

### 5.1 Load estimation (assumed ceilings for a small to medium game)

| Quantity | Assumption | Footprint |
|---|---|---|
| Textures | up to 4,096 slots, ~1,000 live | Hot: 16 B × 4,096 = 64 KB capacity; 16 KB for 1,000 live |
| Meshes | up to 4,096 slots | Hot: 64 KB capacity |
| Programs | up to 256 slots | Hot: 8 B × 256 = 2 KB |
| Cold records | ~100 to 300 B each | A few hundred KB total (never touched while drawing) |
| `DrawItem`s per frame | 5,000 to 20,000 | 32 B each: 160 to 640 KB, reused each frame |
| Sort | 20,000 items | Roughly 300,000 comparisons; expect a fraction of a millisecond on a desktop CPU, but measure |

L1 data cache is typically 32 to 48 KB and L2 256 KB to a few MB per core. At 1,000 live textures the hot table fits L1. At capacity it fits L2. The structure is sized so that growth doesn't change the access pattern.

### 5.2 Failure modes and responses

| Failure | Detection | Response |
|---|---|---|
| Descriptor invalid | `Validate*Desc` | Invalid handle plus message; no GL calls |
| Shader compile or link error | Status plus info log | Invalid handle plus message naming the stage; on reload, keep the old program |
| Pool full | `Insert` returns invalid | Log with the pool name and capacity; caller falls back |
| GL out of memory or invalid operation | `DrainGLErrors`/`CheckGLError` at creation boundaries; debug callback | Clean up partial objects; invalid handle plus message |
| Stale handle used | Generation mismatch | Lookup returns null; `Submit` skips the item and counts it |
| Resource leaked at shutdown | Debug teardown check | Report pool name and debug names of live slots, then delete |
| GL context lost *(rare)* | `GL_ARB_robustness` reset status | Not handled now; the device owns every GL name, so a recreate-all path is possible later |

**Fallback assets** (a pink checkerboard texture, a magenta program) are created first in `GLDevice::Create`, so any later failure can substitute something visible instead of drawing nothing.

### 5.3 Observability

- **Debug callback** (`glDebugMessageCallback`), synchronous in development. Installed once.
- **Object labels:** call `glObjectLabel` with each `debugName` for textures, buffers, VAOs and programs. RenderDoc then shows names instead of numbers.
- **Per-frame stats:** draw calls, program/VAO/texture binds, skipped stale items, live count per pool, bytes uploaded. Print them in a debug overlay.
- **Profiler zones** (Tracy or similar) around `Renderer::Build`, `sort` and `Submit`.

### 5.4 Testing strategy

| Level | What | Needs GPU |
|---|---|---|
| Unit | Pool invariants; `Validate*Desc` tables; `ToGL` mapping tables cover every enum value | No |
| Integration with `NullDevice` | Handle flow; deferred deletion counting; renderer sort-key logic | No |
| GL smoke | In a hidden window: create one of each resource, draw a triangle, read one pixel back with `glReadPixels`, compare to the expected color | Yes |
| Manual | RenderDoc capture of one frame; compare to expectations | Yes |

---

## 6. Trade-off analysis

Relative effort: S (hours), M (a day or two), L (several days).

| # | Decision | Chosen | Alternatives | Why | Effort | Revisit when |
|---|---|---|---|---|---|---|
| 1 | Reference type | Handles | `unique_ptr`, `shared_ptr`, raw pointers | Stale detection, relocatable storage, hot reload | M | Debuggability suffers; add a debugger visualizer or a name lookup |
| 2 | Pool layout | Sparse slots plus free list | Dense plus indirection (slot map) | Lookup dominates iteration | M | A system iterates every asset each frame |
| 3 | Data split | Hot and cold arrays | One struct per asset | Draw loop reads only hot | S | Profiling shows cold fields on the hot path |
| 4 | Abstraction boundary | Virtual device | Compile-time backend; per-asset interfaces | One virtual call per batch; second backend adds files | M | Never needing a second backend would make a compile-time choice simpler |
| 5 | Draw loop location | Inside backend (`Submit(span)`) | Per-draw virtuals; command stream; downcast | Locality, Vulkan-shaped | M | Multithreaded recording: move to a command stream |
| 6 | Create API | Non-virtual wrappers (NVI) | Plain virtuals | Shared validation; no default args on virtuals | S | You find the extra layer noisy while there is only one backend |
| 7 | Shader unit | Program (stages internal) | Pool of stages | Stage objects are gone after linking | M | Sharing compiled stages across programs matters (Vulkan modules) |
| 8 | Pool growth | Fixed capacity | Growing vector; chunked pages | Stable addresses, no moves | S | Real content exceeds capacity regularly |
| 9 | Record type | POD plus explicit destroy | RAII records | Deferred deletion needs explicit control | S | Leaks at shutdown become common |
| 10 | Deletion | Deferred from day one | Immediate | Vulkan-ready; no mid-frame surprises | S | Never (it costs almost nothing) |
| 11 | Error style | Invalid handle plus message | `optional`, `expected`, exceptions | Matches GL-style engines; no exceptions in the hot path | S | You adopt C++23 `std::expected` |
| 12 | Asset cache | Not yet | Build `ResourceCache` now | You don't dedup yet | S now, M later | Same asset loaded from two places |
| 13 | Buffers | First-class pool later | Hidden inside meshes | First UBO or SSBO need | M | Milestone 8 |
| 14 | GL API style | DSA | Bind-based | Matches your textures; no global bind state | S | You must support GL below 4.5 |

---

## 7. Decisions that are still yours

These are open on purpose. Each needs a decision before the milestone listed.

| ID | Decision | Options | Needed by |
|---|---|---|---|
| D1 | Handle layout | 16/16 packed (recommended), 32/32, 20/12 | M0 |
| D2 | Index width policy | Device downsizes U32 to U16 when it can (recommended); descriptor carries an explicit `IndexType` | M6 |
| D3 | How per-object data reaches the shader | Plain uniform per draw (simplest, M5); one per-frame buffer indexed by `objectIndex` (M8, Vulkan-like) | M5/M8 |
| D4 | Material layer | `MaterialHandle` bundling program, textures and parameters, replacing `DrawItem::texture` | After M6 |
| D5 | Render state and pipelines | **Direction set by your handle list: `PipelineHandle`** (shaders + vertex layout + render state); details in `pipelines-and-bind-groups.md` | Stage B/C there |
| D6 | Render targets | A `FramebufferHandle` and `TextureUsage::RenderTarget` flow | When the first off-screen pass appears |
| D7 | Who presents | Platform layer swaps (GL, now); the device presents (Vulkan) | Before the Vulkan backend |
| D8 | Pool capacities | Numbers in `DeviceDesc` | M2 |

---

## 8. Reconciliation with the earlier guides

Where the guides disagree, use the right-hand column. I added a status note at the top of each guide pointing here.

| Topic | Earlier guides said | Canonical |
|---|---|---|
| Shader handle | `ShaderHandle`, `GLShaderHot`, `ShaderCold`, `CreateShader` | `ProgramHandle`, `GLProgramHot`, `ProgramInfo`, `CreateProgram`; `DrawItem::shader` is `program` (your `GLShader` wraps a stage, so programs are new) |
| Reading a descriptor back | `GetDesc(handle)` returning the stored desc | `GetInfo(handle)` returning an owning `*Info` (descriptor spans would dangle) |
| `Remove` | `std::optional<Hot> Remove(h)` | `std::optional<Removed<Hot, Cold>> Remove(h)` |
| Pending-delete entry | One `GLuint id` | Up to three names (`ids[3]`): a mesh needs VAO, VBO and EBO |
| Mesh hot record | `indexCount`/`vao`/`indexType`/`topology` | `drawCount` (indexCount if indexed, else vertexCount), `vao`, `indexType`, `topology` |
| Device creation API | Plain virtual `CreateX` | Non-virtual wrapper that validates, calling protected `DoCreateX`; `DeviceCaps` supplies limits |
| `ResourceManger` | Replaced by the device | Deleted. An optional `ResourceCache` above the device appears only when you need dedup |
| `Release()` double delete | I said it risked double deletion | Your `Release()` zeroes names, so it is idempotent. The remaining point is only that a single delete path suits deferred deletion |
| Mesh descriptor | "Phase 2 adds `indices`" | `MeshDesc` already has `indices`; only index type and the code using them are missing |
| Shader location | "Location equals element index" | Your code uses `attribute.slot`; `slot` is the authority |
| Namespaces | Mixed | Everything in `Eng` |
| Style | `= 0` initializers | `{}` (done in the guides) |
| Typo | `ResourceManger` | Fix the name on the way out |

**Still accurate and unchanged:** handle and generation semantics, hot/cold split, the pool layout comparison (D2/D3 of the cache-locality guide), the draw-loop options and why batch submit, the Vulkan versus GL mesh comparison, the mesh port mapping tables, the descriptor validation checklists, and the shader port steps.

---

## 9. Build order, with what each step teaches

Each milestone ends with something you can run. Don't start the next one until the "done when" holds.

| M | Build | Done when | What you practise |
|---|---|---|---|
| 0 | `Handle<Tag>`, `EnumFlags.h`, `ResourcePool` with tests (no GL) | All invariants I1 to I5 tested; `static_assert(sizeof(Slot) == 16)` for a dummy hot type | Templates, `static_assert`, move semantics, unit tests |
| 1 | Descriptors in `Eng`; `Validate*Desc`; `IRenderDevice`; `NullDevice` | Renderer-side code can create, destroy, and draw (counted) against `NullDevice` in tests | Interfaces, NVI, `span`/`string_view` lifetimes, enum design |
| 2 | `GLDevice::Create`, caps query, debug callback, GL error helpers, `CreateRenderDevice` | Device constructs; a deliberate bad GL call is reported through the callback | Factories and `unique_ptr`, translation-unit boundaries, platform APIs |
| 3 | Program: `GLProgramCreate`, deferred delete, `BeginFrame` flush | A good program links; a typo reports the stage and log; `glIsProgram` false after flush | Error handling, cleanup on every exit path, RAII vs explicit |
| 4 | Mesh (non-indexed) and `Submit` with a bind cache | A triangle appears via the new path and matches the old one | Data-oriented layout, state caching |
| 5 | Camera and transform: plain per-draw MVP uniform | Objects appear using your camera (your stated next goal) | Math types, coordinate conventions (Z-up, `perspectiveRH_ZO`) |
| 6 | Indices and textures; `ValidateTextureDesc`; fixing `TextureSource` | An indexed, textured quad | Index buffers, mip generation, validation tables |
| 7 | Sort key, instancing merge, stats, profiler zones | Draw-call and bind counts drop; numbers visible on screen | Algorithms, profiling, measurement habits |
| 8 | `BufferHandle`; move uniforms to a UBO; build meshes on buffers | Per-object data comes from one buffer indexed by `objectIndex` | Buffer storage flags, persistent mapping, fencing |
| 9 | Fallback assets, shader hot reload, leak report | Breaking a shader on purpose keeps the old one running | Failure design, handle benefits |
| 10 | Decide D4 to D7; stub a second backend | `NullDevice` and a `VkDevice` skeleton both satisfy the interface | Abstraction cost, pipeline thinking |

**Shortcut for impatience:** the fastest path to a triangle is M0 (pool only), then M2, M3, M4 with a stripped-down interface. You can add `NullDevice` and the NVI layer afterwards without changing callers.

---

## 10. Teaching: C++ concepts used in this design

Each row is something you'll use for real here, plus a small experiment.

| Concept | Where it shows up | Why it matters | Try it |
|---|---|---|---|
| Trivially copyable records; `sizeof`, `alignof`, padding | Hot records, `Slot` | Layout decides cache behaviour | Print `sizeof` of a hot struct, reorder its fields, see the padding change; add a `static_assert` |
| Phantom (tag) types | `Handle<Tag>` | Compile-time safety at zero runtime cost | Assign a `MeshHandle` to a `TextureHandle` and read the error |
| Class templates, several parameters | `ResourcePool<Tag, Hot, Cold>` | One implementation, many instantiations | Instantiate with a `struct { int v; }` hot type |
| Copy vs move | `Removed<Hot, Cold>`, vector growth | A moved `std::string` steals a pointer instead of copying | Make a type that prints in its copy and move constructors; push into a `vector` and watch |
| RAII, Rule of Zero/Five | `ScopedHandle`, the device destructor, *and* why records avoid it | Scope-bound cleanup is great until you need deferred, explicit control | Write `ScopedHandle`; notice why deleting GL names inside a record's destructor gets awkward |
| Ownership and non-owning views | `span`, `string_view`, `const char*` in descriptors | A view is a borrowed pointer; copy what you keep | Build a `MeshDesc` from a temporary vector; run it under AddressSanitizer |
| Virtual functions, vtables, `override`, `final` | `IRenderDevice`, `GLDevice final` | Know what a virtual call costs and where it sits | Look at `sizeof` with and without a virtual; compare the assembly of a final and a non-final call on godbolt.org |
| Non-virtual interface (NVI) | `CreateX` wrappers | The base class owns the contract; derived classes fill in steps | Move validation into one base function and delete it from the backend |
| Default arguments and virtuals | Why `CreateX` aren't virtual with `= nullptr` | Defaults bind to the static type | Write a base and derived with different defaults; call through a base pointer |
| `enum class`, underlying types, flags, exhaustive `switch` | Formats, usages, topology | Safety, small storage, compiler help when you add a value | Add an enum value and see `-Wswitch` flag every switch missing it |
| Error-handling styles | `Validate*`, `Create*` | Different boundaries need different tools (section 4.2) | Write `ValidateMeshDesc` returning errors; compare to the assert version in a Release build |
| Brace initialization and narrowing | Every struct here | Rejects lossy conversions silently allowed by `=` | `std::uint8_t x{300};` fails; `= 300` wraps |
| `[[nodiscard]]`, `const`, `noexcept` | Factories, accessors | Compiler-checked intent | Ignore a `[[nodiscard]]` return and read the warning |
| Headers, forward declarations, include hygiene | Core vs backends | Build time and layering | Find an include that drags `glad.h` into Core and remove it |
| Algorithms and comparators | Sorting `DrawItem`s | Standard algorithms with a key | Sort with `std::sort`, then with `std::ranges::sort` and a projection |
| Stack, heap, arena; allocation in hot loops | Reused per-frame vector; arena allocator | Allocation per draw is a hidden cost | Override global `operator new` to count allocations per frame |
| Undefined behaviour and sanitizers | Pointers from `GetInfo` after `Create` | The bug the generation check exists to prevent | Create a use-after-free in a test and watch ASan catch it |

---

## 11. Teaching: software-design principles in this design

| Principle | Where it appears | What goes wrong without it |
|---|---|---|
| Single responsibility | `GlMesh.cpp` split into validate, translate, create, destroy, draw | A file that does five jobs can't be tested, reused or changed in one piece |
| Dependency inversion | Renderer depends on `IRenderDevice`, not GL | Renderer rewritten for every backend |
| Open/closed | A new backend is new files | Every new backend edits the renderer |
| Information hiding | GL types never appear in Core | GL details leak into every file that includes Core |
| Deep modules (Ousterhout) | `IRenderDevice`: small API, large hidden work | A shallow wrapper that repeats the GL API adds a layer and removes nothing |
| Policy vs mechanism | Renderer decides order (policy); device executes (mechanism) | Ordering logic is duplicated in each backend |
| Validate at the boundary ("parse, don't validate") | `Validate*Desc` once, then trust | Defensive checks scattered everywhere, with some missed |
| Make illegal states hard to represent | Tagged handles; generation 0 is invalid | Wrong-kind and stale uses compile or fail cleanly instead of corrupting memory |
| Data-oriented design | Hot/cold split, sorted submission | Draw loop pays cache misses for data it doesn't use |
| YAGNI / rule of three | `ResourceCache`, buffer pool, materials deferred | Machinery built for imagined needs, which then guides the real ones wrongly |
| Strangler migration | Old and new run side by side, one asset kind per step | A big-bang rewrite that doesn't compile for two weeks |
| Seams for testing | `NullDevice` is a second implementation of the interface | Every test needs a window and a GPU |
| Single source of truth | One `ToGL` table; one factory `switch`; one `DeviceCaps` | Three copies of the same mapping that drift apart |
| Fail fast, fail soft | Asserts for bugs; errors for input; fallbacks at runtime | Crashes in shipped builds, or silent garbage in debug ones |

**Where this design may be heavier than you need.** For a learning project, `NullDevice`, the NVI layer and `ScopedHandle` are the optional parts: they teach valuable things, but the engine runs without them. If momentum matters more, build milestones 0, 2, 3, 4 and 5 first and add them after.

---

## 12. What I'd revisit as the system grows

- **Per-object data and materials (D3, D4).** `DrawItem::texture` is a stand-in. The first real scene with several textures per object forces a material layer.
- **Render state and pipelines (D5).** GL applies state globally; Vulkan bakes it into pipelines. The longer `DrawItem` and `ProgramHandle` stay GL-shaped, the more work the Vulkan port is. Decide before writing `VkDevice`.
- **Shared vertex and index buffers.** Per-mesh GL buffers are fine today. Beyond a few thousand meshes, suballocating from large buffers and using multi-draw becomes the main GPU-side win.
- **Threading.** Everything here assumes one render thread. Asset loading on worker threads means a thread-safe upload hand-off and a command stream instead of direct `Submit`.
- **Handle width.** 16-bit indices cap each pool at 65,535 slots. That is plenty for textures and meshes, but not for things like particles or entities.
- **Debuggability of handles.** A debugger shows a raw pointer's target directly, but not a handle's. Add pretty-printers or a `DebugName(handle)` helper if this starts to slow you down.
- **Hot-loop measurements.** I estimated costs from typical cache sizes. Replace those estimates with your own profiler numbers once milestone 7 exists, and let them overrule anything here.

---

## 13. References

Titles and authors are from memory; search for them rather than trusting my wording.

**C++**
- Bjarne Stroustrup, *A Tour of C++*: a compact overview of modern C++.
- Scott Meyers, *Effective Modern C++* (move semantics, `auto`, smart pointers) and *Effective C++* (default arguments on virtuals).
- **C++ Core Guidelines** (isocpp.github.io/CppCoreGuidelines): sections on resource management, interfaces, classes; rule ES.23 for `{}` initialization.
- Herb Sutter, *Virtuality* (C/C++ Users Journal, 2001): non-virtual interface.
- cppreference.com: `std::span`, `std::string_view`, `std::pmr`, `std::optional`, `std::expected` (C++23).

**Design**
- John Ousterhout, *A Philosophy of Software Design*: deep modules, information hiding.
- Robert Nystrom, *Game Programming Patterns*: Data Locality, Object Pool, Game Loop, Service Locator (free online).
- Jason Gregory, *Game Engine Architecture*: engine layering and resource management.
- Richard Fabian, *Data-Oriented Design* (free online).
- Alexis King, *Parse, don't validate* (blog, 2019).

**Handles, devices, rendering**
- Andre Weissflog, *Handles are the better pointers* (floooh.github.io), and `sokol_gfx.h`.
- bgfx (github.com/bkaradzic/bgfx) and Diligent Engine (github.com/DiligentGraphics/DiligentCore) as contrasting device APIs.
- Niklas Gray (BitSquid), *Managing Decoupling* series.
- Everitt, Foley, McDonald, Sellers, *Approaching Zero Driver Overhead in OpenGL* (GDC 2014).
- Christer Ericson, *Order your graphics draw calls around!* (realtimecollisiondetection.net).
- Mike Acton, *Data-Oriented Design and C++* (CppCon 2014).
- Ulrich Drepper, *What Every Programmer Should Know About Memory*.
- OpenGL wiki pages: Direct State Access, Debug Output, Buffer Object, Shader Compilation.

**Tools**
- RenderDoc (frame capture), Tracy (profiler), AddressSanitizer and UndefinedBehaviorSanitizer (in Clang, GCC and MSVC), godbolt.org (assembly view).

**Companion guides:** `resource-storage-and-cache-locality.md`, `render-device-abstraction.md`, `descriptors-review.md`, `glmesh-port.md`, `glmesh-restructure.md`, `glshader-to-program-port.md`, `cpp-tips-tricks-and-references.md`, `cpp-custom-data-structures-and-allocators.md`, `pipelines-and-bind-groups.md`, `cpp-structure-and-design-primer.md`.


---

## 14. Pieces not yet designed (the backlog of guides)

The resource system is covered end to end for textures, meshes and programs, but a working renderer needs more around it. Priority means *when you'll hit the gap*: **P0** before milestone 0, **P1** by milestones 2 to 7, **P2** by milestones 8 to 10, **P3** later.

| Priority | Piece | Why it is needed | Depends on | Suggested guide |
|---|---|---|---|---|
| P0 | Build and test setup | Milestone 0 needs a test framework (Catch2, doctest or GoogleTest), build presets with the warnings and sanitizers from the C++ tips guide, and a way to run tests in one command | None | `build-and-test-setup.md` |
| P1 | Diagnostics | Logging, an assert macro you control, a stats overlay, profiler zones, RenderDoc labels; the design assumes all of these from milestone 2 | Build setup | `diagnostics.md` |
| P1 | Renderer core | Building `DrawItem`s, the sort-key bit layout, the frame loop, frame scratch memory, stats | Device, handles | `renderer-core.md` |
| P1 | Texture port | `GLTexture` to hot/cold records, mip generation, upload, sampler objects, `TextureSource` fixes | Descriptors review | `gltexture-port.md` |
| P2 | GPU buffers and uniforms | `BufferHandle`, UBOs and SSBOs, persistent mapping and the ring allocator, per-object data (`objectIndex`) | Allocators guide, device | `gpu-buffers-and-uniforms.md` |
| P2 | Materials | `MaterialHandle` bundling a program, textures and parameters; replaces `DrawItem::texture` | Textures, buffers | `materials.md` |
| P2 | Render state and pipelines | Decisions D5 and D7: `RenderState`, `PipelineHandle`, who presents | Materials | `pipelines-and-bind-groups.md` (written) |
| P2 | Asset layer | `AssetId`, `AssetManager`, `ResourceCache`, dependency-ordered loading, importers (image, glTF) | Device, hash map | `asset-layer.md` |
| P2 | 2D renderer | Sprite batching on top of textures, buffers and the renderer core (a goal you've stated) | Textures, buffers, renderer core | `renderer-2d.md` |
| P3 | Render targets and post-processing | `FramebufferHandle`, `TextureUsage::RenderTarget` flow, full-screen passes | Textures, pipelines | `render-targets.md` |
| P3 | Hot reload | File watching plus the reload queue and in-place handle swap | Programs, asset layer | `hot-reload.md` |
| P3 | Math and conventions | One page for Z-up, handedness, matrix order, clip control and depth range, so the camera, transform and shader code agree | Camera and transform work | `math-conventions.md` |
| P3 | Scene, culling, visibility | Frustum culling, spatial structures, what builds the `DrawItem`s | Renderer core | `scene-and-culling.md` |
| P4 | Lighting, shadows, PBR | The visual features that sit on top | Materials, render targets | later |
| P4 | Threading and streaming | A job system, async loading, a command stream | Everything above | later |

**What I'd write next:** `build-and-test-setup.md` (it unblocks milestone 0 and everything after it), then `renderer-core.md` and `gltexture-port.md` (they are the two P1 pieces that finish the first on-screen scene). Say which you want and I'll write it in the same format.
