# Pipelines and Bind Groups: Reviewing Your Handle Draft and Building the Next Stage

Part 1 reviews the `Handle` code you pasted and shows a corrected version. Part 2 takes the **list of handle kinds** you wrote (buffer, texture, shader, pipeline, bind group layout, bind group) and designs the stage that follows from it, since that list changes the shape of the device API.

Code is prototype-only and uses brace initialization. `=` stays where C++ requires it: `using` aliases, default arguments, `= default`/`= delete`, and enumerator values.

If any term here is new, `cpp-structure-and-design-primer.md` has a glossary and a "how to use these guides" path.

---

## Contents

1. Your `Handle` draft: what's wrong and the corrected type
2. What your handle list implies
3. The kinds, defined
4. Descriptors (prototypes)
5. What a draw call looks like
6. Mapping to OpenGL
7. Decisions with pros and cons
8. A staged plan (don't build it all at once)
9. Reconciliation with the earlier guides
10. Pitfalls
11. References

---

## 1. Your `Handle` draft: what's wrong and the corrected type

### 1.1 Line by line

```cpp
constexpr Eng::U32 Gen = 0 >> 16;     // (1)

template <typename Tag>
struct Handle {
  Eng::U32 = Mask;                    // (2)
  bool IsValid() const { return generation != 0; }          // (3)
  bool operator==(const Handle&) const = default;           // (4)
};
```

| # | Problem | Why it matters |
|---|---|---|
| 1 | `0 >> 16` is shifting the number zero, so `Gen` is `0`. This **compiles** and silently means nothing. You probably wanted the shift amount `16` | The compiler can't catch a logic error. Only a test (`Make(5, 3).Generation() == 3`) catches it |
| 2 | `Eng::U32 = Mask;` isn't valid C++: a data member needs a name (`Eng::U32 bits{0};`), and `Mask` isn't defined anywhere | This is a syntax error. The compiler reports it, and the errors after it are often fallout |
| 3 | `IsValid()` uses `generation`, but the struct has no member of that name | A name error. With packing, the generation is *extracted* from the stored bits instead |
| 4 | `operator==(const Handle&) const = default;` | This one is **correct** (C++20 defaulted comparison). Keep it |

Also:
- `Gen` and `Mask` sit at namespace scope with short names, shared by every handle type. Make them members of `Handle`, so they can't collide with anything.
- There's no way to read the index or generation, or to build a handle. Add `Index()`, `Generation()` and `Make()`.
- Naming: `TexHandle` uses `Tex` while its tag is `TextureTag`. Pick one spelling (I use `TextureHandle`).

### 1.2 Corrected type

Your choice of one packed 32-bit value (16-bit generation in the high half) is the layout I'd called option B in the earlier guides, so I've kept it.

```cpp
namespace Eng {

template <typename Tag>
struct Handle {
  static constexpr Eng::U32 kIndexBits{16};
  static constexpr Eng::U32 kIndexMask{(Eng::U32{1} << kIndexBits) - 1};    // 0x0000FFFF
  static constexpr Eng::U32 kGenerationMask{0xFFFFu};

  Eng::U32 bits{0};            // high 16 bits: generation; low 16 bits: index; all zero means "invalid"

  [[nodiscard]] static constexpr Handle Make(Eng::U32 index, Eng::U32 generation) {
    // Add an assert here: index <= kIndexMask
    return Handle{((generation & kGenerationMask) << kIndexBits) | (index & kIndexMask)};
  }
  [[nodiscard]] constexpr Eng::U32 Index() const { return bits & kIndexMask; }
  [[nodiscard]] constexpr Eng::U32 Generation() const { return bits >> kIndexBits; }
  [[nodiscard]] constexpr bool     IsValid() const { return Generation() != 0; }

  friend constexpr bool operator==(Handle, Handle) = default;
};

static_assert(sizeof(Handle<struct ProbeTag>) == 4);
static_assert(std::is_trivially_copyable_v<Handle<struct ProbeTag>>);

using BufferHandle          = Handle<struct BufferTag>;
using TextureHandle         = Handle<struct TextureTag>;
using SamplerHandle         = Handle<struct SamplerTag>;
using ShaderHandle          = Handle<struct ShaderTag>;
using PipelineHandle        = Handle<struct PipelineTag>;
using BindGroupLayoutHandle = Handle<struct BindGroupLayoutTag>;
using BindGroupHandle       = Handle<struct BindGroupTag>;

}  // namespace Eng
```

Things to notice (and learn):
- `static constexpr` members are constants that belong to the type, not each object, so `sizeof(Handle)` is still 4.
- `Make` masks both inputs, so a generation above 65,535 or an index above 65,535 can't leak into the other half. An out-of-range index is a bug, hence the assert.
- All-zero is invalid, so a default-constructed handle (`BufferHandle{}`) is never accidentally valid.
- `Handle{value}` works because `Handle` is an aggregate (no constructors) and `bits` is its only data member.
- I added `SamplerHandle`; section 3 explains why.

### 1.3 Packed value vs two fields

| | Packed `uint32` (yours) | Two `uint16` fields |
|---|---|---|
| Size | 4 bytes | 4 bytes |
| Compare, hash, sort key | One 32-bit value: trivial | Need to combine two fields |
| Reading index/generation | A shift or mask | Direct field access |
| Readability | Needs accessors | Clearer in a debugger |

Packed is a good choice for hashing handles and packing them into sort keys. Add a debugger visualizer (or a `ToString`) so a handle displays as `index:generation`.

### 1.4 Tests to write (your code, your tests)

- A default handle is invalid.
- `Make(5, 3)` gives `Index() == 5` and `Generation() == 3`.
- `Make(5, 0)` is invalid (generation 0), even though the index is non-zero.
- Equality: same index and generation are equal; different generation is not.
- Compile-time: `static_assert(!std::is_convertible_v<BufferHandle, TextureHandle>);` proves the tags keep types apart.
- Index 65,535 and generation 65,535 round-trip without touching each other.

---

## 2. What your handle list implies

You listed **buffers, textures, shaders, pipelines, bind group layouts and bind groups**, and no mesh and no program. That is almost exactly WebGPU's vocabulary (and similar in spirit to Vulkan's descriptor sets and SDL's GPU API, though SDL binds resources with calls rather than bind group objects), not the older "mesh plus program" model my earlier guides used. I'm treating that as intentional, so here is what it changes:

| Earlier guides (mesh/program route) | Your list (pipeline route) |
|---|---|
| `MeshHandle` owns a VAO plus VBO and EBO | There is **no mesh in the device**. A mesh is an engine-level struct holding `BufferHandle`s |
| `ProgramHandle` is a linked program | `ShaderHandle` is one **stage**; `PipelineHandle` is shaders + vertex layout + render state (in GL: the linked program plus a VAO plus a state struct) |
| Vertex layout lives in the mesh's VAO | Vertex layout lives in the **pipeline**; vertex buffers are bound at draw time |
| `DrawItem{mesh, program, texture}` | `DrawCall{pipeline, bindGroups, vertexBuffer, indexBuffer, counts}` |
| Resources reach shaders through ad-hoc uniforms | Resources reach shaders through **bind groups**, described by **layouts** |
| Render state (blend, depth, cull) is undecided (D5) | Render state is part of the pipeline (D5 settled) |

**Honest trade-off between the two routes:**

| | Mesh/program route | Your pipeline route |
|---|---|---|
| Concepts to learn before a triangle | Fewer | More (pipeline, layouts) |
| Fits OpenGL | Naturally | Needs emulation in places (bind groups, pipeline objects) |
| Fits Vulkan / WebGPU / SDL GPU | Needs rework later | Direct |
| Teaches modern graphics design | Some | A lot |
| Risk | Rework at the Vulkan stage | Over-building before anything draws |

My advice: **take your route, but stage it** (section 8). Stages A to C need only buffers, shaders and pipelines, so the first triangle isn't blocked by bind groups. The part to be careful with is bind group layouts and bind groups: they are the largest chunk of design and you don't need them until you have uniform buffers *and* textures working.

---

## 3. The kinds, defined

| Kind | What it is | Created from | GL implementation | Hot record (GL, target) |
|---|---|---|---|---|
| `BufferHandle` | A block of GPU memory (vertex, index, uniform, storage) | `BufferDesc` plus initial data | `glCreateBuffers` + `glNamedBufferStorage` | `{name, size, usage, memory}`, 12 B |
| `TextureHandle` | An image with format, size, mips | `TextureDesc` plus `TextureSource` | `glCreateTextures` + storage + upload | `{name, width, height, format, mips}`, 12 B |
| `SamplerHandle` | Filtering and wrap settings, separate from the texture | `SamplerDesc` | `glCreateSamplers` + `glSamplerParameter*` | `{name}`, 4 B |
| `ShaderHandle` | One compiled stage (vertex, fragment, compute) | `ShaderDesc` (your existing one) | `glCreateShader` + compile | `{name, stage}`, 8 B |
| `PipelineHandle` | Everything needed to draw: shaders, vertex layout, topology, render state, target formats, bind group layouts | `PipelineDesc` | `glCreateProgram` + link; a VAO holding the vertex formats; a copy of the render state | `{program, vao, topology, state}`, ~32 B |
| `BindGroupLayoutHandle` | The *shape* of a set of resources: which binding slot holds which kind | `BindGroupLayoutDesc` | **No GL object**; CPU-side data used to validate | none (cold only) |
| `BindGroupHandle` | A set of actual resources matching a layout | `BindGroupDesc` | A resolved list of `(kind, binding point, GL name, offset, size)` kept in a shared array | `{firstBinding, count, layoutIndex}`, 8 B |

Why `SamplerHandle`: in WebGPU and Vulkan a texture and its sampler are separate objects, so your six kinds almost certainly need a seventh. In GL you bind a sampler object to a texture unit alongside the texture.

**Mesh becomes an engine-level value, not a device object.** Something like:

```cpp
struct Mesh {                       // lives in the asset/renderer layer
  BufferHandle  vertexBuffer{};
  BufferHandle  indexBuffer{};
  std::uint32_t vertexCount{0};
  std::uint32_t indexCount{0};
  IndexType     indexType{IndexType::None};
  // bounds, a vertex layout id, a debug name...
};
```

A helper such as `Mesh UploadMesh(IRenderDevice&, const MeshData&)` creates two buffers and fills it in. The device never needs the word "mesh".

---

## 4. Descriptors (prototypes)

These sit next to your existing `BufferDesc`, `TextureDesc` and `ShaderDesc`. Spans and views are valid only during the `Create` call, as before.

```cpp
// --- Vertex input -----------------------------------------------------------
enum class VertexStepMode : std::uint8_t { Vertex, Instance };

struct VertexAttributeDesc {
  std::uint32_t location{0};             // matches `layout(location = N)` in the shader
  VertexFormat  format{VertexFormat::Float3};
  std::uint32_t offset{0};               // bytes from the start of one vertex
};
struct VertexBufferLayoutDesc {
  std::uint32_t                           stride{0};
  VertexStepMode                          stepMode{VertexStepMode::Vertex};
  std::span<const VertexAttributeDesc>    attributes;
};

// --- Render state (small, comparable, ideally <= 16 bytes) ---------------------
enum class CullMode : std::uint8_t { None, Front, Back };
enum class FrontFace : std::uint8_t { CounterClockwise, Clockwise };
enum class CompareFunc : std::uint8_t { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };
enum class BlendFactor : std::uint8_t { Zero, One, SrcAlpha, OneMinusSrcAlpha /* ... */ };
enum class BlendOp : std::uint8_t { Add, Subtract, ReverseSubtract, Min, Max };

struct RasterState  { CullMode cull{CullMode::Back}; FrontFace frontFace{FrontFace::CounterClockwise};
                      bool operator==(const RasterState&) const = default; };
struct DepthState   { bool testEnable{true}; bool writeEnable{true}; CompareFunc compare{CompareFunc::Less};
                      bool operator==(const DepthState&) const = default; };
struct BlendState   {
  bool        enable{false};
  BlendFactor srcColor{BlendFactor::One},  dstColor{BlendFactor::Zero};
  BlendOp     colorOp{BlendOp::Add};
  BlendFactor srcAlpha{BlendFactor::One},  dstAlpha{BlendFactor::Zero};
  BlendOp     alphaOp{BlendOp::Add};
  std::uint8_t writeMask{0xF};
  bool operator==(const BlendState&) const = default;
};
struct RenderState  { RasterState raster{}; DepthState depth{}; BlendState blend{};
                      bool operator==(const RenderState&) const = default; };   // works because every member type has ==

// --- Pipeline ------------------------------------------------------------------
struct PipelineDesc {
  ShaderHandle                              vertexShader{};
  ShaderHandle                              fragmentShader{};
  std::span<const VertexBufferLayoutDesc>   vertexBuffers;
  Topology                                  topology{Topology::Triangles};
  RenderState                               state{};
  std::span<const BindGroupLayoutHandle>    bindGroupLayouts;       // one per group index
  TextureFormat                             colorFormat{TextureFormat::RGBA8};
  TextureFormat                             depthFormat{TextureFormat::Depth24Stencil8};   // WebGPU-style; GL ignores, Vulkan needs it
  std::string_view                          debugName;
};

// --- Bind groups ---------------------------------------------------------------
enum class BindingType : std::uint8_t { UniformBuffer, StorageBuffer, CombinedTextureSampler };

struct BindGroupLayoutEntry {
  std::uint32_t binding{0};
  BindingType   type{BindingType::UniformBuffer};
  bool          dynamicOffset{false};     // buffer offset supplied at draw time
  // ShaderStageFlags visibility{...};   // add once ShaderStage becomes a flag set
};
struct BindGroupLayoutDesc { std::span<const BindGroupLayoutEntry> entries; std::string_view debugName; };

struct BindGroupEntry {
  std::uint32_t  binding{0};
  BufferHandle   buffer{};              // for buffer bindings
  std::uint32_t  offset{0};
  std::uint32_t  size{0};
  TextureHandle  texture{};             // for CombinedTextureSampler
  SamplerHandle  sampler{};
};
struct BindGroupDesc { BindGroupLayoutHandle layout{}; std::span<const BindGroupEntry> entries; std::string_view debugName; };
```

Notes:
- `CombinedTextureSampler` is a deliberate simplification: GLSL's `sampler2D` already combines a texture and sampler, and Vulkan supports the same pairing. Separate texture and sampler bindings can come later.
- The `RenderState` comparison operator is what makes cheap state caching possible (a defaulted `==` only works if every member type also has one, which is why each nested struct declares it): compare the new pipeline's state to the current one and only issue GL calls for what differs.
- `colorFormat` and `depthFormat` do nothing in GL, but Vulkan and WebGPU pipelines are tied to the formats of the targets they draw into. Recording them now avoids reworking `PipelineDesc` later.

Device interface additions (replaces `CreateMesh` and `CreateProgram`):

```cpp
[[nodiscard]] BufferHandle          CreateBuffer         (const BufferDesc&, std::span<const std::byte> initialData, std::string* errorLog = nullptr);
[[nodiscard]] TextureHandle         CreateTexture        (const TextureDesc&, const TextureSource*, std::string* errorLog = nullptr);
[[nodiscard]] SamplerHandle         CreateSampler        (const SamplerDesc&, std::string* errorLog = nullptr);
[[nodiscard]] ShaderHandle          CreateShader         (const ShaderDesc&, std::string* errorLog = nullptr);
[[nodiscard]] PipelineHandle        CreatePipeline       (const PipelineDesc&, std::string* errorLog = nullptr);
[[nodiscard]] BindGroupLayoutHandle CreateBindGroupLayout(const BindGroupLayoutDesc&, std::string* errorLog = nullptr);
[[nodiscard]] BindGroupHandle       CreateBindGroup      (const BindGroupDesc&, std::string* errorLog = nullptr);

void WriteBuffer(BufferHandle, std::uint64_t offset, std::span<const std::byte> data);   // per-frame uniform updates
void Destroy(BufferHandle);  /* ...and one overload per kind */
void Submit(std::span<const DrawCall> sortedCalls);
```

(Each `CreateX` is still the non-virtual validating wrapper over a protected `DoCreateX`, as in the design doc.)

---

## 5. What a draw call looks like

```cpp
inline constexpr std::uint32_t kMaxBindGroups{4};

struct DrawCall {
  PipelineHandle                                pipeline{};
  std::array<BindGroupHandle, kMaxBindGroups>   bindGroups{};
  std::array<std::uint32_t,   kMaxBindGroups>   dynamicOffsets{};     // one per group, simplest rule
  BufferHandle                                  vertexBuffer{};
  std::uint32_t                                 vertexOffset{0};
  BufferHandle                                  indexBuffer{};
  std::uint32_t                                 indexOffset{0};
  IndexType                                     indexType{IndexType::None};
  std::uint32_t                                 count{0};             // indices if indexed, else vertices
  std::uint32_t                                 firstIndex{0};
  std::int32_t                                  baseVertex{0};
  std::uint32_t                                 instanceCount{1};
};
```

**Conventional group layout** (from WebGPU practice; change it if you like, but fix one convention):

| Group | Contents | Changes |
|---|---|---|
| 0 | Camera, time, global lights | Once per frame |
| 1 | Material: textures and parameters | Per material |
| 2 | Object: transform | Per object (dynamic offset into one big buffer) |

Grouping by how often the data changes lets `Submit` rebind only the groups that differ from the previous call.

**A sorting tip for the bigger struct.** `DrawCall` is roughly 70 to 80 bytes. Don't sort those. Sort small `{key, index}` pairs (16 bytes) and then walk the calls through the sorted indices:

```cpp
struct SortEntry { std::uint64_t key{0}; std::uint32_t callIndex{0}; };
```

**Submit flow (GL):**

```
for each call, in sorted order:
    if pipeline changed:      glUseProgram, glBindVertexArray, apply render-state differences
    for each group g:         if bindGroup or dynamic offset changed → apply that group's bindings
    if vertex/index buffer changed: glVertexArrayVertexBuffer / glVertexArrayElementBuffer on the pipeline's VAO
    glDrawElementsInstancedBaseVertex (or glDrawArraysInstanced)
```

---

## 6. Mapping to OpenGL

**Pipeline creation** (do this at load time, not mid-frame):
1. Validate: both shaders live and of the right stage; layouts live; vertex attributes valid for `maxVertexAttribs`.
2. `glCreateProgram`, `glAttachShader` for each stage, `glLinkProgram`, check status and info log (reuse the steps from `glshader-to-program-port.md`).
3. `glCreateVertexArrays`; for each vertex buffer layout and attribute: `glVertexArrayAttribFormat` (or `...IFormat` for integers), `glVertexArrayAttribBinding(vao, location, bindingIndex)`, `glEnableVertexArrayAttrib`, and `glVertexArrayBindingDivisor` for instanced layouts. The vertex buffers themselves are **not** attached here; that happens per draw.
4. Store the `RenderState`, topology and layout handles in the pipeline records.

**Bind groups in GL.** GL has no native bind group object, so a bind group becomes a **list of bindings applied at draw time**:

| Entry type | GL call to apply it |
|---|---|
| Uniform buffer | `glBindBufferRange(GL_UNIFORM_BUFFER, point, name, offset, size)` |
| Storage buffer | `glBindBufferRange(GL_SHADER_STORAGE_BUFFER, point, name, offset, size)` |
| Texture + sampler | `glBindTextureUnit(unit, texture)` and `glBindSampler(unit, sampler)` |

With OpenGL 4.4 or `ARB_multi_bind` you can apply many at once with `glBindBuffersRange`, `glBindTextures` and `glBindSamplers`, which is the closest GL gets to "one call per group".

**Binding points and GLSL.** GL numbers binding points globally. Pick a flat rule, for example `point = group * 8 + binding`, and write it into the shaders with explicit `binding` qualifiers (GLSL 4.20 and later):

```glsl
layout(std140, binding = 0)  uniform Camera   { mat4 viewProjection; };   // group 0, binding 0
layout(std140, binding = 8)  uniform Material { vec4 tint; };             // group 1, binding 0
layout(binding = 9)          uniform sampler2D albedo;                    // group 1, binding 1
layout(std140, binding = 16) uniform Object   { mat4 model; };            // group 2, binding 0
```

Check the numbers against `GL_MAX_UNIFORM_BUFFER_BINDINGS` and `GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS` (add them to `DeviceCaps`) when you create a layout. Keep the convention in one header comment so shaders and C++ agree.

**Dynamic offsets and alignment.** A uniform buffer offset passed to `glBindBufferRange` must be a multiple of `GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT` (storage buffers have their own `GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT`). Query these into `DeviceCaps`, and round per-object slices up with `AlignUp`. This is one of the allocator guide's helpers earning its place.

**Layouts as validation.** A `BindGroupLayout` has no GL object, but it pays for itself: when a bind group is created, check that its entries match the layout (same bindings, right kinds, resources alive); when a pipeline is created, check its layout list against the shader's expectations (by hand now, by reflection later); when a draw is submitted (debug builds), check the bound groups' layouts match the pipeline's.

**Lifetime rule.** A bind group stores resolved GL names, so if a buffer is destroyed while a group still points at it, the group holds a dead name. Make the rule explicit: **destroy bind groups before the resources they reference.** In debug builds, a bind group keeps the handles in its cold record, and a validation pass checks each frame that they're still live.

---

## 7. Decisions with pros and cons

### P1: How many bind groups, and what goes in them?

| Option | Pros | Cons |
|---|---|---|
| One global set of bindings (no groups) | Easiest | Rebinds everything per draw; doesn't map to Vulkan/WebGPU |
| **Three groups: frame, material, object** | Matches how data changes; maps directly to the modern APIs; fewer rebinds | A convention to document and follow |
| Many fine-grained groups | Maximum flexibility | More objects, more binding calls, more to validate |

Lean: **three groups**, with `kMaxBindGroups` of 4 so you have a spare.

### P2: Where render state lives

| Option | Pros | Cons |
|---|---|---|
| **In the pipeline** (WebGPU, Vulkan) | One cheap comparison per pipeline change; Vulkan-ready | A new pipeline per state combination ("pipeline explosion"): cache them by key |
| Separate state objects | Fewer pipelines | Doesn't match modern APIs |
| In every draw call | Flexible | Bigger `DrawCall`, repeated work |

Lean: **in the pipeline**, plus a small pipeline cache keyed on (shaders, layout, state) in the asset layer.

### P3: Can a shader be destroyed once a pipeline exists?

In WebGPU and Vulkan the answer is yes, because the pipeline captured what it needed. In GL, after linking, the program no longer needs the stage objects. Adopt the same contract: **destroying a `ShaderHandle` after creating pipelines from it is allowed.** The shader is only needed during pipeline creation (and for re-creating pipelines on hot reload, if you keep it).

### P4: Hand-written layouts or shader reflection?

| Option | Pros | Cons |
|---|---|---|
| **Hand-written layouts, validated at creation** | Simple; teaches the model | You can make them disagree with the GLSL |
| Reflection (`glGetProgramInterfaceiv` and friends) | Layouts derived from the shader | More code; more GL queries; the layout is no longer a design input |

Lean: **hand-written now**, with a debug-only reflection check later to catch mismatches.

### P5: Where does the mesh live?

Decided above: **in the asset/renderer layer**, as an ordinary struct that holds buffer handles.

---

## 8. A staged plan (don't build it all at once)

Each stage ends with something that runs. Stop at a stage if the next feels like too much; the earlier ones are useful on their own.

| Stage | Build | Done when | You practise |
|---|---|---|---|
| **A** | Fix `Handle` (section 1), `ResourcePool`, tests | All tests pass, including the compile-time ones | Templates, `constexpr`, tests |
| **B** | `BufferHandle` (`CreateBuffer`, `WriteBuffer`, destroy), `ShaderHandle`, `PipelineHandle` with a *default* `RenderState`; a fixed convention: camera uniforms at binding 0 | A triangle draws from two buffers through a pipeline | Pools in practice, GL program/VAO setup |
| **C** | Real `RenderState` in the pipeline, state cache in `Submit`, sort by pipeline | Alpha-blended and depth-tested objects draw correctly; bind counts drop | State caching, comparing structs |
| **D** | `TextureHandle`, `SamplerHandle`; bind the texture through one fixed texture unit | A textured quad | Textures, samplers, upload |
| **E** | `BindGroupLayout` and `BindGroup`; move camera/material/object data into groups 0, 1 and 2 | The same scene, driven by groups, with dynamic offsets for objects | Validation, resolved binding lists, alignment |
| **F** | `ResourceCache` for pipelines and bind groups; debug validation of group lifetimes | Duplicate pipelines are shared; a dangling group is reported | Caching, invariants |

If this feels like a lot: stages A to C are the heart of it. D and E are where the extra concepts arrive; leave E until buffers and textures are both working.

---

## 9. Reconciliation with the earlier guides

| Topic | Earlier | Now |
|---|---|---|
| Handle layout | Two `uint16` fields (lean) | Packed `uint32`, as you drafted (section 1.2) |
| Mesh | `MeshHandle`, `GLMeshHot`, VAO owned by the mesh | No mesh in the device; `Mesh` struct holds `BufferHandle`s; **the VAO belongs to the pipeline**. `glmesh-port.md` and `glmesh-restructure.md` still apply for mesh *data* validation and the vertex-attribute translation (`ToGL(VertexFormat)`), which move to pipeline creation |
| Shader | `ProgramHandle` (stages internal) | `ShaderHandle` (stage) + `PipelineHandle`; `glshader-to-program-port.md`'s compile and link steps now run in `CreatePipeline` |
| Draw item | `DrawItem{mesh, program, texture, objectIndex}` | `DrawCall` (section 5) |
| D3 (per-object data), D4 (materials), D5 (pipelines) | Open | D5 settled; D3 answered by bind group 2 with dynamic offsets; D4 becomes "a material is a bind group plus a pipeline" |
| Per-frame data | Plain uniforms (milestone 5) or a UBO (milestone 8) | Camera in a UBO bound as group 0 |
| Build order | Milestones 0 to 10 in the design doc | Milestones 0 to 3 are unchanged (pools, validators, device shell, errors). Milestones 4 onward follow stages A to F above |

The pool, contract, validation, deferred-deletion, state-cache and testing ideas in `rendering-resource-system-design.md` all carry over unchanged.

---

## 10. Pitfalls

| Pitfall | Symptom | Fix |
|---|---|---|
| Bind group outlives a buffer it references | Garbage reads, or GL errors | Destroy groups first; debug validation each frame |
| Uniform offset not aligned | `GL_INVALID_VALUE` from `glBindBufferRange` | Round up with `AlignUp(offset, caps.uniformBufferAlignment)` |
| GLSL binding numbers disagree with the convention | A group's data appears in the wrong slot | One documented convention; a debug reflection check |
| Vertex stride in the pipeline differs from the real buffer layout | Skewed or exploding vertices | A mesh upload helper that derives both from the same layout struct |
| Creating pipelines mid-frame | Frame hitches (compile and link cost) | Create at load; cache by key |
| One pipeline per tiny state difference | Hundreds of near-identical pipelines | Key the cache on the whole description; keep render state small |
| Forgetting that `SamplerHandle` needs a texture unit | Sampling returns black | Bind texture *and* sampler to the same unit |
| Treating a `Get` result as stable | Dangling pointer after a create | Handles, not pointers |

---

## 11. References

Titles and authors are from memory; search for them rather than trusting my wording.

- **WebGPU specification** (w3.org/TR/webgpu) and **WebGPU Fundamentals** (webgpufundamentals.org): the clearest descriptions of pipelines, bind group layouts and bind groups.
- **Learn Wgpu** (sotrh.github.io/learn-wgpu): the same ideas worked through in code.
- **SDL GPU API documentation** (the SDL3 wiki): a small explicit API; compare its pipeline and binding model to yours.
- **Vulkan Guide** (vkguide.dev) and **Vulkan Tutorial** (vulkan-tutorial.com): descriptor set layouts and descriptor sets, which bind groups mirror.
- **sokol_gfx.h**: `sg_pipeline` and `sg_bindings`, a minimal take on the same model.
- **Diligent Engine**: pipeline state objects and shader resource bindings.
- **OpenGL wiki**: Uniform Buffer Object, Texture, Sampler Object, Vertex Specification (separate attribute format), and the `ARB_multi_bind` extension.
- Companion guides: `rendering-resource-system-design.md`, `descriptors-review.md`, `glshader-to-program-port.md`, `cpp-structure-and-design-primer.md`.
