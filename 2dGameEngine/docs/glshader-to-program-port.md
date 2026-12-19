# Porting `GLShader` to Programs

Companion to `descriptors-review.md` (section 4 asked "what is a `ShaderHandle`?"), `render-device-abstraction.md` and `glmesh-restructure.md`. Your code answers that question, and it changes the plan for shaders more than it did for meshes. Prototypes and checklists only.

---

## 0. TL;DR

1. `GLShader` wraps a **compiled stage object** (`glCreateShader`, `glCompileShader`). Nothing in what you pasted **links** stages into a **program**, but GL draws with programs.
2. That makes `GLShader::Bind()` wrong as written: `glUseProgram(m_GlShaderID)` is passed a *shader* name. GL raises `GL_INVALID_OPERATION` and the program in use doesn't change. (If another file links programs, I haven't seen it.)
3. So the design is: stages are **transient** (compiled, linked, detached, deleted inside `GLProgramCreate`); the pooled resource is a **program**; `DrawItem` holds a `ProgramHandle`. That is option 3 from `descriptors-review.md`, and your existing stage descriptor survives as `ShaderStageDesc`.
4. `ShaderFactory` goes away. It picks the backend from `ShaderFormat`, but format and backend are different things (section 6).
5. Hot record: **4 bytes** (`GLuint program`). Everything else is cold.

---

## 1. What the current code does

```
ShaderFactory::Create(desc)      switch on desc.format → GLShader::Create
GLShader::Create(desc)           glCreateShader(stage) → glShaderSource → glCompileShader → check COMPILE_STATUS
                                 → new GLShader(id, stage)            (a stage object, not a program)
GLShader::Bind()                 glUseProgram(m_GlShaderID)           ← stage name given to a program call
GLShader::Release()              glDeleteShader(m_GlShaderID)
```

A stage object can't run on its own. A vertex and a fragment stage must be attached to a program and linked before anything can be drawn.

---

## 2. Where each piece goes

| Current | Destination | Notes |
|---|---|---|
| `ToGLStage()` | `GLFormat`: `GLenum ToGL(ShaderStage)` | Exhaustive `switch` with no `default`, so adding `ShaderStage::Geometry` makes the compiler warn here. Return 0 after the switch for invalid values |
| `GLShader::Create` compile section | `CompileStage(...)` inside `GLProgramOps.cpp` (internal) | Same calls; stages are no longer returned to the caller |
| *(missing)* | `GLProgramCreate`: attach, link, check, detach, delete stages | The new part (section 4) |
| `GLShader::Bind()` / `Unbind()` | State cache in `GLDevice::Submit`: `if (program != m_boundProgram) glUseProgram(program)` | `Unbind` removed |
| `GLShader::Release()` | `GLProgramDestroy(program)` (`glDeleteProgram`), run from the deferred-delete flush | Stage objects are gone long before this |
| `ShaderFactory::Create` | Deleted | The device's `CreateProgram` is the single entry point |
| `IShader`, `GLShader` | Deleted | Replaced by records in the pool |

---

## 3. Decision, now settled by your code

| Option from `descriptors-review.md` | Fit with your code |
|---|---|
| 1. `ShaderDesc` lists all stages | Would change your stage descriptor |
| 2. Pool both stages and programs | In GL stage objects can be deleted right after linking, so a stage pool would hold names that are already gone |
| **3. `ProgramDesc` takes stage descriptors; stages stay internal** | Your `ShaderDesc` becomes `ShaderStageDesc` and your compile code moves almost unchanged |

Lean: **3**, as before. Two renames follow: `CreateShader` becomes `CreateProgram`, `ShaderHandle` becomes `ProgramHandle`, and `DrawItem::shader` becomes `DrawItem::program`.

---

## 4. `GLProgramCreate`, step by step

Checklist for the function body:

1. **Validate the composition** (before any GL call), in Core:
   - at least one stage; no duplicate stage kinds;
   - allowed sets: `{Vertex, Fragment}` or `{Compute}` for now (relax later for depth-only vertex programs and geometry/tessellation);
   - Compute needs GL 4.3, so check `DeviceCaps` or the version;
   - every stage's `format` is supported (SPIR-V needs `caps.supportsSpirv`).
2. **Compile each stage into a local `GLuint`.**
   - GLSL source: `glCreateShader`, `glShaderSource` (you already pass the length, so the source needn't be NUL-terminated), `glCompileShader`, check `GL_COMPILE_STATUS`.
   - SPIR-V (GL 4.6 or `ARB_gl_spirv`): `glShaderBinary` with `GL_SHADER_BINARY_FORMAT_SPIR_V`, then `glSpecializeShader(shader, entryPoint, 0, nullptr, nullptr)`, then the same status check. This is where the descriptor's `entryPoint` is used.
   - On failure: put the stage name and info log in `errorLog`, delete everything created so far, return false.
3. **`glCreateProgram`**, then `glAttachShader` for each stage.
4. **Fixed attribute locations.** If the GLSL declares `layout(location = N) in ...`, nothing is needed here. If it doesn't, call `glBindAttribLocation` before linking.
5. **`glLinkProgram`**, check `GL_LINK_STATUS`; on failure read `glGetProgramInfoLog`, clean up, return false.
6. **Detach and delete every stage object** (`glDetachShader`, then `glDeleteShader`), on success *and* failure. After this only the program exists.
7. **Fill the records** only after success.

A small guard around the local names (or one cleanup block at the end) keeps the failure paths honest: every early return must delete whatever has been created so far.

---

## 5. Prototypes

```cpp
// Core/Desc/ShaderDesc.h  (see descriptors-review.md section 8)
namespace Eng {
struct ShaderStageDesc { std::span<const std::byte> source; ShaderFormat format; ShaderStage stage;
                         std::string_view entryPoint{"main"}; };
struct ProgramDesc     { std::span<const ShaderStageDesc> stages; std::string_view debugName; };

bool ValidateProgramDesc(const ProgramDesc&, const DeviceCaps&, std::string* errorLog);  // Core, no GL
}

// Backends/OpenGL/GLTypes.h
struct GLProgramHot { Eng::U32 program; };                                  // 4 B (slot = 8 B with generation)
struct ProgramInfo  { std::string debugName; std::uint8_t stageMask; bool isCompute; };   // cold; owns its data

// Backends/OpenGL/GLFormat.h
GLenum ToGL(ShaderStage stage);                                             // 0 for None

// Backends/OpenGL/Resources/GLProgramOps.h
bool GLProgramCreate(const ProgramDesc&, const DeviceCaps&, GLProgramHot&, ProgramInfo&, std::string* errorLog);
void GLProgramDestroy(Eng::U32 program);                                    // glDeleteProgram

// internal to GLProgramOps.cpp
static bool        CompileStage(const ShaderStageDesc&, const DeviceCaps&, GLuint& outShader, std::string* errorLog);
static std::string ReadShaderLog(GLuint shader);
static std::string ReadProgramLog(GLuint program);

// IRenderDevice  (replaces CreateShader)
//   [[nodiscard]] ProgramHandle CreateProgram(const ProgramDesc&, std::string* errorLog = nullptr);   // non-virtual wrapper
//   virtual void Destroy(ProgramHandle) = 0;
//   virtual const ProgramInfo* GetInfo(ProgramHandle) const = 0;
```

The pending-delete entry for a program needs only `ids[0]`.

---

## 6. Where `ShaderFactory` was going wrong

It switches on `desc.format`: GLSL source means the GL backend, "SPIRV" means Vulkan. Format and backend are different axes:

| Format | GL | Vulkan |
|---|---|---|
| GLSL source | Yes, directly | No: it must be compiled to SPIR-V first (glslang or shaderc) |
| SPIR-V | Yes, on GL 4.6 or with `ARB_gl_spirv` | Yes |

So the format can't pick the backend, and `SPIRV` doesn't imply Vulkan. The device chosen at startup determines the backend. The format is checked by the backend's validation against its capabilities. That is one dispatcher (`CreateRenderDevice`) instead of three (the factory, the resource manager and the vtable).

If you later want one shader source to serve both backends, the usual route is: author GLSL, compile it to SPIR-V offline, and load SPIR-V in both. That is an asset-pipeline step and doesn't need any device code.

---

## 7. Error handling

- **Info log trailing NUL.** `std::string log(n, '\0')` is sized from `GL_INFO_LOG_LENGTH`, which counts the terminating NUL, so your message ends with an embedded `'\0'`. Pass `&written` as the third argument of `glGetShaderInfoLog` and call `log.resize(written)`. If `written` is 0, the log is empty.
- **Silent failures.** Three early returns (`format != GLSLSource`, unknown stage, `glCreateShader == 0`) return `nullopt` without setting `errorLog`, so the caller sees "failed" and no reason. Each failure path in the new version writes a message. Include which stage failed (`"vertex stage: ..."`) because a program has several.
- **Validation vs GL failures.** The composition and format checks happen in `ValidateProgramDesc` before any GL call. Only real GL failures (compile, link) reach the info logs.
- **Debug callback.** With the callback installed (previous answer), the driver's own messages appear alongside, which helps when the info log is terse.

---

## 8. Binding, uniforms and mesh compatibility

- **Binding.** `Bind()` and `Unbind()` become the cache in `Submit`. `glUseProgram(0)` between draws is wasted work.
- **Uniforms.** Your pasted code doesn't show how uniforms are set. You have two choices; decide before writing materials:

| Approach | Pros | Cons |
|---|---|---|
| `glProgramUniform*` by name, with a location cache per program | Quick to start; DSA (no bind needed) | Name lookups at load time, a cache to keep, per-draw calls |
| **UBOs and SSBOs** with `layout(std140, binding = N)` and engine-chosen binding points | No runtime name lookup; one buffer bind covers many values; this is the model Vulkan uses | Needs the `BufferHandle` pool from `descriptors-review.md` section 3 |

  This is where the `objectIndex` field in `DrawItem` points: per-object data goes in one per-frame buffer indexed in the shader.
- **Mesh and program compatibility.** Your mesh attributes carry a `slot`, and the program's vertex inputs are `layout(location = N)`. A mismatch draws garbage with no error. A debug-build check can reflect the program inputs (`glGetProgramInterfaceiv` with `GL_PROGRAM_INPUT`, then `glGetProgramResourceiv`) and compare them to the mesh's slots. This is also what Vulkan's mesh-to-pipeline layout coupling (previous answer) turns into.

---

## 9. Later: hot reload

Because users hold a `ProgramHandle`, reloading a shader is: compile and link a new program from the new source; if that succeeds, swap the new name into the hot record and push the **old** program onto the deferred-delete queue; if it fails, keep the old program and log the message. Every material using the handle picks up the change next frame, and a typo in a shader doesn't take the app down. Don't build it yet, but the `Create` function should leave the hot record untouched on failure, which the step list above already guarantees.

---

## 10. Step-by-step

1. Rename in the descriptors: `ShaderDesc` to `ShaderStageDesc` (add `entryPoint`), add `ProgramDesc`.
2. Write `ValidateProgramDesc` with table tests (no GL needed): empty, duplicate stage, compute mixed with vertex, SPIR-V without the capability.
3. Add `ToGL(ShaderStage)` to `GLFormat`; delete the old anonymous-namespace function after.
4. Write `CompileStage` by moving your existing compile section, plus the log fix and an error message per failure.
5. Write `GLProgramCreate` (section 4) and `GLProgramDestroy`.
6. Wire `GLDevice::CreateProgram` / `Destroy(ProgramHandle)` and the `glUseProgram` cache in `Submit`.
7. Test with a minimal vertex and fragment pair that draws your triangle through the existing mesh path.
8. Move callers to `ProgramHandle`; delete `GLShader`, `IShader`, `ShaderFactory` and the shader branch of `ResourceManger`.

---

## 11. Tests that become possible

- **No GL:** all of `ValidateProgramDesc`.
- **With a context:**
  - a good vertex and fragment pair returns a valid handle and `glIsProgram(program)` is true;
  - a syntax error returns an invalid handle, and the `errorLog` mentions the stage and has no trailing `'\0'`;
  - a stage whose outputs don't match the next stage's inputs fails to link, with a link-log message;
  - after `Destroy` plus enough `BeginFrame`s, `glIsProgram` returns false;
  - creating the same program 1,000 times leaves no leaked stage objects (check `glIsShader` on the saved names in a debug build).

---

## 12. What improves in the current code

1. **`Bind()` passes a shader object to `glUseProgram`.** `GL_INVALID_OPERATION`, and the class can't draw.
2. **No linking step** in the code shown.
3. **Info log contains a trailing NUL.**
4. **Three silent failure paths** with no message in `errorLog`.
5. **`default:` in `ToGLStage`** hides new enum values from `-Wswitch`; the other helpers in your mesh file already use the exhaustive style.
6. **`ShaderFactory` selects the backend by format.**
7. Cosmetic: `static` is redundant inside an anonymous namespace.

---

## 13. Corrections to earlier guides

- `render-device-abstraction.md` and `glmesh-port.md` use `ShaderHandle`, `GLShaderHot { GLuint program; }` and `ShaderCold`. The 4-byte hot record was right because it held a program, but the names should be `ProgramHandle`, `GLProgramHot`, and `ProgramInfo` (with `GetInfo`), and `CreateShader` becomes `CreateProgram`.
- `descriptors-review.md` section 4 asked whether your class already links stages. It doesn't, so option 3 is the plan, not a lean.

---

## 14. References

Titles and authors are from memory; search for them rather than trusting my wording.

- **OpenGL wiki: "Shader Compilation"** and **"GLSL Object"**: the stage-versus-program model, linking, info logs, and why attached shaders can be deleted after linking.
- **OpenGL wiki: "SPIR-V"** and the `ARB_gl_spirv` extension text: `glShaderBinary` and `glSpecializeShader`.
- **`glUseProgram` reference page**: the error conditions behind the `Bind()` issue.
- **glslang** and **shaderc** (github.com/KhronosGroup): GLSL to SPIR-V compilation for the shared-source route.
- Companion guides: `descriptors-review.md`, `render-device-abstraction.md`, `glmesh-restructure.md`, `resource-storage-and-cache-locality.md`.
