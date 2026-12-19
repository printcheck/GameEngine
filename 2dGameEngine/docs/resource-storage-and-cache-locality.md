# Resource Storage and Cache Locality — Design Plan

Goal: replace "every asset is its own heap object behind a `unique_ptr<IThing>`" with
"every asset is a small record in a contiguous pool, referred to by a handle".

This guide explains *why* each piece exists, how the pieces fit together, the decisions you
still need to make (with pros/cons), types and prototypes (no full implementations — that part
is yours), a step-by-step order of work, and where the posted code can improve.

---

## 0. TL;DR

1. Hand out **handles** (index + generation), not pointers. Nothing outside the manager ever holds an address into a pool.
2. Store assets in **pools**: a contiguous array of slots + a free list. Slot index = handle index.
3. Split each asset into a **hot record** (what the draw loop reads every frame: GL ids, counts, formats — 16 bytes ideally) and a **cold record** (descriptors, names, paths, CPU-side data).
4. Take the **backend out of the per-asset record**. No vptr per asset; the one virtual boundary sits at the device/manager level.
5. Keep **AssetId** (stable, serialized, hashed) separate from **Handle** (runtime slot, rebuilt every run). Hashing happens at load time, never in the draw loop.
6. Be honest about scale: at a few hundred assets the whole table fits in L1 anyway. Build this for the structural benefits first (safety, hot reload, deferred delete, Vulkan-readiness); the locality payoff grows with asset and draw counts. Measure (section 9).

---

## 1. What the current code does, and what it costs

```
ResourceManager::CreateTexture  ──►  unique_ptr<ITexture>  ──►  [ vptr | GLuint id | desc … ]   heap block A
ResourceManager::CreateMesh     ──►  unique_ptr<IMesh>     ──►  [ vptr | vao | vbo | ibo … ]    heap block B
ResourceManager::CreateShader   ──►  unique_ptr<IShader>   ──►  [ vptr | program | … ]          heap block C
```

- **One `malloc` per asset.** Blocks land wherever the allocator puts them, interleaved with unrelated allocations. Walking 200 textures touches 200 unrelated cache lines.
- **A vptr per object, and an indirect call per use.** Calling `tex->Bind()` loads the vptr (miss 1), loads the vtable entry (miss 2, usually cached), then the object's real fields (same line as the vptr, fine). Two dependent loads before any useful work.
- **Ownership is scattered.** Whoever holds the `unique_ptr` owns the asset. There is no single place to iterate, hot-reload, count, defer deletion, or report leaks.
- **Pointers are fragile.** A raw `ITexture*` stored in a material dangles the moment the texture is destroyed, and nothing tells you.

Cache refresher (order of magnitude, desktop x86): an L1 hit costs a few cycles, L2 ~12–14, L3 ~40, main memory a couple of hundred cycles. A cache line is 64 bytes: the CPU always loads 64 aligned bytes, so the goal is *useful data per line*, and *predictable order* so the prefetcher can run ahead.

---

## 2. The pieces and how they work together

### 2.1 Handle (index + generation)

A handle is a small integer pair that names a slot in a pool:

```
Handle { index, generation }
```

- `index` says where the slot is. Lookup is `pool[index]`: one array access, no hashing, no pointer chase.
- `generation` says *which occupant* of that slot you mean. Each slot has its own counter; it is incremented when the slot is freed. A handle whose generation no longer matches is **stale** and lookup returns `nullptr` instead of garbage.
- Generation `0` is reserved for "invalid", so a zero-initialized handle is never valid. (This matches the `IsValid() => generation != 0` rule in your `Handle<Tag>` draft.)
- `Tag` is a phantom type so `TextureHandle` and `MeshHandle` cannot be mixed up at compile time.

Why it matters for locality: because nobody holds addresses, the manager is free to put the data wherever is best (and to move it, grow the pool, or swap the contents for a hot reload) without fixing up users.

### 2.2 Pool (slots + free list)

```
index:        0      1      2      3      4
slots:     [ A:g1 ][ B:g1 ][ free ][ D:g3 ][ free ]
freeList:  [ 4, 2 ]            ← stack of reusable indices
```

- Allocate: pop an index from the free list (or push a new slot), write the record, return `{index, slot.generation}`.
- Free: bump that slot's generation, push the index onto the free list. Old handles to it now fail the generation check.
- Live assets stay in place; the array can have holes. That is fine for random access by handle (the dominant pattern).

### 2.3 Hot / cold split

Not all fields of an asset are equal:

| Hot (read per draw / per bind) | Cold (read at load, debug, tools, reload) |
|---|---|
| `GLuint` id, width, height, format, mip count, index count, index type, program id | `TextureDesc`, source path, debug name, CPU-side pixel/vertex copy, error log, `std::string`s |

If hot and cold live in one struct, every cache line loaded for the draw loop is mostly cold bytes you didn't need. Splitting means a 16-byte hot record: **4 per cache line**. Cold data sits in a parallel array, indexed by the same slot index, and is touched only on slow paths.

Alignment trick: if the record size is a power of two (16) and the array base is aligned to at least that size, **no record ever straddles a cache line**. `static_assert(sizeof(Hot) == 16)` is cheap insurance.

### 2.4 Backend lives outside the per-asset record

Today `m_backend != OpenGl` is checked at runtime per call and the asset type is chosen through `ITexture`. But a running program uses *one* backend. So:

- The **per-asset record** should be a plain struct of backend data (`GLTextureHot { GLuint id; … }`).
- The **backend boundary** (OpenGL vs Vulkan) should sit one level up, at the device/manager: `IRenderDevice::CreateTexture(desc) -> TextureHandle`. One virtual call per create/destroy, **zero virtual calls on asset memory**.
- Each backend owns its own pools of its own record types (`GLDevice` owns `ResourcePool<TextureTag, GLTextureHot, GLTextureCold>`; a later `VkDevice` owns `VkTextureHot` pools).
- Handles and descriptors (`TextureDesc`, `MeshDesc`, `ShaderDesc`) are backend-agnostic, which is what lets you add Vulkan without an abstraction refactor.

### 2.5 AssetId vs Handle

Two different identities, two different jobs:

| | **AssetId** | **Handle** |
|---|---|---|
| Lifetime | Permanent; written to disk | This run only |
| Meaning | "Which asset is this" (type/category bits + id, dependency list) | "Which slot holds it right now" |
| Lookup | Hash map (`FastHash`) — slow path | Array index — hot path |
| Used by | Serializer, asset pipeline, tools | Renderer, materials, draw items |

Load flow: the serializer reads an asset and its dependency ids → looks each id up in `AssetId → Handle` (hashing happens here) → stores the resulting **handles** inside the dependent asset (a material stores `TextureHandle`s). From then on, no hashing.

Hot reload falls out for free: re-compile a shader, overwrite the record *behind the same handle*; every material already holding that handle sees the new program next frame.

---

## 3. Honest scale check

- 1,000 textures × 16 B hot record = 16 KB. A typical L1 data cache is 32–48 KB. At this size the table is cache-resident whatever you do, and a pointer-chasing version loses mostly to the extra indirections and vtable calls, not to RAM misses.
- The draw loop also reads transforms, draw items, material data, etc., which compete for the same cache. Compact tables leave more room for them.
- In OpenGL, **state changes and draw-call count** typically cost far more than the asset-table lookups. Sorting draws by (shader, material, texture, mesh) both reduces state changes and makes your table accesses near-sequential, so the two ideas reinforce each other. (See the Ericson and Everitt references.)

Conclusion: do this now because it gives you safe handles, central ownership, deferred deletion and hot reload, and because it is cheap to do before the codebase grows. Treat the cache numbers as something to *verify*, not assume.

---

## 4. Decisions to make (options and pros/cons)

### D1 — Handle layout

| Option | Layout | Pros | Cons |
|---|---|---|---|
| A | `uint32 index; uint32 generation` (8 B) | No limits in practice; trivial code | 8 B per handle in every material/draw item; harder to pack into a 64-bit sort key |
| B | 16-bit index + 16-bit generation in one `uint32` | 4 B; packs into sort keys; this is Sokol's layout (your draft's 16-bit shift) | Max 65,535 slots per pool; generation wraps after 65,536 reuses of one slot (stale handle could alias — vanishingly rare) |
| C | 20-bit index + 12-bit generation | Up to ~1M slots | Generation wraps after 4,096 reuses of a slot — more realistic with hot-reload churn |

Lean: **B** unless you expect >65k of one asset type (you won't for textures/meshes/shaders; particles or entities would be a different pool design).

### D2 — Pool layout: sparse slots vs dense array with indirection

| Option | How | Pros | Cons |
|---|---|---|---|
| Sparse slots + free list | Handle index = slot index; holes allowed | Lookup is one array access; elements never move | Iterating all live assets skips holes |
| Dense array + indirection (slot map) | Handle → `indirection[index]` → dense position; delete = swap-and-pop | Perfectly packed iteration | Every lookup pays an extra dependent load; removal must patch the moved element's indirection |

Lean: **sparse slots**. Your hot path is *lookup by handle*; full iteration only happens at shutdown, reload and tools. Revisit if you add systems that iterate every asset each frame.

### D3 — Where does the generation live?

| Option | Pros | Cons |
|---|---|---|
| Inside the slot next to the hot data (`struct Slot { Hot hot; uint16 gen; }`) | Validate + read in one cache line | Slot size may need padding to stay at 16 B (a 12 B hot + 2 B gen + pad = 16 works) |
| Separate `vector<uint16>` of generations | Denser if you ever scan "is this live" alone | Two cache lines touched per lookup |

Lean: **inline**. Random handle lookups dominate.

### D4 — Backing memory

| Option | Pros | Cons |
|---|---|---|
| `std::vector` with `reserve(capacity)` once, hard capacity | Simplest; pointers from `Get` stay valid until destroy | Fixed ceiling (return invalid handle when full, log it) |
| `std::vector` that grows | No ceiling | Growth reallocates and moves everything; any raw pointer you cached dies; RAII records get moved |
| `std::pmr::vector` on a long-lived arena | Ties into your allocator work; one allocation at startup | A bump arena never returns old buffers, so growth wastes memory — only use with fixed capacity |
| Chunked pages (N slots per page) | Grows without moving | `(chunk, offset)` math on lookup; slightly worse locality across chunk boundaries |

Lean: **reserve once, fixed capacity**, backed by a plain vector first; move to an engine-lifetime arena later as an optimization. Note: your per-frame stack arena with marker/rewind is the *wrong lifetime* for assets (assets die in arbitrary order). Pools are the right allocator shape for this; an arena is only the place the pool's one-time block can come from.

### D5 — Backend polymorphism

| Option | Pros | Cons |
|---|---|---|
| 1. Compile-time backend (`using Backend = GL;`, templates or `#if`) | Zero runtime dispatch anywhere | Can't switch backend at runtime; templates spread through renderer code |
| 2. Virtual `IRenderDevice` returning handles; each backend owns concrete pools | One virtual call per create/destroy; per-asset memory is plain structs; fits "Vulkan later without refactor" | Renderer must call through the device or a cached concrete pointer for hot accessors |
| 3. Keep per-asset `ITexture/IMesh/IShader` (status quo) | Familiar | vptr per asset, scattered allocations, can't store different sizes contiguously |

Lean: **2**.

### D6 — Record type: RAII class vs plain struct

| Option | Pros | Cons |
|---|---|---|
| Plain POD record + explicit `Create`/`Destroy` functions | Trivially copyable; pool may memcpy/move freely; GL deletion happens where you choose (deferred queue) | You must remember to destroy; leak if the pool is dropped without a teardown pass |
| RAII class (destructor calls `glDelete*`, move-only) kept inside the pool | Can't forget cleanup | Vector growth and slot reuse run move constructors/destructors; destructors fire at awkward times (mid-frame, wrong thread/context); harder to defer |

Lean: **POD hot record + explicit destroy**, with the pool's teardown iterating live slots in debug builds and asserting none are left.

### D7 — Error reporting

Today: `optional<unique_ptr<T>>` *plus* an `errorLog` out-string. Two "empty" states in the return value.

| Option | Pros | Cons |
|---|---|---|
| Return `Handle` (invalid = failure) + `errorLog` out param | Simple; matches what you have | Caller can ignore failure |
| `std::expected<Handle, Error>` (C++23) | Failure is in the type; carries the message | Needs C++23 or a library |
| Return invalid handle and also keep a "fallback" asset (pink checkerboard texture, magenta shader) | Engine keeps running; failures are visible | Needs the fallback assets created first |

Lean: **invalid handle + errorLog** now; fallback assets once you have materials.

### D8 — When are GPU objects actually deleted?

| Option | Pros | Cons |
|---|---|---|
| Immediately on `Destroy(handle)` | Simplest; GL's driver refcounts in-flight use | Won't survive a Vulkan port (object may still be in use by an in-flight frame) |
| Deferred queue retired after N frames | Same code works for Vulkan; no mid-frame deletion surprises | One small structure to write |

Lean: **deferred queue** from the start; in GL set N = 0 or 1 and it behaves almost like immediate.

---

## 5. Proposed types and prototypes

(Prototypes only; sizes and names are suggestions.)

```cpp
namespace Eng {

// ---- Handle (D1 = option B shown) -------------------------------------
template <typename Tag>
struct Handle {
  uint16_t index{0};
  uint16_t generation{0};                        // 0 == invalid
  constexpr bool IsValid() const { return generation != 0; }
  friend constexpr bool operator==(Handle, Handle) = default;
};

using TextureHandle = Handle<struct TextureTag>;
using MeshHandle    = Handle<struct MeshTag>;
using ShaderHandle  = Handle<struct ShaderTag>;

// ---- Hot / cold records (OpenGL backend) ------------------------------
struct GLTextureHot  { GLuint id; uint16_t width, height; uint8_t format, mips, flags, pad; };  // 12 B
struct GLTextureCold { TextureDesc desc; std::string debugName; std::filesystem::path source; };

struct GLMeshHot     { GLuint vao; uint32_t indexCount; uint8_t indexType, topology; uint16_t pad; }; // 12 B
struct GLMeshCold    { MeshDesc desc; std::string debugName; /* optional CPU copy */ };

struct GLShaderHot   { GLuint program; };                                                         // 4 B
struct GLShaderCold  { ShaderDesc desc; std::string debugName; /* uniform location cache */ };

// ---- Pool -------------------------------------------------------------
template <typename Tag, typename Hot, typename Cold>
class ResourcePool {
 public:
  explicit ResourcePool(uint32_t capacity);                // reserve once

  Handle<Tag>       Insert(const Hot& hot, Cold&& cold);   // invalid handle if full
  std::optional<Hot> Remove(Handle<Tag> h);                // returns old hot record so the caller can destroy the GL object
  bool              Contains(Handle<Tag> h) const;         // index in range && generation matches

  Hot*              TryGetHot(Handle<Tag> h);              // nullptr if stale
  const Hot*        TryGetHot(Handle<Tag> h) const;
  Cold*             TryGetCold(Handle<Tag> h);

  template <class Fn> void ForEachLive(Fn&& fn);           // slow path: shutdown, tools, reload
  uint32_t          LiveCount() const;
  uint32_t          Capacity() const;

 private:
  struct Slot { Hot hot; uint16_t generation{1}; };       // D3: generation inline
  std::vector<Slot>     m_slots;
  std::vector<Cold>     m_cold;                            // same index as m_slots
  std::vector<uint32_t> m_freeList;                        // stack of free indices
  uint32_t              m_live{0};
};

// ---- Manager (GL backend shown) ---------------------------------------
class ResourceManager {
 public:
  ResourceManager(RenderingAPI backend, const PoolCapacities& caps);

  TextureHandle CreateTexture(const TextureDesc&, const TextureSource*, std::string* errorLog = nullptr);
  ShaderHandle  CreateShader (const ShaderDesc&,                        std::string* errorLog = nullptr);
  MeshHandle    CreateMesh   (const MeshDesc&,                          std::string* errorLog = nullptr);

  void Destroy(TextureHandle);   void Destroy(ShaderHandle);   void Destroy(MeshHandle);

  // Hot-path accessors. Pointer valid until the next Create/Destroy.
  const GLTextureHot* Get(TextureHandle) const;
  const GLMeshHot*    Get(MeshHandle)    const;
  const GLShaderHot*  Get(ShaderHandle)  const;

  void CollectGarbage(uint64_t frameIndex);                // flush the deferred-delete queue

 private:
  struct PendingDelete { enum class Kind : uint8_t { Texture, Mesh, Shader } kind; GLuint id; uint64_t retireFrame; };

  ResourcePool<TextureTag, GLTextureHot, GLTextureCold> m_textures;
  ResourcePool<MeshTag,    GLMeshHot,    GLMeshCold>    m_meshes;
  ResourcePool<ShaderTag,  GLShaderHot,  GLShaderCold>  m_shaders;
  std::vector<PendingDelete> m_pending;
};

}  // namespace Eng
```

Rule to write down: **no Create/Destroy between "begin draw" and "end draw"**, so the pointers returned by `Get` stay valid for the whole draw pass. Queue creates/destroys and apply them between frames.

If you adopt D5 option 2, `IRenderDevice` declares the same `Create*/Destroy` prototypes, and `GLDevice` is this `ResourceManager`.

---

## 6. How a draw reads the data

```
Scene/Renderer builds DrawItem { MeshHandle, ShaderHandle, TextureHandle, … , sortKey }
        │
        ▼  sort by key (shader | texture | mesh)       ← table accesses become near-sequential
for each item in sorted order:
        │   const GLShaderHot*  s{rm.Get(item.shader)};    // 1 slot; same as last iteration most of the time → L1 hit
        │   const GLTextureHot* t{rm.Get(item.texture)};   // 16 B record, 4 per cache line
        │   const GLMeshHot*    m{rm.Get(item.mesh)};
        │   if (s->program != lastProgram) glUseProgram(s->program);
        │   if (t->id      != lastTexture) glBindTextureUnit(0, t->id);
        │   glBindVertexArray(m->vao);
        └─► glDrawElements(…, m->indexCount, …);
```

Nothing here touches a descriptor, a string, a vtable, or a heap block you didn't allocate on purpose. The cold arrays are not loaded at all.

---

## 7. Step-by-step plan (you write the code)

1. **Settle D1** and finish `Handle<Tag>`. *Check:* default handle is invalid; `TextureHandle` and `MeshHandle` are not convertible to each other (`static_assert`).
2. **Write `ResourcePool<Tag, Hot, Cold>` with no GL involved.** Use `struct DummyHot { int v; }`. *Check:* tests in section 8.
3. **Define the Hot/Cold records** per asset type with `static_assert(sizeof(Slot) == 16)` (or 8/32 if you decide so). Move everything the draw loop does not need into Cold.
4. **Convert `GLTexture`, `GLMesh`, `GLShader`.** Replace the `static Create` that returns an owning object with functions like
   `bool GLCreateTexture(const TextureDesc&, const TextureSource*, GLTextureHot&, GLTextureCold&, std::string* err);`
   `void GLDestroyTexture(const GLTextureHot&);`
   (or keep the classes movable and RAII and accept D6's trade-off).
5. **Rewrite `ResourceManager`** to own the three pools and return handles. Delete `ITexture/IMesh/IShader` from the hot path; keep an interface only at the device level (D5).
6. **Update callers**: meshes, materials and draw items store handles, never pointers.
7. **Add the deferred-delete queue** and call `CollectGarbage(frameIndex)` once per frame.
8. **Add the sort key** to draw items (shader, texture, mesh) so access is ordered.
9. **Benchmark** (section 9). Only then consider the upgrades below.

Upgrades for later:
- SoA hot arrays if you start iterating one field across many assets (e.g. all texture ids).
- Slot-map style dense iteration (D2) if a system needs to walk every asset every frame.
- Pool storage from an engine-lifetime arena.
- `AssetId → Handle` registry on your `FastHash`, with dependency-ordered loading.
- Fallback assets for failed loads; hot reload by overwriting the record behind a handle.

---

## 8. Tests to write for the pool

- Insert returns a valid handle; `TryGetHot` returns the stored value.
- Remove then `TryGetHot(oldHandle)` returns `nullptr`.
- Insert after Remove reuses the index **and** the old handle stays invalid (generation changed).
- Fill to capacity: next Insert returns an invalid handle, nothing is corrupted.
- Remove everything then Insert N again: indices are reused, `LiveCount` is right.
- Generation wrap: force a slot through 65,536 reuses; generation never lands on 0.
- `ForEachLive` visits exactly the live slots.
- Cold and hot stay paired: after a remove/insert cycle, `TryGetCold(h)` belongs to the same asset as `TryGetHot(h)`.

---

## 9. Measuring (so you know it worked)

- Micro-benchmark: 10k handles, random order vs sorted order, lookup + read one field. Compare against the same count of `unique_ptr<Interface>` objects. Expect the gap to widen as counts grow and as other data competes for cache.
- Counters on Linux: `perf stat -e cache-references,cache-misses,L1-dcache-load-misses` on the benchmark; on Windows, VTune or Visual Studio's CPU profiling.
- In-engine: Tracy (or similar) zones around "resolve handles" and "submit draws". Also count `glUseProgram`/bind calls per frame before and after sorting; that number often matters more than anything above.

---

## 10. Where the posted code can improve

1. **Three different factory return conventions.** `GLTexture::Create` returns something you `std::move(*texture)` into `make_unique`, `GLShader::Create` returns something with `->release()`, `GLMesh::Create` returns a `unique_ptr` directly. Pick one signature for all backends' `Create` and the manager gets uniform.
2. **`optional<unique_ptr<T>>` has two empty states** (nullopt and a null pointer). Return a handle (D7) or `expected`.
3. **`GLTexture::Create(desc, source)` doesn't receive `errorLog`**, so the real GL error is lost and you only report "Failed to create GL texture". `CreateShader` passes it; make texture and mesh consistent.
4. **`CreateMesh` has `= nullptr` on the definition.** Default arguments normally belong on the header declaration; if the header also has it, that is a compile error, and if it doesn't, the other two functions are inconsistent. Put defaults in the header only, for all three.
5. **The backend check is copy-pasted three times.** With D5 option 2 it disappears (the backend is chosen once, when you construct the device).
6. **`std::unique_ptr<ITexture>(std::make_unique<GLTexture>(std::move(*texture)))`** moves a finished object into a new heap block purely to hand back a pointer. That is the allocation this guide removes.
7. **Naming:** `ResourceManger` is missing an "a" in the class and the file name. Cheap to fix now, annoying later (and it is one of the folder/rename jobs I can do for you).

---

## 11. References

Titles/authors are given from memory; search for them rather than trusting my wording. Roughly in the order they help.

**Handles and pools**
- Andre Weissflog, *Handles are the better pointers* (floooh.github.io, 2018). The best short argument for index+generation handles.
- Sokol headers (github.com/floooh/sokol), `sokol_gfx.h`: read the pool implementation (`_sg_pool_*`, slot index in the low bits, unique counter in the high bits). Your 16-bit-shift draft is this layout.
- Niklas Gray (BitSquid), *Managing Decoupling Part 4: The ID Lookup Table*. Handles and dense-vs-sparse storage, from an engine team.
- Robert Nystrom, *Game Programming Patterns*: the "Object Pool" and "Data Locality" chapters (free online).

**Data-oriented design and caches**
- Mike Acton, *Data-Oriented Design and C++* (CppCon 2014).
- Richard Fabian, *Data-Oriented Design* (free online book): hot/cold splitting, SoA vs AoS.
- Ulrich Drepper, *What Every Programmer Should Know About Memory* (2007): cache lines, associativity, prefetching.
- Jason Gregory, *Game Engine Architecture*: resource manager and memory chapters.

**Draw ordering and GL overhead**
- Christer Ericson, *Order your graphics draw calls around!* (realtimecollisiondetection.net, 2008): sort keys.
- Everitt, Foley, McDonald, Sellers, *Approaching Zero Driver Overhead in OpenGL* (GDC 2014): why state changes and draw count dominate.

**Your own allocator work**
- `std::pmr::memory_resource` (cppreference): where a long-lived arena could supply a pool's one-time block.
