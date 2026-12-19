# Descriptor Header Review

Companion to `render-device-abstraction.md`, `glmesh-port.md`, `glmesh-restructure.md`. This reviews your descriptor header (`ShaderDesc`, `TextureDesc`, `TextureSource`, `MeshDesc`, `BufferDesc`) against the device/pool design: what is already right, what needs to change, and what decisions it opens up. Prototypes only.

---

## 0. TL;DR

1. **Descriptors are input, not storage.** Every `std::span` and `const char*` in them points at the caller's memory and is valid only during the `Create*` call. The device must copy what it keeps into a small owning **info** record (`MeshInfo`, `TextureInfo`...) in the cold pool. This corrects the `MeshDesc desc` field I put in the cold-record sketches.
2. **`ShaderDesc` is one stage.** A GL draw needs a linked *program*. Decide what `ShaderHandle` means (a stage, or a program) before porting shaders (section 4).
3. **You already have `BufferDesc`.** That makes buffers a candidate for a first-class pool, with meshes built on top of it. This is the biggest design decision this header opens (section 3).
4. **`TextureUsage` isn't a flag set** (`DepthStencil = 3` collides with `ShaderResource | RenderTarget`), and a texture you render into and then sample needs two usages at once.
5. **`TextureSource` repeats `width`, `height`, `depth` and `format` from `TextureDesc`**, so the two can disagree, and it carries no byte size to validate against.
6. Housekeeping: put everything in `Eng`, add the missing `<cstddef>`/`<cstdint>`, define bitwise operators for the flag enums, and use `Eng::U8`/`U64` consistently.

---

## 1. Verdict per type

| Type | Keep | Change |
|---|---|---|
| `ShaderDesc` | `ShaderFormat`/`ShaderStage` enums; spans for source | One stage only (section 4); add `entryPoint` (SPIR-V needs it) and `debugName` |
| `TextureDesc` | Size, mips, format, usage | Usage as flags; add dimension (2D/Cube/3D/Array), array layers, sample count, `debugName`; decide what `mipLevels = 0` means |
| `TextureSource` | `data`, `rowPitch` | Drop the repeated width/height/depth/format (or validate them against the desc); add `dataSize` and which mip/layer this data is |
| `MeshDesc` | Spans are the right form for an input | Add topology, `debugName`; decide index policy (section 2); never store it |
| `BufferDesc` | Usage flags, `MemoryType`, `structStride` | Needs initial data at creation, operators for the flags, copy `debugName` |

---

## 2. `MeshDesc` is an order form, so what does the device keep?

Your fields:

```cpp
struct MeshDesc {
  std::span<const std::byte> vertices;
  std::span<const Eng::U32> indices;
  std::span<const Eng::VertexAttribute> attributes;
  Eng::U32 stride{0};
};
```

This is the right shape for **input**: no copies are made just to call `CreateMesh`. But it means the cold record cannot hold a `MeshDesc`, because the spans dangle the moment the caller frees its arrays, and copying `vertices` into the pool would keep a second CPU copy of every mesh next to the one in VRAM.

The cold record should own a summary instead:

```cpp
struct MeshInfo {                                   // lives in the cold pool, owns its data
  std::vector<Eng::VertexAttribute> attributes;     // copied: small
  Eng::U32     stride{0};
  Eng::U32     vertexCount{0};
  Eng::U32     indexCount{0};
  IndexType    indexType{IndexType::None};          // what was actually stored (see below)
  Topology     topology{Topology::Triangles};
  // AABB bounds here if you compute them at creation
  std::string  debugName;
};
// IRenderDevice:  const MeshInfo* GetInfo(MeshHandle) const;      // replaces GetDesc(MeshHandle)
```

**Indices.** Your `indices` span already exists, so index support is half there: `GLMesh::Create` just never uses it. Two policies for the stored index width:

| Option | Pros | Cons |
|---|---|---|
| Keep `span<const U32>`; the device stores U16 when `vertexCount <= 65535` and records the real `indexType` in the hot record | No API change; half the index memory and bandwidth for most meshes; the draw path already branches on `indexType` | A temporary conversion buffer at creation |
| Descriptor carries index bytes plus an explicit `IndexType` | Caller controls the format; no conversion | Every caller must pick a width and keep it in sync with the vertex count |

Lean: the first.

**Add to `MeshDesc`:** `Topology topology = Topology::Triangles;` and `std::string_view debugName` (copied into `MeshInfo`).

---

## 3. Buffers: first-class pool or internal detail of meshes?

You have a generic `BufferDesc` with `Vertex`, `Index`, `Indirect`, `Constant`, `ShaderRead`, `ShaderWrite`, `CopySrc`, `CopyDst`, and `DeviceLocal`/`Upload`/`Readback` memory. That is a full buffer abstraction, and it overlaps with what `GLMeshCreate` does internally (`glCreateBuffers`, storage, upload). You can organize this two ways:

| Option | How | Pros | Cons |
|---|---|---|---|
| **X. Buffers hidden inside meshes** (current plan) | `CreateMesh` makes its own GL buffers; `BufferDesc` is used only for other things | Fewest moving parts now | Two code paths that create and upload buffers (inside mesh, and for everything else); a Vulkan staging/VMA path written twice; shared vertex/index buffers need a separate allocator later |
| **Y. `BufferHandle` is a pool; meshes are built on top** | `CreateBuffer(BufferDesc, initialData)` is the only code that touches `glCreateBuffers` / VMA. `CreateMesh` calls it twice (vertices, indices), builds the VAO from their GL names, stores the two `BufferHandle`s in `MeshInfo` for cleanup | One implementation of create/upload/destroy per backend; UBOs, SSBOs and indirect buffers come for free; shared mesh buffers become a sub-allocator on `BufferHandle` | One more pool and handle kind; mesh destroy releases buffers by handle |

Lean: **Y**, because per-frame object data, camera uniforms and indirect draws will need buffers that aren't meshes anyway. You don't have to build it first: keep the port order (shader, texture, mesh), then add `BufferHandle` when the first UBO or SSBO is needed, and refactor `GLMeshCreate` to call it.

Notes for Y:
- **Hot path doesn't change.** A GL VAO captures the buffer bindings, so `GLMeshHot` still only needs `vao`. (Vulkan's hot record would carry the resolved `VkBuffer`; see the earlier Vulkan comparison.)
- **Draw-time handle resolution costs lookups.** Don't store `BufferHandle` in the mesh hot record and resolve it per draw. Resolve once at creation and cache the raw name or pointer; it stays valid as long as the mesh owns the buffer.
- **`CreateBuffer` needs data.** `BufferDesc` has no initial contents:

```cpp
BufferHandle CreateBuffer(const BufferDesc&, std::span<const std::byte> initialData, std::string* errorLog = nullptr);
```

```cpp
struct GLBufferHot  { Eng::U32 id; Eng::U32 size; Eng::U8 usage; Eng::U8 memory; Eng::U16 pad; };   // 12 B
struct BufferInfo   { BufferDesc desc; std::string debugName; void* mapped{nullptr}; };           // cold; owns its name
```

### GL mapping for `MemoryType` (starting point; verify against the spec)

GL buffers are untyped: `usage` matters mostly for Vulkan and for validation, while `MemoryType` picks the storage flags.

| `MemoryType` | `glNamedBufferStorage` flags | Notes |
|---|---|---|
| `DeviceLocal` | `0`, plus `GL_DYNAMIC_STORAGE_BIT` if `CopyDst` | Immutable contents; updates go through `glNamedBufferSubData` or a copy |
| `Upload` | `GL_MAP_WRITE_BIT \| GL_MAP_PERSISTENT_BIT \| GL_MAP_COHERENT_BIT` | Map once with `glMapNamedBufferRange` and the same bits, then keep the pointer in `BufferInfo::mapped`. You must stop the CPU overwriting data the GPU is still reading, so use per-frame regions sized by `framesInFlight` and a fence per region |
| `Readback` | `GL_MAP_READ_BIT \| GL_MAP_PERSISTENT_BIT \| GL_MAP_COHERENT_BIT` | Same persistent mapping, read side; wait on a fence before reading |

Add `maxUniformBlockSize` and `maxStorageBlockSize` to `DeviceCaps` (query `GL_MAX_UNIFORM_BLOCK_SIZE` and `GL_MAX_SHADER_STORAGE_BLOCK_SIZE`) and validate `Constant` and `ShaderRead`/`ShaderWrite` buffer sizes against them.

---

## 4. Shaders: what is a `ShaderHandle`?

`ShaderDesc` holds one stage's source. But GL draws with a **program** (stages linked together), and Vulkan draws with a **pipeline** built from stage modules plus state. `DrawItem` has one `shader` field, so it needs to be one of those.

| Option | How | Pros | Cons |
|---|---|---|---|
| **1. `ShaderHandle` is a program; its desc lists all stages** | `ShaderDesc { StageSource stages[3]; }` or a span of stage sources | One handle per drawable shader; matches how shader files are authored (vertex plus fragment together); stage objects are internal | Changes your `ShaderDesc`; stage binaries can't be shared across programs |
| **2. Two kinds: `ShaderHandle` (stage) and `ProgramHandle`** | Keep `ShaderDesc` as is; add `ProgramDesc { ShaderHandle vertex, fragment, compute; }` | Mirrors Vulkan modules vs pipelines; stages can be shared | Two pools and two lifetimes; in GL you can delete stages right after linking, so the stage pool would hold objects that are already gone |
| **3. Keep `ShaderDesc` per stage, but `CreateProgram` takes sources directly** | `ProgramDesc { ShaderDesc stages[3]; }` → `ProgramHandle` | Reuses your existing desc type; one pool of programs; stage objects stay internal | Two descriptor layers (stage desc inside program desc) |

Lean: **3**. It keeps your stage descriptor, gives `DrawItem` one handle, and leaves room for Vulkan (where the "program" becomes a set of modules and the pipeline cache keys off it plus the mesh's layout). I haven't seen how your `GLShader::Create` links stages today. If it already links a vertex and fragment pair internally, tell me, and I'll adjust to what it does.

Also add `entryPoint` (default `"main"`) to the stage desc and a `debugName`. Format support is a backend question: GL accepts `GLSLSource` everywhere but `SPIRV` only with GL 4.6 or `ARB_gl_spirv`, so put `supportsSpirv` in `DeviceCaps` and validate against it.

---

## 5. Textures

**Usage as flags.** Your enum values are `0,1,2,3`, so `DepthStencil` equals `ShaderResource | RenderTarget`, and "render here, then sample it" can't be expressed. Make it a bitmask like `BufferUsage`:

```cpp
enum class TextureUsage : Eng::U8 {
  None = 0, ShaderResource = 1u << 0, RenderTarget = 1u << 1, DepthStencil = 1u << 2,
  Storage = 1u << 3, CopySrc = 1u << 4, CopyDst = 1u << 5,
};
```

**`TextureDesc` additions:** `TextureDimension dimension` (`Tex2D`, `Cube`, `Tex3D`, `Tex2DArray`), `arrayLayers` (today `depth` has to mean both volume depth and array size), `sampleCount` (MSAA), `debugName`. Decide what `mipLevels = 0` means (the convention "0 = full chain" is common) and validate `mipLevels <= floor(log2(max(width,height,depth))) + 1`.

**`TextureSource` duplicates the desc.** `width`, `height`, `depth` and `format` are in both. If they disagree (desc says 1024², source says 512²), which wins? Either remove them from the source or make validation reject mismatches. Also add:
- `dataSize` so validation can check `dataSize >= rowPitch * height * depth` (right now a short buffer is a read past the end);
- which mip level and array layer the data fills (or a convention: level 0 only, with the device calling `glGenerateTextureMipmap`);
- a documented meaning for `rowPitch == 0` (tightly packed is the usual one).

**Underlying types.** `TextureFormat : Eng::U32` costs 4 bytes where the hot record wants 1. Make the underlying type `Eng::U8` for `TextureFormat`, `TextureUsage` and `MemoryType` so storing them in a hot record is a plain member, not a cast.

**Samplers** (filtering, wrap) aren't in this header. In GL they are either texture parameters or separate sampler objects, and in Vulkan they are always separate objects. Expect a `SamplerDesc` and `SamplerHandle` later; no need to design it now.

---

## 6. Housekeeping

- **Namespace.** `VertexAttribute` is `Eng::VertexAttribute`, but `ShaderDesc`, `TextureDesc`, `MeshDesc` and `BufferDesc` are global. Put the descriptors in `Eng` so they match the handles and the device.
- **Includes.** Add `<cstddef>` (for `std::byte`) and `<cstdint>`. `uint8_t` and `uint64_t` are used unqualified; switch to `Eng::U8`/`Eng::U64` (or `std::uint8_t`/`std::uint64_t`) like the rest of the header.
- **Flag operators.** `BufferUsage` declares bit values but has no `operator|`, `operator&` or `HasFlag`, so `Vertex | CopyDst` doesn't compile. One shared helper covers `BufferUsage` and the new `TextureUsage`:

```cpp
// Core/EnumFlags.h
template <class E> struct EnableEnumFlags : std::false_type {};      // specialise to true_type per enum
template <class E> requires EnableEnumFlags<E>::value constexpr E    operator|(E a, E b);
template <class E> requires EnableEnumFlags<E>::value constexpr E    operator&(E a, E b);
template <class E> requires EnableEnumFlags<E>::value constexpr bool HasFlag(E value, E flag);
```

- **`debugName`.** `BufferDesc::debugName` is a `const char*` that the caller owns. Copy it into the cold record's `std::string` at creation; never store the pointer. Give every descriptor the same field (`std::string_view` is a good input type).
- **One header per kind.** Splitting into `Desc/ShaderDesc.h`, `TextureDesc.h`, `MeshDesc.h`, `BufferDesc.h` plus `EnumFlags.h` keeps recompiles small. (If you'd like, paste the folder tree and I'll write the exact move list.)

---

## 7. What each `Validate*Desc` should check

(Called by the non-virtual public `Create*` wrappers, with `DeviceCaps` passed in.)

| Descriptor | Checks |
|---|---|
| **Mesh** | `vertices` non-empty; `stride > 0` and `vertices.size() % stride == 0`; `attributes` non-empty; per attribute: `offset + componentCount * 4 <= stride`, slot unique and `< maxVertexAttribs`; indices (if any) a multiple of 3 for triangles; (debug builds) every index `< vertexCount` |
| **Texture** | `width`, `height` `> 0`, `depth >= 1`; dimensions `<= maxTextureSize`; `mipLevels` in range; format valid for the usage (depth formats only with `DepthStencil`); if a source is given: data non-null, dimensions and format match the desc, `rowPitch >= width * bytesPerPixel` (or 0), `dataSize` large enough |
| **Shader/Program** | Source non-empty; `stage != None`; format supported by the device (`SPIRV` needs the cap); every stage a program needs is present |
| **Buffer** | `size > 0`; `usage != None`; `initialData.size() <= size`; `size % structStride == 0` when `structStride > 0`; `Constant` buffers within the uniform-block limit, storage buffers within the storage limit; `Upload`/`Readback` don't combine with usages the backend can't support |

---

## 8. Revised prototypes

```cpp
// Core/Desc/MeshDesc.h
namespace Eng {
enum class Topology  : U8 { Triangles, TriangleStrip, Lines, Points };
struct MeshDesc {
  std::span<const std::byte>            vertices;      // all spans: valid during CreateMesh only
  std::span<const U32>                  indices;
  std::span<const VertexAttribute>      attributes;
  U32                                   stride{0};
  Topology                              topology{Topology::Triangles};
  std::string_view                      debugName;
};

// Core/Desc/BufferDesc.h  (add to your existing struct)
//   std::string_view debugName;     // replaces const char*
// IRenderDevice
//   BufferHandle CreateBuffer(const BufferDesc&, std::span<const std::byte> initialData, std::string* errorLog = nullptr);

// Core/Desc/ShaderDesc.h  (option 3 from section 4)
struct ShaderStageDesc { std::span<const std::byte> source; ShaderFormat format; ShaderStage stage;
                         std::string_view entryPoint{"main"}; };
struct ProgramDesc     { std::span<const ShaderStageDesc> stages; std::string_view debugName; };
// IRenderDevice
//   ProgramHandle CreateProgram(const ProgramDesc&, std::string* errorLog = nullptr);
}  // namespace Eng
```

`DrawItem::shader` becomes `ProgramHandle program`.

---

## 9. Suggested order

1. Move the descriptors into `Eng`, fix the includes, add `EnumFlags.h`, make `TextureUsage` a flag set, switch enum underlying types to `U8`.
2. Add `MeshInfo` and change `GetDesc(MeshHandle)` to `GetInfo(MeshHandle)` in the interface sketches. Add `Topology` and `debugName` to `MeshDesc`.
3. Decide the shader question (section 4) before writing `GLShaderOps`.
4. Fix `TextureSource` (drop duplicates, add `dataSize`) and write `ValidateTextureDesc`.
5. Port shader/program, texture and mesh as planned.
6. Add `BufferHandle` when you first need a UBO, SSBO or indirect buffer, then rebuild `GLMeshCreate` on top of it (section 3, option Y).

---

## 10. Corrections to earlier guides

- I wrote that `MeshDesc` has no index data and that Phase 2 would add `indices`. **It already has `indices`** (`span<const U32>`); only the index *type* and the code that uses them are missing. Phase 2 of `glmesh-restructure.md` is smaller than I described.
- The cold-record sketches in `glmesh-port.md`, `glmesh-restructure.md` and `render-device-abstraction.md` store a `MeshDesc`/`TextureDesc`/`ShaderDesc desc` and expose `GetDesc(...)`. For meshes this must become `MeshInfo`/`GetInfo`. `TextureDesc` has no spans, so storing it is fine, but give it the `std::string debugName` alongside.
- The shader sketches assumed `ShaderHandle` is a program; section 4 shows why that needs an explicit decision first.

---

## 11. References

Titles and authors are from memory; search for them rather than trusting my wording.

- **OpenGL wiki: "Buffer Object"** and `glBufferStorage` reference: storage flags, persistent mapping, coherent vs explicit flush.
- **Khronos Vulkan spec**, `VkBufferUsageFlagBits` and `VkImageUsageFlagBits`: the flag sets your usage enums mirror; also how Vulkan memory types map to your `MemoryType`.
- **D3D12 `D3D12_HEAP_TYPE`** (DEFAULT / UPLOAD / READBACK): where the `MemoryType` naming comes from.
- **Vulkan Memory Allocator docs** (GPUOpen): `VMA_MEMORY_USAGE_*` / allocation flags, for the Upload/Readback semantics.
- **bgfx** and **sokol_gfx.h**: compare their buffer/image descriptors and how creation takes initial data.
- Companion guides: `render-device-abstraction.md`, `glmesh-port.md`, `glmesh-restructure.md`, `resource-storage-and-cache-locality.md`.
