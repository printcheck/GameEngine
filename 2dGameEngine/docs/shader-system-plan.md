# Shader System Plan

Covers: loading GLSL from disk (SDL-free), compiling stages, linking programs, storing them as assets, and designing uniform handling.

---

## 1. Reading files: `ReadTextFile`

```cpp
std::optional<std::string> ReadTextFile(const std::filesystem::path& path);
```

### Steps

1. `std::ifstream file(path, std::ios::binary | std::ios::ate);` (cursor starts at end, so `tellg()` is the size)
2. `if (!file) return std::nullopt;` (this check alone covers "missing file"; a separate `exists()` is redundant and racy)
3. `std::streamoff size = file.tellg();` then reject `-1`
4. `std::string result(static_cast<size_t>(size), '\0');`
5. `file.seekg(0, std::ios::beg);`
6. `file.read(result.data(), static_cast<std::streamsize>(size));`
7. `if (file.gcount() != size) return std::nullopt;`

### Pitfalls found in review

| Pitfall | Cause | Fix |
|---|---|---|
| Empty string returned, shader compiles with no source | `std::ios::binary \|\| std::ios::ate` (logical OR gives `true` = 1) | Use bitwise `\|` to combine flag bits |
| Undefined behavior on failure | `return nullptr;` for an `optional<string>` | `return std::nullopt;` |
| Silent short read | No `gcount()` check | Compare against `size` |
| Huge allocation / crash | Casting `tellg()` failure value (`-1`) to `size_t` | Check for `-1` before casting |
| `\r\n` changes byte count (Windows) | Text mode | Always open `binary` |

### Why `std::string`

`c_str()` is null-terminated and `size()` is exact, so both `glShaderSource` call styles work. A binary `ReadFile` returning `std::vector<std::byte>` (for SPIR-V and other data) should share steps 1 to 7 through a private helper.

---

## 2. Passing source to GL

```c
void glShaderSource(GLuint shader, GLsizei count,
                    const GLchar *const *string, const GLint *length);
```

`string` is an **array of C-string pointers** (so you can concatenate chunks later). You need a pointer variable so you can take its address:

```cpp
const GLchar* src = source.c_str();
GLint len = static_cast<GLint>(source.size());
glShaderSource(id, 1, &src, &len);
```

| Passing | Type | Result |
|---|---|---|
| `source.c_str()` | `const char*` | One indirection short, won't compile |
| `&source` | `std::string*` | Wrong type, GL would read string internals (UB) |
| `&src` | `const char**` | Correct |

GL copies the text during the call, so `source` can be destroyed afterward.

---

## 3. Compile and link flow

```
file -> bytes -> glShaderSource -> glCompileShader -> check COMPILE_STATUS   (per stage)
stages -> glAttachShader -> glLinkProgram -> check LINK_STATUS -> glDetachShader   (per program)
stages destroyed (RAII glDeleteShader)
```

- Compile errors and link errors are separate checks. Link errors cover things like `out`/`in` mismatches between stages.
- Size the info log from `GL_INFO_LOG_LENGTH` rather than a fixed buffer.
- Include the file path in every error message.
- On failure, delete the GL object and zero `m_id` so the RAII destructor's `if (m_id != 0)` guard skips it.

### RAII rules for GL wrapper types

- `GLuint m_id = 0;` default initializer
- Delete copy constructor and copy assignment
- Move constructor and move assignment zero out the source
- A small `IsValid()` accessor (`m_id != 0`)

---

## 4. Layers

| Layer | Owns | Lifetime | Sketch |
|---|---|---|---|
| `OGLShader` | One compiled stage ID | Temporary, local to the build | `static OGLShader Create(ShaderDesc)` |
| `ShaderProgram` | Linked program ID + uniform info | RAII, move-only | `static ShaderProgram Link(std::span<const OGLShader>)`, `Bind()` |
| `ShaderAsset` | Name, source descs, handle to program | Lives in the asset system | `ShaderHandle`, stored `ShaderDesc`s |

The stage only matters between compile and link. Don't keep stages inside the long-lived asset.

**Keep the descs in the asset** so hot reload is "rebuild from the same descs, and only swap in the new program if the link succeeded." A typo then leaves the old working shader running.

### Storage options

| Structure | Pros | Cons |
|---|---|---|
| `unordered_map<string, ShaderProgram>` | Simplest | String hashing per lookup, node allocations (fights custom allocators) |
| `shared_ptr<ShaderProgram>` | Easy sharing | Murky ownership, atomic refcounts, awkward hot reload |
| **Handle + pool** (slots with index + generation) | Contiguous, stale handles detectable, hot reload swaps slot contents, fits arena/pool allocators | More code up front |

Recommendation: handle + pool. A name-to-handle map is for load-time lookup only; draw code holds the handle.

### Design notes

- All GL calls need the context current on the calling thread. File reads can happen elsewhere, but compile/link stay on the GL thread.
- Decide what a failed shader handle means. A fallback program (flat magenta) keeps the engine drawing and makes the failure obvious.
- Keep the handle backend-agnostic if the SDL GPU/Vulkan path will share the asset type.

---

## 5. Uniform design

### 5.1 How uniforms actually work

- A uniform is a value stored **on the program object**, constant across all vertices/fragments in one draw call.
- Values **persist** on the program between binds. You don't need to re-set an unchanged uniform each frame.
- **Linking resets** uniforms to zero. After a hot-reload relink, everything must be set again.
- Setting a uniform with `glUniform*` targets the **currently bound program** (`glUseProgram`). `glProgramUniform*` (GL 4.1 / separate shader objects, and core in 4.5 DSA) takes the program ID explicitly and needs no bind.
- You address a uniform by **location**, an integer from `glGetUniformLocation(program, "name")`. It returns `-1` if the uniform doesn't exist or was optimized out because the shader never uses it. Calling `glUniform*` with `-1` is silently ignored, which hides typos.
- Calls into the driver cost real time. The expensive habit is calling `glGetUniformLocation` with a string every frame.

### 5.2 The type-to-call mapping

| GLSL type | Call | Notes |
|---|---|---|
| `float` / `int` / `bool` | `glUniform1f` / `glUniform1i` | `bool` is set with an int |
| `vec3` | `glUniform3fv(loc, 1, ptr)` | `count` is number of vec3s (array size) |
| `mat4` | `glUniformMatrix4fv(loc, 1, GL_FALSE, ptr)` | `GL_FALSE` for column-major data (GLM default). `GL_TRUE` transposes |
| `sampler2D` | `glUniform1i(loc, textureUnit)` | The uniform holds a texture **unit index**, not a texture ID. Bind the texture to that unit separately |

### 5.3 Three approaches

| Approach | How | Pros | Cons |
|---|---|---|---|
| **A. Raw calls by name** | `glUniform*(glGetUniformLocation(p, "name"), ...)` | Zero setup | Driver string lookup each time, typos fail silently |
| **B. Cached locations** | Query all active uniforms once at link time, store name to location | Fast lookups, can validate names and types, debug-friendly | Still one driver call per uniform per change |
| **C. Uniform buffer objects (UBOs)** | Group uniforms in an `std140` block backed by a buffer | One buffer update feeds many programs, no per-uniform driver calls, scales to many values | Layout rules to get right, GL 3.1+ |

These aren't exclusive. Most engines use **B for loose/per-material values and C for shared data**.

### 5.4 Split data by update frequency

This is the main design decision. Group by how often the data changes:

| Frequency | Examples | Best home |
|---|---|---|
| Per frame | View/projection matrices, camera position, time, light list | **UBO at binding 0**, shared by every program |
| Per material | Albedo colour, roughness, texture unit assignments | Cached uniforms set on bind (or a per-material UBO) |
| Per object / draw | Model matrix | A single cached `mat4` uniform, or instance data later |

A shared UBO means you upload the camera once per frame, and every shader sees it automatically. No loop over programs.

### 5.5 Design for approach B (cached locations)

At link time, enumerate active uniforms once:

```cpp
glGetProgramiv(prog, GL_ACTIVE_UNIFORMS, &count);
// for each i in [0, count):
glGetActiveUniform(prog, i, bufSize, &length, &arraySize, &type, nameBuf);
loc = glGetUniformLocation(prog, nameBuf);
```

Store a flat record per uniform:

```cpp
struct UniformInfo {
  uint32_t nameHash;   // precomputed hash of the name (e.g. FNV-1a)
  GLint    location;
  GLenum   type;       // GL_FLOAT_MAT4, GL_SAMPLER_2D, ...
  GLint    arraySize;
};
// ShaderProgram holds std::vector<UniformInfo>
```

Details that bite:

- **Arrays** report as `"lights[0]"`. Strip the `[0]` suffix or index by the base name.
- **Uniforms inside blocks** show up in the active list with `location == -1`. Skip them here, since they're handled by the UBO path.
- **Hash the name** so lookups compare integers, not strings. Better still, resolve a name to a small slot **once at init** and let draw code hold that:

```cpp
UniformSlot GetUniformSlot(std::string_view name) const;   // at init, may log if missing
void Set(UniformSlot slot, const glm::mat4& v);            // per draw, no string involved
```

- **Typed setters** as overloads (`float`, `glm::vec3`, `glm::mat4`, `int`). In debug builds, compare the overload's expected GL type with the stored `type` and assert on mismatch. That catches "set a vec3 into a vec4" bugs immediately.
- **Missing uniforms**: log once at slot-resolution time, not every frame.
- **Optional dirty-tracking**: remember the last value and skip the call if unchanged. This saves driver calls but costs memory and a compare. Measure first; persistence on the program already removes most redundancy.
- **After hot reload**: the new program gets a fresh `UniformInfo` table. Re-resolve slots (or keep slots stable by name and rebuild locations) and re-apply material values.

### 5.6 Design for approach C (UBOs)

GLSL side:

```glsl
layout(std140) uniform FrameData {
    mat4 view;
    mat4 proj;
    vec4 cameraPos;   // vec4 on purpose, see padding below
    float time;
};
```

C++ side, a struct that **mirrors the std140 layout exactly**:

```cpp
struct alignas(16) FrameData {
    glm::mat4 view;
    glm::mat4 proj;
    glm::vec4 cameraPos;
    float     time;
    float     _pad[3];
};
static_assert(sizeof(FrameData) % 16 == 0);
```

Setup flow:

1. Create one buffer: `glGenBuffers`, `glBindBuffer(GL_UNIFORM_BUFFER, buf)`, `glBufferData(..., sizeof(FrameData), nullptr, GL_DYNAMIC_DRAW)`.
2. Attach it to a **binding point**: `glBindBufferBase(GL_UNIFORM_BUFFER, 0, buf)`.
3. Per program, point its block at that binding point:
   `glUniformBlockBinding(prog, glGetUniformBlockIndex(prog, "FrameData"), 0)`.
   (On GL 4.2+ you can write `layout(std140, binding = 0)` in GLSL instead and skip this call.)
4. Each frame, update with `glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(FrameData), &data)`.

**std140 rules that matter most:**

| Type | Base alignment | Trap |
|---|---|---|
| `float`, `int` | 4 | none |
| `vec2` | 8 | none |
| `vec3` | **16** | Takes a 16-byte slot, so the next scalar can still pack after it, but a C++ `glm::vec3` is 12 bytes with no padding. Prefer `vec4` or explicit padding |
| `vec4` | 16 | none |
| `mat4` | 16 (four `vec4` columns) | Matches `glm::mat4` directly |
| Array of `float`/`vec3` | each element rounded up to **16** | A `float[8]` is not 32 bytes, it is 128 |

Use `static_assert(offsetof(...))` on each field to prove your C++ layout matches. The OpenGL wiki's Interface Block page has the full rules. A mismatch produces garbage values with no error from GL.

Other UBO facts:

- Block size is capped by `GL_MAX_UNIFORM_BLOCK_SIZE` (guaranteed at least 16 KB).
- `glBindBufferRange` offsets must be a multiple of `GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT`. This matters if you pack many per-object blocks into one buffer.
- `std430` (SSBOs, GL 4.3) packs tighter but isn't available for UBOs.

### 5.7 How it fits with the layers

- `ShaderProgram` owns the `UniformInfo` table and the setters, since locations belong to the linked program.
- A small `UniformBuffer<T>` wrapper (buffer ID, binding point, `Update(const T&)`) owns the UBO side and is independent of any one program.
- `ShaderAsset` (or a later `Material`) stores *values* to apply (name, variant of float/vec/mat/texture) and applies them through slots on bind. This keeps parameter data separate from GL calls.
- Reserve binding point numbers in one central header (`0 = FrameData`, `1 = Lights`, ...) so shaders and C++ agree.

### 5.8 Recommended build order

1. Add `UniformInfo` enumeration to `ShaderProgram::Link` and log the active uniform list once, since it shows exactly what GL kept and what it optimized out.
2. Write `GetUniformSlot` plus typed `Set` overloads using cached locations.
3. Add the debug type assertion.
4. Move camera data into a `UniformBuffer<FrameData>` on binding 0 and bind each program's block at link time.
5. Add a `Material` layer of named values applied on bind.
6. Re-apply uniforms and re-bind blocks after hot-reload relink.

---

## 6. Overall implementation order

1. `ReadTextFile` (fix flag, return, `gcount` check)
2. `OGLShader::Create` with `&src`, shared switch, checked compile, `optional` handled
3. `ShaderProgram::Link` with link check and detach
4. Uniform info table and slot-based setters
5. `UniformBuffer<T>` for per-frame data
6. Handle + pool storage
7. `ShaderAsset` with descs, then generations and hot reload

---

## References

- OpenGL Wiki, Uniform (GLSL): https://www.khronos.org/opengl/wiki/Uniform_(GLSL)
- OpenGL Wiki, Uniform Buffer Object: https://www.khronos.org/opengl/wiki/Uniform_Buffer_Object
- OpenGL Wiki, Interface Block (GLSL), which has the std140 layout rules: https://www.khronos.org/opengl/wiki/Interface_Block_(GLSL)
- LearnOpenGL, Advanced GLSL (UBO section): https://learnopengl.com/Advanced-OpenGL/Advanced-GLSL
- OpenGL 4.6 Core Specification, section on uniform variables and block layout
