# Restructuring `GlMesh.cpp`

Companion to `glmesh-port.md`, `render-device-abstraction.md` and `resource-storage-and-cache-locality.md`. Those described the target shape from the class declaration alone. Now that I've seen the implementation, this guide maps **your actual code, piece by piece**, to where it goes, and corrects three things I got wrong or assumed (section 9).

Prototypes and checklists only; the GL code stays yours.

---

## 0. TL;DR

Your file does five jobs in one place. Split them:

1. **Validate the descriptor** (the four `assert`s) → a backend-agnostic `ValidateMeshDesc` in Core that returns errors instead of asserting.
2. **Translate engine formats to GL** (`ComponentCount`, `IsIntegerFormat` and the hard-coded `GL_FLOAT` / `GL_UNSIGNED_INT`) → one table-driven function in `GLFormat`.
3. **Create the GL objects** (`Create`'s body) → `GLMeshCreate(desc, hot, cold, err)`.
4. **Delete the GL objects** (`Release`) → `GLMeshDestroy(vao, vbo, ebo)`, called from the deferred-delete flush.
5. **Bind and draw** (`Bind`, `Unbind`, `Draw`) → the mesh step inside `GLDevice::Submit`.

Do it in two phases: **Phase 1** ports exactly what you have (non-indexed meshes). **Phase 2** adds index buffers, which the current code doesn't have yet (`m_ebo` is never created and `m_indexCount` is always 0).

---

## 1. Where each part of the file goes

| Current code | Destination | Notes |
|---|---|---|
| `assert(!desc.vertices.empty())`, `attributes.empty()`, `stride > 0`, `size % stride == 0` | `Core/MeshDesc.cpp`: `ValidateMeshDesc` | Not GL-specific, so Vulkan reuses it. Returns false + message. |
| `ComponentCount()` and `IsIntegerFormat()` (two switches) | `GLFormat.h/.cpp`: `ToGL(VertexFormat)` returning `{componentCount, glType, isInteger}` | One table = one place to extend when you add `Byte4`, `Half2`, etc. |
| `glGenVertexArrays` … `glBufferData` … attribute loop | `GLMeshCreate` | Same calls (or DSA equivalents, section 4). |
| `m_vertexCount = vertices.size() / stride`, `m_indexCount = 0` | Filled into `GLMeshHot::drawCount` and `GLMeshCold::{vertexCount,indexCount}` | Computed once at creation. |
| `glGetError()` check, `Release()` then `return nullptr` | `CheckGLError(...)` helper + `GLMeshDestroy` on the failure path | Better attribution (section 3). |
| `~GLMesh()`, `Release()` | `GLMeshDestroy(vao, vbo, ebo)` | Called only from the device's deferred-delete flush. |
| `Bind()`, `Unbind()` | State cache in `GLDevice::Submit` | Remove `Unbind` entirely. |
| `Draw()` (`glDrawArrays(GL_TRIANGLES, 0, count)`) | Non-indexed branch of `Submit` | `topology` and `drawCount` come from the hot record. |
| `GetId()`, `GetVertexCount()`, `GetIndexCount()` | Removed / `GetDesc(handle)` / cold record | See `glmesh-port.md` section 1. |

Resulting file layout (adjust to your naming):

```
Engine/Renderer/
  Core/            MeshDesc.h/.cpp   (descriptor + ValidateMeshDesc)
  Backends/OpenGL/
    GLTypes.h               GLMeshHot / GLMeshCold / enums
    GLFormat.h/.cpp         ToGL(VertexFormat | Topology | IndexType)
    GLError.h/.cpp          DrainGLErrors, CheckGLError
    Resources/GLMeshOps.h/.cpp   GLMeshCreate, GLMeshDestroy
    GLDevice.h/.cpp         pools, CreateMesh/Destroy, Submit
```

---

## 2. What improves in the current code

1. **Validation disappears in release builds.** `assert` is compiled out under `NDEBUG`. A bad descriptor in a release build (or from loaded data) walks straight into GL calls. Asserts are for "this can't happen if the engine is correct"; bad *input* needs a returned error. Keep asserts for internal invariants only.
2. **Attribute validation is missing.** Nothing checks that each attribute fits inside the stride (`offset + componentCount * 4 <= stride`), that slots are unique, or that `slot < GL_MAX_VERTEX_ATTRIBS`. Query `GL_MAX_VERTEX_ATTRIBS` once when the device is created and pass it to validation.
3. **`glGetError()` can blame the wrong code.** It returns the oldest flagged error, which may come from an earlier unrelated call. Drain it before your creation sequence, check once at the end, and (better) install a debug callback (section 3).
4. **Two switches for one translation.** `ComponentCount` and `IsIntegerFormat` both switch over the same enum, and the GL type (`GL_FLOAT` / `GL_UNSIGNED_INT`) is hard-coded separately in the loop. A single `ToGL(format)` returning all three removes the drift risk.
5. **`Draw()` rebinds every call** and `Unbind()` rebinds 0. A state cache in `Submit` removes both.
6. **Global-vs-`Eng` namespace mix.** The helpers are in `Eng::` (anonymous), but `GLMesh` is global. Pick one namespace for the GL backend (for example `Eng::GL`) as part of the move.
7. **Cosmetic:** `<cstdint>` is needed for `std::uintptr_t` (it works through transitive includes today), and `<span>` is included but unused.
8. **The `reinterpret_cast<const void*>` offset trick** is a leftover of the old `glVertexAttribPointer` API. DSA takes a plain `GLuint` offset (section 4).

---

## 3. Error handling: where each failure is caught

| Failure | Caught by | How |
|---|---|---|
| Empty vertex data, `stride == 0`, size not a multiple of stride, attribute out of bounds, duplicate or too-high slot | `ValidateMeshDesc` | Returns false + message; **no GL call has happened** |
| GL out-of-memory or invalid-operation during creation | `CheckGLError` after the sequence | `DrainGLErrors()` at the start so the result is about *this* function |
| Anything at runtime | GL debug callback | Install once at device creation, in debug builds |

The debug callback (`glDebugMessageCallback`, core since GL 4.3, plus `glEnable(GL_DEBUG_OUTPUT)`; add `GL_DEBUG_OUTPUT_SYNCHRONOUS` while developing so a breakpoint in the callback shows the offending call in the stack) gives you readable text instead of an enum, and it covers every call, not only the ones you remembered to check.

Prototype:

```cpp
// GLError.h
void DrainGLErrors();                                          // while (glGetError() != GL_NO_ERROR) {}
bool CheckGLError(const char* what, std::string* errorLog);    // false + message on error
```

---

## 4. Decision: keep bind-based GL or move to DSA?

| Option | Pros | Cons |
|---|---|---|
| **A. Keep** `glGenVertexArrays`/`glBindBuffer`/`glVertexAttribPointer` | Works on GL 3.3 core; the code already works | Mutates global bind state (needs the unbind dance); element-buffer pitfall in Phase 2 (below); void-pointer offsets |
| **B. DSA** (`glCreateBuffers`, `glNamedBufferStorage`, `glCreateVertexArrays`, `glVertexArray*`) | Matches your texture code; no global bind state touched; no unbinds; plain integer offsets; one call attaches the index buffer | Requires GL 4.5 (or ARB_direct_state_access) |

Lean: **B**, since your textures already require DSA.

The DSA call set for Phase 1, in order (names only):

1. `glCreateBuffers(1, &vbo)`, then `glNamedBufferStorage(vbo, size, data, flags)`. Flags `0` = immutable contents; add `GL_DYNAMIC_STORAGE_BIT` if you later want `glNamedBufferSubData`. (`GL_STATIC_DRAW` was only a usage hint; immutable storage replaces the guessing.)
2. `glCreateVertexArrays(1, &vao)`
3. `glVertexArrayVertexBuffer(vao, 0, vbo, 0, stride)`: buffer binding index 0, offset 0, your stride
4. For each attribute: `glEnableVertexArrayAttrib(vao, slot)`, then `glVertexArrayAttribFormat` (float formats) or `glVertexArrayAttribIFormat` (integer formats) with `(vao, slot, componentCount, glType, offset)`, then `glVertexArrayAttribBinding(vao, slot, 0)`

The attribute loop keeps its shape; the only per-iteration decision is still "integer or float", now driven by `ToGL(attribute.format).isInteger`.

**Phase 2 pitfall if you stay on option A:** `GL_ELEMENT_ARRAY_BUFFER` binding is stored *in the VAO*. Binding the EBO while the VAO is bound attaches it; unbinding it (or binding 0) *while the VAO is still bound* detaches it. Your current `glBindBuffer(GL_ARRAY_BUFFER, 0)` after `glBindVertexArray(0)` is fine, but copy that pattern to the element buffer and you get a mesh that silently stops drawing indexed. DSA's `glVertexArrayElementBuffer` removes the whole class of mistake.

---

## 5. Prototypes

```cpp
// Core/MeshDesc.h
bool ValidateMeshDesc(const MeshDesc& desc, std::uint32_t maxVertexAttribs, std::string* errorLog);
//   checks: vertices non-empty, attributes non-empty, stride > 0, size % stride == 0,
//           each attribute: offset + componentCount*4 <= stride, slot unique, slot < maxVertexAttribs
//   (Phase 2: indices size multiple of index type size, indexType != None when indices present)

// Backends/OpenGL/GLFormat.h
struct GLVertexFormat { GLint componentCount; GLenum type; bool isInteger; };
GLVertexFormat ToGL(Eng::VertexFormat format);   // one table; assert(false) only for truly unreachable values
GLenum         ToGL(Topology topology);
GLenum         ToGL(IndexType type);             // Phase 2

// Backends/OpenGL/Resources/GLMeshOps.h
bool GLMeshCreate(const MeshDesc& desc, GLMeshHot& outHot, GLMeshCold& outCold, std::string* errorLog);
void GLMeshDestroy(Eng::U32 vao, Eng::U32 vbo, Eng::U32 ebo);
```

Skeleton of the body, mapped to your current lines (comments only):

```cpp
bool GLMeshCreate(const MeshDesc& desc, GLMeshHot& hot, GLMeshCold& cold, std::string* errorLog) {
  // Precondition: ValidateMeshDesc already passed (called by the device's public CreateMesh).
  DrainGLErrors();

  Eng::U32 vbo{0}, vao{0};
  // vbo  <- your glGenBuffers/glBufferData lines (or DSA step 1)
  // vao  <- your glGenVertexArrays + attribute loop, loop body uses ToGL(attribute.format)
  //         (or DSA steps 2-4)

  if (!CheckGLError("mesh creation", errorLog)) {
    GLMeshDestroy(vao, vbo, /*ebo*/ 0);          // replaces mesh->Release(); return nullptr
    return false;
  }

  // hot  <- { vao, drawCount = vertexCount, IndexType::None, Topology::Triangles, 0, 0 }
  // cold <- { desc, vbo, ebo = 0, vertexCount = vertices.size() / stride, indexCount = 0, debugName }
  return true;
}

void GLMeshDestroy(Eng::U32 vao, Eng::U32 vbo, Eng::U32 ebo) {
  // your Release() body, minus the member zeroing (there are no members any more).
  // Deleting name 0 is silently ignored by GL, so you may delete unconditionally if you prefer.
}
```

---

## 6. Phase 2: add index buffers

1. `MeshDesc`: add `indices` (bytes) and `IndexType`; add the checks listed under `ValidateMeshDesc`.
2. `GLMeshCreate`: create the EBO with the same two buffer calls as the VBO, attach it with `glVertexArrayElementBuffer(vao, ebo)` (DSA) or while the VAO is bound (option A), and set `drawCount = indexCount`, `indexType`.
3. `Submit`: the indexed branch (`glDrawElementsInstanced`) next to the existing `glDrawArraysInstanced` branch, chosen by `hot.indexType`.
4. Tests: an indexed quad (4 vertices, 6 indices) next to the triangle. Same VBO layout, different draw path.

---

## 7. Step-by-step (Phase 1)

1. Create `GLTypes.h` with `GLMeshHot` / `GLMeshCold` / `IndexType` / `Topology` (see `glmesh-port.md` section 2).
2. Write `ToGL(VertexFormat)` in `GLFormat`; delete `ComponentCount` / `IsIntegerFormat` from the old file only after the new function is used.
3. Write `ValidateMeshDesc` in Core, with unit tests (empty vertices, bad stride, attribute past the stride, duplicate slots). This needs no GL context.
4. Write `GLError` helpers. Install the debug callback in `GLDevice::Create`.
5. Write `GLMeshCreate` / `GLMeshDestroy` by moving your existing lines as in the skeleton.
6. Wire `GLDevice::CreateMesh` (validate, `GLMeshCreate`, `Insert`), `Destroy(MeshHandle)` and the mesh step of `Submit`.
7. Render the same triangle through the new path; confirm identical output.
8. Move callers to `MeshHandle`; delete `GlMesh.h/.cpp` and `IMesh`.
9. Then Phase 2.

---

## 8. Tests that become possible

- `ValidateMeshDesc` table tests (no GL).
- `ToGL(VertexFormat)`: every enum value maps to the expected component count / type / integer flag, and a `static_assert` or test that the table covers the whole enum.
- GL path (with a context): create, check `GLMeshCold::vertexCount`, destroy, flush, assert `glIsVertexArray(vao) == GL_FALSE` afterwards.

---

## 9. Corrections to my earlier guides

- **I said `Release()` plus the destructor risked a double delete.** Your `Release()` zeroes every name after deleting, so it is idempotent and the code is safe. The remaining point is only that two ways to delete is one more than needed, and deferred deletion wants a single path.
- **I said your layout makes shader location equal to element index** ("`i` is the location"). This code uses `attribute.slot`, so use `slot`. If your layout builder assigns `slot = index`, the two agree; if not, `slot` is the authority.
- **I assumed the creation code was DSA-based.** It is bind-based. Section 4 gives both paths.

---

## 10. References

Titles and authors are from memory; search for them rather than trusting my wording.

- **OpenGL wiki: "Direct State Access"** and **"Vertex Specification"** (khronos.org/opengl/wiki): the `glVertexArray*` family, binding indices, and the element-buffer-in-VAO rule.
- **OpenGL wiki: "Debug Output"**: `glDebugMessageCallback`, severity filtering, synchronous mode.
- **OpenGL wiki: "OpenGL Error"**: how `glGetError` behaves and why draining matters.
- **`glBufferStorage` / `glNamedBufferStorage`** reference pages: immutable storage and the flag bits.
- Companion guides: `glmesh-port.md` (records and the draw step), `render-device-abstraction.md` (device layer), `resource-storage-and-cache-locality.md` (handles and pools).
