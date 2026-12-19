# GL Buffer Design: From `BufferDesc` to a Draw

How to design the buffer layer (what you'd call the `GLBuffer` class) so it fits the rest of the plan: handles and pools, the device, pipelines, bind groups, meshes, the per-frame ring allocator, and deferred deletion. Prototypes only; the code is yours.

Code uses brace initialization. `=` stays where C++ requires it (`using`, default arguments, `= default`/`= delete`, enumerator values).

If the layering vocabulary is new, see `cpp-structure-and-design-primer.md`. The surrounding stages are in `pipelines-and-bind-groups.md`.

---

## Contents

0. TL;DR
1. Where buffers fit in the plan
2. Is there a `GLBuffer` class?
3. Descriptor changes and validation
4. Records and operations (prototypes)
5. Mapping to OpenGL
6. Updating buffer data
7. Integration with the rest of the plan
8. Decisions with pros and cons
9. Tests
10. Steps, with a minimum viable first version
11. Pitfalls
12. Reconciliation with the earlier guides
13. References

---

## 0. TL;DR

1. **Buffers are the foundation.** Vertex data, index data, uniform data, per-object data, staging and readback are all just `BufferHandle`s with different `usage` and `memory` settings. One creation path serves all of them.
2. **There is no `GLBuffer` object that owns a GL name.** A buffer is a 12-byte **hot record** (`name`, `size`, `usage`, `memory`) plus a **cold record** (`BufferInfo`) in a pool, with free functions that do the GL work. This matches how every other resource in the plan is stored.
3. **Use immutable storage** (`glCreateBuffers` + `glNamedBufferStorage`). The `MemoryType` you already defined maps directly onto the storage flags.
4. **Three ways to update data**, added in this order as you need them: initial data at creation (static meshes), `WriteBuffer` for small updates, and persistently mapped `Upload` buffers with fences for per-frame data.
5. **GL buffers are untyped**, so `usage` is for validation and flag choice. The device checks it when a buffer is bound as a vertex buffer, index buffer or bind group entry.
6. **Start tiny.** Stage B needs only device-local buffers with initial data, destroy, and binding in `Submit`. Mapped buffers, `WriteBuffer` and copies come later.

---

## 1. Where buffers fit in the plan

| Who uses buffers | `usage` | `memory` | How it's updated | How it reaches the GPU pipeline |
|---|---|---|---|---|
| Static mesh vertices and indices | `Vertex` / `Index` | `DeviceLocal` | Initial data at creation | Bound at draw time on the pipeline's VAO |
| Dynamic geometry (2D sprite batches, debug lines) | `Vertex` | `Upload` (persistently mapped) or `DeviceLocal`+`CopyDst` | Mapped writes per frame, or `WriteBuffer` | Same |
| Camera and frame uniforms (bind group 0) | `Constant` | `DeviceLocal`+`CopyDst`, or `Upload` | `WriteBuffer` or a mapped ring | Bind group entry (`GL_UNIFORM_BUFFER`) |
| Per-object transforms (bind group 2) | `Constant` | `Upload` ring | Mapped writes, one slice per object | Bind group with a **dynamic offset** |
| Material parameters (bind group 1) | `Constant` | `DeviceLocal` | Initial data, rarely rewritten | Bind group entry |
| Large per-instance or per-object arrays | `ShaderRead` | `DeviceLocal` or `Upload` | Mapped or `WriteBuffer` | Bind group entry (`GL_SHADER_STORAGE_BUFFER`) |
| Staging for uploads | `CopySrc` | `Upload` | Mapped writes | `CopyBuffer` into a device-local buffer |
| Readback (screenshots, GPU results) | `CopyDst` | `Readback` | GPU writes; CPU reads after a fence | `CopyBuffer` out of a device-local buffer |
| Indirect draws *(later)* | `Indirect` | `DeviceLocal` | Initial data or GPU-written | `GL_DRAW_INDIRECT_BUFFER` |

Everything on the right-hand side of this table is something another guide builds on top. That's why the buffer design is worth getting right once.

---

## 2. Is there a `GLBuffer` class?

You can build this three ways:

| Option | What it is | Pros | Cons |
|---|---|---|---|
| **A. Records plus free functions** (the plan's default) | `GLBufferHot` + `BufferInfo` in a pool; `GLBufferCreate`/`GLBufferDestroy` functions | Same shape as every other resource; trivially copyable hot data; deferred deletion works naturally | No object whose destructor frees the buffer |
| B. A tiny RAII helper used *inside* creation only | A local `GLBufferName` guard that deletes the name on early return | Removes leak-on-failure bugs in `GLBufferCreate`; invisible outside the function | A little more code than A |
| C. A full RAII `GLBuffer` class stored in the pool | Owns the name; destructor calls `glDeleteBuffers` | Familiar OOP shape | Pool growth and slot reuse move and destroy objects at awkward moments; deletion can't be deferred; the destructor needs a live GL context |

Lean: **A, plus B inside `GLBufferCreate`** (so a failed creation never leaks a name). You still get a place where "the GL buffer" is one concept (the ops functions), without an owning class.

---

## 3. Descriptor changes and validation

Your current `BufferDesc` is a good start. Make these changes (all small):

```cpp
enum class BufferUsage : Eng::U16 {                 // underlying U16: room to grow, fits in a hot record
  None        = 0,
  Vertex      = 1u << 0,
  Index       = 1u << 1,
  Indirect    = 1u << 2,
  Constant    = 1u << 3,
  ShaderRead  = 1u << 4,
  ShaderWrite = 1u << 5,
  CopySrc     = 1u << 6,
  CopyDst     = 1u << 7,
};
// Enable |, & and HasFlag with the shared EnumFlags helper (descriptors-review.md, section 6).

enum class MemoryType : Eng::U8 { DeviceLocal, Upload, Readback };

struct BufferDesc {
  std::uint64_t    size{0};
  BufferUsage      usage{BufferUsage::None};
  MemoryType       memory{MemoryType::DeviceLocal};
  Eng::U32         structStride{0};
  std::string_view debugName;                       // was const char*; copied into BufferInfo at creation
};
```

Fixes in that list: flag operators, `U8`/`U16` underlying types, `std::uint64_t` instead of the unqualified `uint64_t`, and `string_view` for the name (the caller keeps its own storage; the device copies what it needs).

### `ValidateBufferDesc` (Core; no GL calls)

```cpp
bool ValidateBufferDesc(const BufferDesc& desc, std::span<const std::byte> initialData,
                        const DeviceCaps& caps, std::string* errorLog);
```

| Check | Reason |
|---|---|
| `size > 0` | GL rejects zero-sized storage |
| `size <= 0xFFFFFFFF` (for now) | The hot record stores a 32-bit size; widen it later if you need buffers over 4 GiB |
| `usage != None` and only known bits set | A buffer nothing may do is a bug |
| `Constant` set: `size <= caps.maxUniformBlockSize` | GL's limit on one uniform block |
| `ShaderRead`/`ShaderWrite` set: `size <= caps.maxStorageBlockSize` | GL's limit on one storage block |
| `structStride > 0` implies `size % structStride == 0` | A structured buffer must hold a whole number of elements |
| `Upload`: usage excludes `ShaderWrite` and `CopyDst` | CPU-written memory the GPU only reads |
| `Readback`: usage is exactly `CopyDst` | GPU-written memory the CPU only reads |
| `initialData.size() <= size`, and empty for `Readback` | You can't preload a readback buffer |

The caps come from `glGetIntegerv` when the device is created. Add these fields to `DeviceCaps`: `maxUniformBlockSize` (`GL_MAX_UNIFORM_BLOCK_SIZE`), `maxStorageBlockSize` (`GL_MAX_SHADER_STORAGE_BLOCK_SIZE`), `uniformBufferAlignment` (`GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT`) and `storageBufferAlignment` (`GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT`).

---

## 4. Records and operations (prototypes)

```cpp
// Backends/OpenGL/GLTypes.h
struct GLBufferHot {                  // 12 B; Slot = 16 B with the generation
  Eng::U32 name{0};                   // the GL buffer name
  Eng::U32 size{0};
  Eng::U16 usage{0};                  // BufferUsage bits, for debug checks at bind time
  Eng::U8  memory{0};                 // MemoryType
  Eng::U8  flags{0};
};
static_assert(sizeof(GLBufferHot) == 12);

// Core (owning, stored in the cold pool)
struct BufferInfo {
  std::uint64_t size{0};
  BufferUsage   usage{BufferUsage::None};
  MemoryType    memory{MemoryType::DeviceLocal};
  Eng::U32      structStride{0};
  std::byte*    mapped{nullptr};      // persistent CPU pointer for Upload/Readback, else nullptr
  std::string   debugName;
};

// Backends/OpenGL/Resources/GLBufferOps.h
bool GLBufferCreate(const BufferDesc& desc, std::span<const std::byte> initialData, const DeviceCaps& caps,
                    GLBufferHot& outHot, BufferInfo& outInfo, std::string* errorLog);
void GLBufferDestroy(Eng::U32 name, bool wasMapped) noexcept;       // unmap if needed, then glDeleteBuffers
GLbitfield ToStorageFlags(const BufferDesc& desc);                    // the MemoryType/usage table in section 5

// IRenderDevice (non-virtual wrapper validates, then calls DoCreateBuffer)
[[nodiscard]] BufferHandle CreateBuffer(const BufferDesc&, std::span<const std::byte> initialData, std::string* errorLog = nullptr);
void  WriteBuffer(BufferHandle, std::uint64_t offset, std::span<const std::byte> data);
void  CopyBuffer(BufferHandle src, std::uint64_t srcOffset, BufferHandle dst, std::uint64_t dstOffset, std::uint64_t size);
void  Destroy(BufferHandle);
const BufferInfo* GetInfo(BufferHandle) const;                        // nullptr if stale; info->mapped is the persistent pointer
```

**What `GLBufferCreate` does (checklist):**
1. `DrainGLErrors()`.
2. `glCreateBuffers`. From here on, a local guard (option B above) deletes the name on any early return.
3. `glNamedBufferStorage(name, size, initialData.data() or nullptr, ToStorageFlags(desc))`.
4. If the memory is `Upload` or `Readback`: `glMapNamedBufferRange(name, 0, size, mapFlags)` and check for null.
5. `CheckGLError("buffer creation", errorLog)`; on failure, delete the name and return false.
6. Label it: `glObjectLabel(GL_BUFFER, name, ...)` with the `debugName`.
7. Fill `outHot` and `outInfo` (copy the name into a `std::string`) only after everything succeeded.

---

## 5. Mapping to OpenGL

### 5.1 Storage flags from `MemoryType`

`glNamedBufferStorage` creates **immutable** storage: its flags are fixed at creation, and they decide what you may do later.

| `MemoryType` | Extra rule | Flags passed to `glNamedBufferStorage` |
|---|---|---|
| `DeviceLocal` | none | `0` |
| `DeviceLocal` | usage has `CopyDst` | `GL_DYNAMIC_STORAGE_BIT` (allows `glNamedBufferSubData`) |
| `Upload` | CPU writes, GPU reads | `GL_MAP_WRITE_BIT \| GL_MAP_PERSISTENT_BIT \| GL_MAP_COHERENT_BIT` |
| `Readback` | GPU writes, CPU reads | `GL_MAP_READ_BIT \| GL_MAP_PERSISTENT_BIT \| GL_MAP_COHERENT_BIT` |

For `Upload` and `Readback`, map once at creation with the same bits (`glMapNamedBufferRange`; the map flags must be a subset of the storage flags) and keep the pointer in `BufferInfo::mapped`. `GL_COHERENT_BIT` means CPU writes become visible to the GPU without explicit flushes; it needs `GL_MAP_PERSISTENT_BIT`, which needs a read or write bit. The non-coherent alternative (explicit `glFlushMappedNamedBufferRange` plus barriers) is more work and not worth it yet. `GL_CLIENT_STORAGE_BIT` is an optional hint that the driver may place the memory in system RAM.

Copies between buffers (`glCopyNamedBufferSubData`) do not need the dynamic-storage flag, but `glNamedBufferSubData` does. Check the specification for your exact case when you write `CopyBuffer`.

### 5.2 How `usage` is applied: at bind time

GL buffers have no type, so the same buffer name can be bound anywhere. `usage` is therefore a promise you check:

| `usage` | GL call when it's used | Where it happens |
|---|---|---|
| `Vertex` | `glVertexArrayVertexBuffer(vao, bindingIndex, name, offset, stride)` | `Submit` |
| `Index` | `glVertexArrayElementBuffer(vao, name)` | `Submit` |
| `Constant` | `glBindBufferRange(GL_UNIFORM_BUFFER, point, name, offset, size)` | Applying a bind group |
| `ShaderRead` / `ShaderWrite` | `glBindBufferRange(GL_SHADER_STORAGE_BUFFER, point, name, offset, size)` | Applying a bind group |
| `Indirect` | `glBindBuffer(GL_DRAW_INDIRECT_BUFFER, name)` | A later indirect draw |
| `CopySrc` / `CopyDst` | `glCopyNamedBufferSubData(src, dst, ...)` | `CopyBuffer` |

In debug builds, `CreateBindGroup` and `Submit` assert that the buffer's stored `usage` includes the flag they need. In Vulkan the usage flags are required at creation, so keeping them accurate now is what makes that port easy. After shaders *write* a buffer (`ShaderWrite`), you'll need a `glMemoryBarrier` before anything else reads it; leave that for when you add compute.

---

## 6. Updating buffer data

Three strategies, in the order you'll need them:

| Strategy | How | Good for | Cost / catch |
|---|---|---|---|
| **1. Initial data at creation** | `glNamedBufferStorage` with a data pointer | Static meshes, material constants | Can't change later (immutable) unless `CopyDst` was set |
| **2. `WriteBuffer`** | `glNamedBufferSubData` on a `DeviceLocal`+`CopyDst` buffer | Small, occasional updates (camera once per frame) | The driver may synchronize or copy internally; fine for small data |
| **3. Persistently mapped `Upload` buffer** | Write through `BufferInfo::mapped`; one region per frame in flight, guarded by fences | Per-frame data in bulk: object transforms, dynamic geometry | You must not overwrite a region the GPU is still reading |
| *(3b) Staging copy* | Write to an `Upload` buffer, then `CopyBuffer` into a `DeviceLocal` one | Vulkan-style uploads of large static data | An extra copy; more moving parts |

Lean: do 1 first, add 2 when the camera needs updating, add 3 when you have per-object data (stage E/F). 3b is only worth it once you're preparing for Vulkan.

### 6.1 Contracts

| Call | Preconditions | Failure behavior |
|---|---|---|
| `WriteBuffer(h, offset, data)` | Buffer is `DeviceLocal` with `CopyDst`; `offset + data.size() <= size` | Debug: assert; release: log and ignore. Never writes out of range |
| `CopyBuffer(src, so, dst, do, n)` | `src` has `CopySrc`, `dst` has `CopyDst`; both ranges inside their buffers; ranges don't overlap if `src == dst` | Same |
| Writing through `info->mapped` | Buffer is `Upload`; the region isn't in use by the GPU | Not checked at runtime; guarded by the frame protocol below |

### 6.2 The frame protocol for mapped buffers

This is the part that makes persistently mapped buffers safe. The device owns frame synchronization:

```
EndFrame:     m_frameFence[frameIndex % framesInFlight] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0)
BeginFrame(n): wait on the fence of frame (n - framesInFlight):
                 glClientWaitSync(fence, GL_SYNC_FLUSH_COMMANDS_BIT, timeoutNanoseconds); glDeleteSync(fence)
```

**Contract:** after `BeginFrame(n)` returns, every `Upload` region used by frame `n - framesInFlight` (or earlier) is safe to overwrite. A `FrameRingAllocator` (see `cpp-custom-data-structures-and-allocators.md`, section 4.3) carves one mapped `Upload` buffer into `framesInFlight` regions and relies on this contract, so the fence logic lives in exactly one place. Pick `framesInFlight` of 2 or 3.

---

## 7. Integration with the rest of the plan

| Piece | How buffers connect |
|---|---|
| **Pools and handles** | `ResourcePool<BufferTag, GLBufferHot, BufferInfo>`. `Remove` returns both records so the cold record's `mapped` flag tells destroy whether to unmap |
| **Validation and caps** | `ValidateBufferDesc` uses `DeviceCaps` (`maxUniformBlockSize`, `maxStorageBlockSize`, `uniformBufferAlignment`, `storageBufferAlignment`) |
| **Deferred deletion** | `Destroy` pushes `ids[0] = name` onto the pending list; `BeginFrame` runs `GLBufferDestroy` (unmap, then `glDeleteBuffers`) |
| **Draw (`Submit`)** | Vertex and index buffers are bound at draw time on the **pipeline's VAO** (see 7.1) |
| **Bind groups** | A uniform or storage entry is resolved to `(kind, binding point, name, offset, size)` at creation (see 7.2) |
| **Meshes** | A `Mesh` is two `BufferHandle`s plus counts and offsets (see 7.3) |
| **Ring allocator** | Allocates slices of a mapped `Upload` buffer; the slice offset becomes a draw call's dynamic offset |
| **Debugging** | `glObjectLabel` uses `debugName`; RenderDoc shows named buffers |
| **Stats** | Count live buffers and bytes per `MemoryType` in the per-frame stats |

### 7.1 Vertex and index binding: VAO state is per VAO

In the pipeline route each **pipeline owns a VAO** (attribute formats), and buffers are attached at draw time. The catch is that the "currently bound vertex buffer" is state *inside each VAO*. So the bind cache can't be one global variable; it needs a small record per pipeline:

```cpp
struct VaoBindState {              // kept per pipeline slot, e.g. in a side array indexed by Index()
  Eng::U32      vertexBuffer{0};
  std::uint64_t vertexOffset{0};
  Eng::U32      indexBuffer{0};
};
```

On a draw: if `call.vertexBuffer`/`vertexOffset` differ from that pipeline's `VaoBindState`, call `glVertexArrayVertexBuffer(vao, 0, name, offset, stride)` (the stride comes from the pipeline's vertex layout); if the index buffer differs, call `glVertexArrayElementBuffer(vao, name)`. Updating the cache after each call means consecutive draws with the same buffers cost nothing.

### 7.2 Bind groups

At `CreateBindGroup` time, for each buffer entry:
- the buffer must be live and its stored `usage` must include `Constant` (uniform entries) or `ShaderRead`/`ShaderWrite` (storage entries);
- `offset + size <= buffer size`;
- for a uniform entry, `offset` must be a multiple of `caps.uniformBufferAlignment` (queried from `GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT`), and for a storage entry `caps.storageBufferAlignment`;
- the resolved list stores the raw GL name, so the rule from the pipeline guide applies: **destroy bind groups before the buffers they reference**, with a debug-build validation pass that checks the referenced handles are still live.

**Dynamic offsets** (per-object data): one large `Upload` buffer holds an array of per-object blocks, each starting at a multiple of the alignment. The bind group points at the buffer once, and each draw call supplies its own offset. Round the per-object stride up with `AlignUp(sizeof(ObjectData), caps.uniformBufferAlignment)`.

### 7.3 Meshes and a shared-buffer upgrade path

```cpp
struct Mesh {                           // asset/renderer layer; not a device object
  BufferHandle  vertexBuffer{};
  std::uint64_t vertexOffset{0};        // already present, so shared buffers need no API change later
  BufferHandle  indexBuffer{};
  std::uint64_t indexOffset{0};
  IndexType     indexType{IndexType::None};
  Eng::U32      vertexCount{0};
  Eng::U32      indexCount{0};
};

[[nodiscard]] Mesh UploadMesh(IRenderDevice& device, const MeshData& data, std::string* errorLog);   // two CreateBuffer calls
void DestroyMesh(IRenderDevice& device, const Mesh& mesh);                                           // two Destroy calls
```

Static mesh buffers use `usage = Vertex` (or `Index`), `memory = DeviceLocal`, and initial data, so they're immutable. Because `Mesh` and `DrawCall` already carry **offsets**, you can later switch to one big shared vertex buffer and one big index buffer (sub-allocated per mesh) without changing any API: the offsets just become non-zero. `UploadMesh` is also where the index-width policy (U32 to U16 downsizing) lives.

---

## 8. Decisions with pros and cons

| ID | Decision | Option A | Option B | Lean |
|---|---|---|---|---|
| DB1 | Storage | Immutable (`glNamedBufferStorage`) | Mutable (`glNamedBufferData`) | **Immutable.** Matches Vulkan, enables persistent mapping, stops accidental reallocation. Needs GL 4.4+ (you have 4.5). Resizing means creating a new buffer |
| DB2 | Representation | Records + free functions | RAII class in the pool | **Records** (section 2) |
| DB3 | Per-frame data | `WriteBuffer` (`glNamedBufferSubData`) | Persistent mapped ring | **`WriteBuffer` first**, mapped ring when per-object data arrives |
| DB4 | Coherence | `GL_MAP_COHERENT_BIT` | Explicit flush + barriers | **Coherent** until profiling says otherwise |
| DB5 | Size field width | 32-bit in the hot record | 64-bit | **32-bit** (4 GiB limit in validation); revisit if you need bigger buffers |
| DB6 | Who owns frame fences | The device (`BeginFrame`/`EndFrame`) | Each ring allocator | **The device**: one place, one contract |
| DB7 | Mesh buffers | One pair of buffers per mesh | Shared big buffers with sub-allocation | **Per mesh first**, with offsets in `Mesh` so you can switch later |
| DB8 | Contents of a new buffer with no initial data | Undefined | Zeroed (`glClearNamedBufferData`) | **Undefined**, documented; zero only in debug builds if it helps you find bugs |
| DB9 | Resize | Not supported | `Resize` creating a new buffer and swapping it under the same handle | **Not supported** at first; dynamic geometry uses a fixed-capacity buffer per frame |

---

## 9. Tests

**No GL (pure logic)**
- `ValidateBufferDesc` table tests: zero size, no usage, unknown bits, oversized uniform buffer, `Upload` with `ShaderWrite`, `Readback` with anything but `CopyDst`, initial data larger than size, `structStride` that doesn't divide the size.
- `ToStorageFlags` for every `MemoryType`/usage combination (the function is pure; return value is just bits).
- Flag operator tests (`Vertex | CopyDst` works; `HasFlag` is right).
- `ResourcePool<BufferTag, ...>` behavior from the pool tests (nothing buffer-specific).

**With a GL context**
- Create a `DeviceLocal` buffer with initial data; read it back with `glGetNamedBufferSubData` (a test-only convenience) and compare.
- `WriteBuffer` on a `CopyDst` buffer changes the contents; on a buffer without `CopyDst`, validation rejects it before GL is called.
- An `Upload` buffer: write through `info->mapped`, fence, then verify via `glGetNamedBufferSubData`.
- `Destroy` plus enough `BeginFrame`s: `glIsBuffer(name)` is false afterwards.
- A deliberate failure (an impossible size) returns an invalid handle, sets `errorLog`, and leaves no leaked name.
- Run a draw using a mesh made by `UploadMesh` and read back one pixel (the smoke test from the design doc).

**Allocation behavior**
- With the allocation counter from the allocators guide, `WriteBuffer` and mapped writes must perform zero heap allocations.

---

## 10. Steps, with a minimum viable first version

### 10.1 The minimum viable buffer (enough for the first triangle)

Only these, in `DeviceLocal` memory:
- `CreateBuffer` with initial data, `Destroy`, `GetInfo`;
- `Vertex` and `Index` usage;
- binding in `Submit` with the per-VAO cache.

Skip until you need them: `Upload`/`Readback`, persistent mapping, fences, `WriteBuffer`, `CopyBuffer`, `Constant`/`ShaderRead` bind group entries.

### 10.2 Step list

| Step | Build | Done when |
|---|---|---|
| B1 | `BufferDesc` fixes: flag operators, `U16`/`U8` underlying types, `string_view` name | Builds; flag tests pass |
| B2 | `ValidateBufferDesc` and `ToStorageFlags` with table tests | Tests pass with no GL context |
| B3 | `GLBufferCreate` / `GLBufferDestroy` (with the leak-on-failure guard), error checking, `glObjectLabel` | A buffer is created, labelled in RenderDoc, and deleted |
| B4 | `GLDevice`: pool, `CreateBuffer`, `Destroy`, `GetInfo`, deferred deletion | Create, destroy, flush; `glIsBuffer` false after |
| B5 | `UploadMesh` / `DestroyMesh` helpers | A mesh made of two buffers |
| B6 | Vertex and index binding in `Submit` with `VaoBindState` | The triangle draws through the new path |
| B7 | `WriteBuffer` (`DeviceLocal` + `CopyDst`) | A uniform buffer for the camera updates each frame |
| B8 | `Upload` buffers: mapped creation, device-owned frame fences, `FrameRingAllocator` | Per-frame data written without stalls; fences tested |
| B9 | Buffer entries in bind groups, dynamic offsets, alignment checks | Per-object transforms through one bind group |
| B10 | `CopyBuffer` and `Readback` | A buffer round-trip test passes |

B1 to B6 are stage B of `pipelines-and-bind-groups.md`; B7 and B8 arrive with stage C/E; B9 is stage E; B10 is optional.

---

## 11. Pitfalls

| Pitfall | Symptom | Fix |
|---|---|---|
| `glNamedBufferSubData` on a buffer created without `GL_DYNAMIC_STORAGE_BIT` | `GL_INVALID_OPERATION` | Require `CopyDst` in validation for `WriteBuffer` |
| Map flags not a subset of the storage flags | `GL_INVALID_OPERATION` from the map call | Derive both from one function |
| Writing a mapped region the GPU is still reading | Flickering or corrupted data that varies per run | The fence protocol in 6.2; regions per frame in flight |
| Forgetting `GL_MAP_COHERENT_BIT` | CPU writes not visible when the GPU reads | Use coherent, or flush explicitly |
| Unaligned uniform offset | `GL_INVALID_VALUE` from `glBindBufferRange` | `AlignUp` with the queried alignment |
| Uniform block larger than the limit | Link or bind errors | Validate against `maxUniformBlockSize`; use a storage buffer for big arrays |
| Using `info->mapped` after `Destroy` | Crash or silent corruption | Destroy unmaps first; don't cache `mapped` outside the ring allocator |
| Destroying a buffer a bind group or VAO still references | Draws read nothing or error | Destroy groups first; debug validation of live handles |
| A global "last vertex buffer" cache | Wrong buffer after a pipeline switch | Cache per VAO (7.1) |
| Casting a 64-bit size to `GLsizeiptr` or 32-bit without a check | Truncated sizes | Validate the range once, then cast |
| Assuming a new buffer is zeroed | Garbage on first use | Document "undefined" or clear in debug builds |
| Blocking `glClientWaitSync` with a huge timeout | Frame hitches | A short timeout and a logged warning when it triggers |

---

## 12. Reconciliation with the earlier guides

| Topic | Earlier | Now |
|---|---|---|
| Buffers | `descriptors-review.md` offered "first-class pool" (option Y) as a later decision | **Decided: first-class.** `GLMeshCreate` is replaced by `UploadMesh`, which calls `CreateBuffer` twice |
| Hot record | `GLBufferHot {id, size, usage, memory, pad}` | Same, with `usage` as `U16` and a `flags` byte |
| `BufferDesc::debugName` | `const char*` | `std::string_view`, copied into `BufferInfo` |
| `BufferInfo` | `{BufferDesc desc, name, mapped}` | Fields copied individually, since `BufferDesc` holds a view |
| `MemoryType` mapping table | In the descriptors review | Section 5.1 here supersedes it |
| Frame fences | Implied in the allocator guide | The device owns them (6.2) |
| Pending deletes | Up to three names | Buffers use `ids[0]` only |
| `glmesh-port.md` and `glmesh-restructure.md` | VAO + VBO + EBO created together | Still useful for validation and attribute translation; the VAO now belongs to the pipeline |

---

## 13. References

Titles and authors are from memory; search for them rather than trusting my wording.

- **OpenGL wiki: "Buffer Object"**: storage flags, mapping, persistent and coherent mapping, immutable storage.
- **OpenGL wiki: "Buffer Object Streaming"**: the strategies compared in section 6, including persistent mapping with fences.
- **OpenGL wiki: "Uniform Buffer Object"** and **"Shader Storage Buffer Object"**: block layouts (`std140`, `std430`), binding points, alignment limits.
- **OpenGL wiki: "Sync Object"**: `glFenceSync` and `glClientWaitSync`.
- **`glBufferStorage` / `glNamedBufferStorage` reference pages**: the flag bits and their rules.
- **Everitt, Foley, McDonald, Sellers**, *Approaching Zero Driver Overhead in OpenGL* (GDC 2014): persistent mapping, multi-draw, why buffer streaming matters.
- **Vulkan Memory Allocator docs** (GPUOpen): how `MemoryType`-style usage maps onto real memory types; good background for the Vulkan port.
- **D3D12 heap types** (default, upload, readback): where your `MemoryType` names come from.
- Companion guides: `pipelines-and-bind-groups.md`, `descriptors-review.md`, `cpp-custom-data-structures-and-allocators.md`, `rendering-resource-system-design.md`, `plan.md`.
