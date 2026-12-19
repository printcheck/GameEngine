# Porting `GLMesh` to the Handle / Pool / GLDevice Design

Companion to `resource-storage-and-cache-locality.md` and `render-device-abstraction.md`.

Your current class is a good worked example: it is a small RAII object with three GL names, two counts, and seven virtual methods. Each member and each method has a clear destination in the new design. Prototypes only; the GL code is yours to write.

---

## 0. TL;DR

- `GLMesh` stops being an object. It becomes **three things**: a 12-byte **hot record** (what the draw call needs), a **cold record** (what destroy/tools need), and a few **functions** (create, destroy, and the draw step inside `GLDevice::Submit`).
- `m_vbo` and `m_ebo` are **not needed to draw**, only to delete, so they go in the cold record. This changes the pool's `Remove` and the deferred-delete queue slightly (section 4).
- `Bind`/`Unbind`/`Draw` disappear as methods. `Submit` does the bind with a state cache, and consecutive identical items can merge into one instanced draw.
- `Release()` + `~GLMesh()` (two delete paths) become a single path: `Destroy(handle)`.
- `GetId()` returns a raw GL name through the interface. That leaks the backend; in the new design nothing outside `GLDevice` needs it.

---

## 1. Member and method mapping

| Today | Goes to | Why |
|---|---|---|
| `m_vao` | `GLMeshHot::vao` | Bound on every draw |
| `m_indexCount` / `m_vertexCount` | `GLMeshHot::drawCount` (one of them, chosen at creation) + both kept in `GLMeshCold` | The draw call needs exactly one count; the other is for stats/tools |
| *(implicit)* index type, topology | `GLMeshHot::indexType`, `topology` (1 byte each, as small enums) | `glDrawElements` needs them; hard-coding them blocks 16-bit indices and strips/lines |
| `m_vbo`, `m_ebo` | `GLMeshCold::vbo`, `ebo` | Only used by delete and by future buffer updates |
| `Create(const MeshDesc&)` | `GLMeshCreate(desc, hot, cold, err)` called by `GLDevice::CreateMesh` | Same GL calls, writing into records instead of `new GLMesh` |
| `~GLMesh()` / `Release()` | `GLDevice::Destroy(MeshHandle)` → pool `Remove` → deferred queue → `glDelete*` | One path, deferred, can't double-delete |
| `Bind()` / `Unbind()` | State cache inside `Submit` (`if (vao != m_boundVao) glBindVertexArray(vao)`) | Unbinding after every draw defeats caching and costs a call; you rarely need it |
| `Draw()` | The per-item body of `Submit` | Needs shader and texture context anyway |
| `GetId()` | Removed | Raw GL names shouldn't leave the backend |
| `GetVertexCount()` / `GetIndexCount()` | `device.GetDesc(handle)` or a cold-data accessor | Stats and tools, not the hot path |
| Private ctor + `static Create` | Not needed | There is no object to construct, so no private-constructor trick |

---

## 2. Proposed records

```cpp
// Backends/OpenGL/GLTypes.h
enum class IndexType : std::uint8_t { None, U16, U32 };
enum class Topology  : std::uint8_t { Triangles, TriangleStrip, Lines, Points };

struct GLMeshHot {                 // read by Submit, once per draw
  Eng::U32      vao;
  Eng::U32      drawCount;         // indexCount if indexed, else vertexCount
  IndexType     indexType;         // None => glDrawArrays path
  Topology      topology;
  std::uint8_t  flags;             // spare (e.g. "has instancing attribs")
  std::uint8_t  pad;
};                                 // 12 B; Slot = hot + 2 B generation -> 16 B
static_assert(sizeof(GLMeshHot) == 12);

struct GLMeshCold {                // destroy, queries, tools
  MeshDesc      desc;              // backend-agnostic descriptor (layout, sizes, etc.)
  Eng::U32      vbo, ebo;          // ebo == 0 if non-indexed
  Eng::U32      vertexCount, indexCount;
  std::string   debugName;
};
```

A small constexpr table maps `IndexType`/`Topology` to the `GLenum`s inside `Submit`. Storing a 1-byte enum instead of a 4-byte `GLenum` is what keeps the record at 12 bytes and keeps the record backend-neutral.

I'm assuming `MeshDesc` carries vertex bytes, a `VertexLayout`, and optional index bytes. If it has no index format, add one (U16 vs U32); 16-bit indices halve index bandwidth on meshes with under 65,536 vertices.

---

## 3. Create and destroy functions

```cpp
// Backends/OpenGL/Resources/GLMeshOps.h
bool GLMeshCreate(const MeshDesc& desc, GLMeshHot& outHot, GLMeshCold& outCold, std::string* errorLog);
void GLMeshDestroy(Eng::U32 vao, Eng::U32 vbo, Eng::U32 ebo);  // glDeleteVertexArrays + glDeleteBuffers
```

What `GLMeshCreate` does, in order (this is your existing `GLMesh::Create` logic, lightly reorganised; DSA calls to match your texture code):

1. **Validate the descriptor.** Vertex bytes non-empty; byte count is a multiple of the layout stride; index bytes (if any) match the index type. Fail early with a message in `errorLog`.
2. **Vertex buffer:** `glCreateBuffers`, then `glNamedBufferStorage(vbo, size, data, flags)`.
3. **Index buffer** (only if indexed): same two calls.
4. **VAO:** `glCreateVertexArrays`, `glVertexArrayVertexBuffer(vao, 0, vbo, 0, stride)`, then for each attribute `i`: `glEnableVertexArrayAttrib`, `glVertexArrayAttribFormat(vao, i, …, offset)`, `glVertexArrayAttribBinding(vao, i, 0)`. Your layout already makes shader location equal to element index, so `i` is the location. Finish with `glVertexArrayElementBuffer(vao, ebo)` if indexed.
5. **Fill `outHot` and `outCold`** only after everything succeeded.
6. **On any failure after a partial create, delete what you made.** The old `Create` probably leaks names on early returns. Cleanup on every exit path is the main place RAII helped; a small local scope-guard (or one `goto fail` style cleanup block) preserves that.

`GLMeshDestroy` is the old destructor body. Deleting the VAO does **not** delete the buffers attached to it, which is why all three names are needed.

---

## 4. Two consequences for the earlier guides

**4.1 `Remove` must hand back the cold record too.** The earlier prototype was `std::optional<Hot> Remove(Handle)`. For meshes, the names needed for deletion (`vbo`, `ebo`) live in the cold record. Change it to return both:

```cpp
template <typename Hot, typename Cold>
struct Removed { Hot hot; Cold cold; };

// in ResourcePool<Tag, Hot, Cold>
std::optional<Removed<Hot, Cold>> Remove(Handle<Tag> h);  // moves cold out of the pool
```

Moving the cold record out also means the strings in it are destroyed where *you* decide, not at some arbitrary point inside the pool.

**4.2 The pending-delete queue needs to carry up to three names.** A single `GLuint id` is not enough for meshes. Two reasonable shapes:

| Option | Pros | Cons |
|---|---|---|
| Per-kind vectors (`m_pendingTextures`, `m_pendingMeshes`, `m_pendingShaders`), each with its own small struct | Exact size for each kind, no wasted bytes, no kind switch | Three vectors to flush |
| One struct `{ Kind kind; Eng::U32 ids[3]; U64 retireFrame; }` | One vector, one flush loop | Wastes space for textures/shaders; a `switch (kind)` on flush |

Lean: **one struct with `ids[3]`**. The queue is short-lived and small; simplicity wins.

---

## 5. What the draw step looks like (shape only)

Inside `GLDevice::Submit`, per item:

```
m = m_meshes.TryGetHot(item.mesh)         // stale handle → skip + log once
if (m->vao != m_boundVao) { glBindVertexArray(m->vao); m_boundVao = m->vao; }
if (m->indexType != IndexType::None)
    glDrawElementsInstanced(toGL(m->topology), m->drawCount, toGL(m->indexType), nullptr, item.instanceCount);
else
    glDrawArraysInstanced  (toGL(m->topology), 0, m->drawCount, item.instanceCount);
```

If the renderer sorts by (shader, texture, mesh), identical consecutive items can be merged into **one instanced draw** by incrementing `instanceCount` before `Submit`. That is the real win from replacing `mesh->Draw()` with a batch: the old per-object `Bind`+`Draw` pair can never discover that ten neighbours are the same mesh.

---

## 6. Where the current class can improve

1. **Two delete paths.** `~GLMesh()` and `Release()` both exist. Unless each zeroes the names after deleting, one of them double-deletes (GL ignores deleting name 0 but not a stale name that was since reused). In the new design only `Destroy` deletes.
2. **GL names exposed through `IMesh::GetId()`.** Any caller using it is silently GL-only.
3. **`Unbind()` in a draw loop.** Binding VAO 0 between draws costs a driver call and forces the next `Bind` to redo work; a state cache removes both.
4. **Implicit draw state.** If `Draw()` hard-codes `GL_TRIANGLES` and `GL_UNSIGNED_INT`, those belong in the descriptor so lines, strips, and 16-bit indices work.
5. **Private ctor + raw `new` in `Create`.** `std::make_unique` can't reach a private constructor, which pushes you into `unique_ptr<IMesh>(new GLMesh)`. Another reason the record-plus-function shape is cleaner.

---

## 7. Step-by-step for this class

1. Add `IndexType` / `Topology` to `Core/RenderTypes.h` (or wherever your descriptors live) and make sure `MeshDesc` can express them.
2. Add `GLMeshHot` / `GLMeshCold` to `GLTypes.h` with the `static_assert`s.
3. Create `GLMeshOps.h/.cpp`. **Copy** the body of `GLMesh::Create` into `GLMeshCreate`, rewriting its return statements to fill the records, and add cleanup on failure. Copy the destructor body into `GLMeshDestroy`.
4. Change `ResourcePool::Remove` to return `Removed<Hot, Cold>` (section 4.1) and update its tests.
5. Extend the pending-delete struct (section 4.2).
6. In `GLDevice`: implement `CreateMesh` (`GLMeshCreate`, then `m_meshes.Insert`), `Destroy(MeshHandle)` (`Remove`, then push `{Mesh, {vao, vbo, ebo}, retireFrame}`), `GetDesc(MeshHandle)` (cold `desc`), and the flush in `BeginFrame`.
7. Add the mesh part of `Submit` (section 5), first without the bind cache, then with it.
8. Move callers from `unique_ptr<IMesh>` to `MeshHandle`. Keep `GLMesh` compiling until the last caller is moved; delete it, `IMesh`, and the mesh branch of `ResourceManger` together.
9. Test with `NullDevice` for handle flow, and in a real window with a single triangle for the GL path.

---

## 8. Later upgrades (don't build yet)

- **Shared vertex/index buffers.** One large VBO and EBO with per-mesh `baseVertex`/`firstIndex` ranges, instead of three GL names per mesh. The hot record then carries `firstIndex` and `baseVertex`, the cold record carries a buffer range, and `glMultiDrawElementsBaseVertex` or indirect draws become possible. This is the main locality win on the GPU side.
- **Streaming/updatable meshes** (`glNamedBufferSubData`, persistent mapping): keep `vbo` in cold and add a `flags` bit in hot so `Submit` can tell dynamic meshes apart.
- **Bounds in the descriptor** for culling, exposed through `GetDesc`.

---

## 9. References

Titles and authors are from memory; search for them rather than trusting my wording.

- **OpenGL wiki, "Direct State Access"** and **"Vertex Specification Best Practices"** (khronos.org/opengl/wiki): the `glVertexArray*` family, and why attribute format and buffer binding are separate.
- **Everitt, Foley, McDonald, Sellers**, *Approaching Zero Driver Overhead in OpenGL* (GDC 2014): shared buffers, multi-draw, indirect draw.
- **bgfx** (github.com/bkaradzic/bgfx): `createVertexBuffer` / `createIndexBuffer` handle-based mesh storage.
- **sokol_gfx.h** (github.com/floooh/sokol): `sg_make_buffer` and pool handling, small enough to read in an evening.
- Companion guides: `resource-storage-and-cache-locality.md` (handles, pools, hot/cold) and `render-device-abstraction.md` (the `IRenderDevice` layer).
