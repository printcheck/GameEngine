# Texture + 2D Renderer Guide (OpenGL 4.5 DSA)

Part 1 designs the `Texture` class properly (desc, source, formats, samplers, ownership). Part 2 is an outline of everything else a 2D renderer needs, in the order you'd build it, with an explanation of how each piece connects to the others. Prototypes only; you write the bodies.

> GL function names and signatures below are from memory. Confirm each on docs.gl before using it.

---

## 0. Big picture

```
 SDL window + GL 4.5 core context
          |
 GLAD loader
          |
 GPU resource wrappers (RAII, move-only)         <- Part 1 + Part 2 sections 2-3
   Buffer  Texture  Sampler  Shader  VertexArray  Framebuffer
          |
 Renderer2D  Camera2D (view-projection UBO)
   Batcher  (CPU-side quads -> one GPU draw)
   State    (shader, blend, render target)
          |
 Draw API: DrawSprite / DrawQuad / DrawText / DrawLine
          |
 qeYour game / app
```

The rule that keeps this simple: **each layer only knows about the one directly below it.** The game never touches GL; `Renderer2D` never calls SDL; `Texture` never knows what a sprite is.

---

# Part 1: Texture

## 1.1 What a texture is, in GL terms

A texture object has three separable concerns:

| Concern | GL calls | When it's decided |
|---|---|---|
| **Storage** (size, format, mip count) | `glCreateTextures`, `glTextureStorage2D/3D` | Once, at creation. Immutable afterwards. |
| **Contents** (the pixels) | `glTextureSubImage2D`, `glGenerateTextureMipmap`, or rendering into it | Any time |
| **Sampling state** (filter, wrap) | `glTextureParameteri`, or a separate **sampler object** | Any time |

Your `TextureDesc` should describe the first, `TextureSource` supplies the second, and a `SamplerDesc` describes the third. Keeping them separate is what makes the design match Vulkan later (`VkImageCreateInfo` / staging copy / `VkSampler`).

## 1.2 The data types

```cpp
enum class TextureType   { Tex2D, Tex2DArray, Tex3D, Cube };
enum class TextureFormat { R8, RG8, RGBA8, SRGBA8, RGBA16F, RGBA32F, Depth24Stencil8 };
enum class TextureUsage  : uint32_t { Sampled = 1, RenderTarget = 2 };   // bit flags

struct TextureDesc {
    TextureType   type      = TextureType::Tex2D;
    TextureFormat format    = TextureFormat::RGBA8;
    uint32_t      width     = 1;
    uint32_t      height    = 1;
    uint32_t      depth     = 1;      // 3D depth, or array layer count
    uint32_t      mipLevels = 1;      // 0 = full chain
    TextureUsage  usage     = TextureUsage::Sampled;
    const char*   debugName = nullptr;   // glObjectLabel(GL_TEXTURE, id, -1, name)
};

struct TextureSource {                // non-owning view of pixel data
    const void*   pixels  = nullptr;
    uint32_t      width = 0, height = 0, depth = 1;
    TextureFormat format  = TextureFormat::RGBA8;
    uint32_t      rowPitch = 0;       // bytes per row, 0 = tightly packed
};

// owns the memory behind a TextureSource (e.g. stbi_load result)
class ImageData { /* RAII around stbi_image_free */ TextureSource view() const; };
ImageData LoadImageFile(const char* path, int forceChannels = 4);
```

**Explicit `type` instead of inferring it from `depth`:** `depth` is ambiguous (3D? array? 2D?). Make it a field. The pros/cons:

| | Infer from depth | Explicit `TextureType` |
|---|---|---|
| Less to write | Yes | No |
| Array vs 3D | Impossible to tell apart | Clear |
| Cube maps later | No | Yes |

**`TextureSource` is a view, not an owner.** The loader returns an `ImageData` that owns the memory; `Create` borrows it. That means the pixels are freed when the loader object dies, not when the GPU upload finishes, which is the right lifetime. Avoid storing a raw pointer past the call.

## 1.3 The format table (single source of truth)

One function maps your engine enum to everything GL needs. All three GL values for a format live in one place.

| Engine format | GL internal | Upload format | Upload type | Bytes/px |
|---|---|---|---|---|
| `R8` | `GL_R8` | `GL_RED` | `GL_UNSIGNED_BYTE` | 1 |
| `RG8` | `GL_RG8` | `GL_RG` | `GL_UNSIGNED_BYTE` | 2 |
| `RGBA8` | `GL_RGBA8` | `GL_RGBA` | `GL_UNSIGNED_BYTE` | 4 |
| `SRGBA8` | `GL_SRGB8_ALPHA8` | `GL_RGBA` | `GL_UNSIGNED_BYTE` | 4 |
| `RGBA16F` | `GL_RGBA16F` | `GL_RGBA` | `GL_HALF_FLOAT` | 8 |
| `RGBA32F` | `GL_RGBA32F` | `GL_RGBA` | `GL_FLOAT` | 16 |
| `Depth24Stencil8` | `GL_DEPTH24_STENCIL8` | `GL_DEPTH_STENCIL` | `GL_UNSIGNED_INT_24_8` | 4 |

```cpp
struct GLFormat { GLenum internal; GLenum uploadFormat; GLenum uploadType; uint32_t bytesPerPixel; };
GLFormat ToGL(TextureFormat f);
GLenum   ToGL(TextureType t);
```

Practical notes:
- **sRGB vs linear:** colour images (albedo, sprites) use `SRGBA8` so the GPU converts to linear when sampling. Data textures (normal maps, masks) stay linear (`RGBA8`). Mixing these up causes washed-out or too-dark images.
- **Sizes:** 4096x4096 `RGBA8` is 64 MiB (about 85 MiB with mips). The same texture as `RGBA32F` is 256 MiB. Don't default to float formats.
- **`R8` for fonts/masks:** one channel. In the shader, read `.r` as alpha (or set a swizzle on the texture).
- **Upload alignment:** `glPixelStorei(GL_UNPACK_ALIGNMENT, 1)` before uploading any data whose row size isn't a multiple of 4 bytes (`R8`, `RGB8`).

## 1.4 `Texture` class (prototypes)

```cpp
class Texture {
public:
    static std::optional<Texture> Create(const TextureDesc& desc,
                                         const TextureSource* src = nullptr);

    Texture(Texture&&) noexcept;               // steals the id, zeroes the source
    Texture& operator=(Texture&&) noexcept;
    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;
    ~Texture();                                // glDeleteTextures if id != 0

    GLuint             id()   const;
    const TextureDesc& desc() const;           // the RESOLVED desc (after defaults and source override)

    void Upload(const TextureSource& src, uint32_t x = 0, uint32_t y = 0, uint32_t level = 0);
    void GenerateMips();
    void Bind(uint32_t unit) const;            // glBindTextureUnit
};
```

`Create` as a sequence:

1. **Resolve:** copy `desc`; if `src`, take size and format from it (and warn if the caller's desc disagreed). Replace `mipLevels == 0` with `MipCount(w, h)`.
2. **Validate:** size > 0, `levels >= 1`, `levels <= MipCount`, format valid for the usage, array/3D depth > 0.
3. `glCreateTextures(ToGL(type), 1, &id)` (the count is `1`).
4. `glTextureStorage2D` / `glTextureStorage3D` (using the resolved values).
5. If `src && src->pixels`: `Upload` level 0, then `GenerateMips()` if requested.
6. `glObjectLabel` with `debugName` (useful in RenderDoc).
7. Return by move.

```cpp
uint32_t MipCount(uint32_t w, uint32_t h);   // floor(log2(max(w,h))) + 1
```

Error style: `std::optional` (or your own result type) for load/validation failures; `assert` for programmer errors. Pick one and stay consistent.

`Upload` is separate from `Create` because atlases need **sub-rectangle updates** (`glTextureSubImage2D` with an x/y offset): packing new sprites into an existing atlas without recreating it.

## 1.5 Sampler state: texture params vs sampler objects

| | `glTextureParameteri` on the texture | Separate sampler objects |
|---|---|---|
| Plumbing | Least | More |
| Share one setting across many textures | No | Yes |
| Change filtering per draw | Re-set every time | `glBindSampler(unit, s)` |
| Matches Vulkan | No | Yes |

Recommendation: start with texture parameters to get pixels on the screen, then move to a small sampler cache:

```cpp
struct SamplerDesc {
    enum class Filter { Nearest, Linear };
    enum class Wrap   { Repeat, ClampToEdge, MirroredRepeat };
    Filter minFilter = Filter::Linear, magFilter = Filter::Linear, mipFilter = Filter::Linear;
    bool   useMips = false;
    Wrap   wrapU = Wrap::ClampToEdge, wrapV = Wrap::ClampToEdge;
    float  maxAnisotropy = 1.0f;
};
GLuint GetSampler(const SamplerDesc&);   // hash desc -> glCreateSamplers once, reuse forever
```

**Texture completeness trap:** the default minification filter uses mipmaps. If a texture has more than one level and you never filled them, or has `mipLevels > 1` but you set a mip-using filter on a texture with only level 0 filled, sampling returns black. For 2D games: sprites and pixel art usually want `Nearest` or `Linear` **without mips**.

## 1.6 Pixel-art and filtering cheat sheet

| Content | Min/Mag filter | Mips | Wrap |
|---|---|---|---|
| Pixel art (integer scale) | Nearest | No | ClampToEdge |
| Smooth sprites, mild scaling | Linear | No (or Yes if heavily downscaled) | ClampToEdge |
| Tiling backgrounds | Linear (or Nearest) | Optional | Repeat |
| Atlas of sprites | Same as above | **No**, since mips bleed neighbouring sprites together | ClampToEdge |
| UI / fonts | Linear | No | ClampToEdge |

---

# Part 2: The rest of the 2D renderer

## 2.1 Coordinate systems and the camera

Most 2D renderers use a **pixel-like world space with origin at the top-left and +Y downward** (matches UI and image layouts). Build an orthographic projection to map that to clip space:

```
ortho(left=0, right=W, bottom=H, top=0, near=-1, far=1)
```

(The `bottom=H, top=0` ordering flips Y.) Then:

```
clip = Projection * View * vec4(worldPos, 0, 1)
View = inverse(translate(camPos) * rotate(camRot) * scale(zoom))
```

```cpp
struct Camera2D {
    vec2  position{0, 0};
    float zoom = 1.0f;
    float rotation = 0.0f;            // radians
    vec2  viewport;                   // framebuffer size in PIXELS, not window units
    mat4  ViewProjection() const;
    vec2  ScreenToWorld(vec2 screen) const;   // needed for mouse picking
    vec2  WorldToScreen(vec2 world) const;
};
```

Upload `ViewProjection` once per frame to a **uniform buffer**, bound at a fixed binding point (`glBindBufferBase(GL_UNIFORM_BUFFER, 0, ubo)`), and every shader reads it. Switching camera = updating one small buffer, not setting a uniform in every shader.

On resize or HiDPI displays, use the **drawable size in pixels** for `glViewport` and the camera's viewport, not the window's logical size. The SDL API for this differs between SDL2 and SDL3, so check which you use.

## 2.2 Buffers, vertex arrays and vertex layout

With DSA:

```cpp
class Buffer {                       // RAII around glCreateBuffers / glNamedBufferStorage
public:
    static Buffer Create(size_t bytes, GLbitfield flags, const void* initial = nullptr);
    void Write(size_t offset, const void* data, size_t bytes);   // glNamedBufferSubData
    GLuint id() const;
};

class VertexArray {                  // glCreateVertexArrays
public:
    void SetVertexBuffer(uint32_t binding, const Buffer&, size_t offset, uint32_t stride);
    void SetIndexBuffer(const Buffer&);                          // glVertexArrayElementBuffer
    void SetAttrib(uint32_t location, uint32_t binding, GLint components,
                   GLenum type, bool normalized, uint32_t relativeOffset);
};
```

Per-vertex data for a sprite batch:

```cpp
struct SpriteVertex {
    vec2     position;     // 8 bytes, world space (already rotated/scaled on CPU)
    vec2     uv;           // 8
    uint32_t color;        // 4, RGBA8 packed, read as normalized ubyte4
    float    texIndex;     // 4, which texture slot in the batch (see 2.4)
};                          // 24 bytes
```

A sprite is 4 vertices (96 bytes) and 6 indices. The index pattern repeats, so **build the index buffer once at startup** (`0,1,2, 2,3,0`, then +4 per quad) for the maximum batch size, and never touch it again.

Three ways to feed quads to the GPU:

| Approach | Per sprite data | Pros | Cons |
|---|---|---|---|
| **CPU-expanded quads** (above) | 4 vertices | Simplest, runs anywhere, trivial rotation | 4x the data of the others |
| **Instancing** | 1 instance record (position, size, uv rect, color...) | Least data; the GPU builds the corners | Vertex shader does the rotation math; one more concept |
| **SSBO + `gl_VertexID`** | 1 record in a storage buffer | Flexible and compact | Needs SSBO and index math |

Recommendation: **start with CPU-expanded quads.** Move to instancing only if profiling says CPU upload bandwidth matters.

## 2.3 Shaders

One shader pair covers sprites, quads, and (with a white texture) flat shapes:

```glsl
// sprite.vert
#version 450 core
layout(location = 0) in vec2  aPos;
layout(location = 1) in vec2  aUV;
layout(location = 2) in vec4  aColor;      // normalized ubyte4
layout(location = 3) in float aTexIndex;

layout(std140, binding = 0) uniform Camera { mat4 uViewProj; };

out vec2  vUV;
out vec4  vColor;
flat out int vTex;

void main() {
    gl_Position = uViewProj * vec4(aPos, 0.0, 1.0);
    vUV = aUV; vColor = aColor; vTex = int(aTexIndex);
}
```

```glsl
// sprite.frag (see 2.4 for how the texture is chosen)
#version 450 core
in vec2 vUV; in vec4 vColor; flat in int vTex;
layout(binding = 0) uniform sampler2D uTex0;
out vec4 outColor;
void main() { outColor = texture(uTex0, vUV) * vColor; }
```

This reuses your existing `Shader` wrapper; the new part is the `Camera` uniform block and the batched vertex format.

**Untextured shapes:** create a 1x1 white texture (`Texture::Create` with a one-pixel `TextureSource`) and draw coloured rectangles by sampling it. That way rectangles, lines and sprites all go through the same shader and the same batch.

## 2.4 Getting many textures into one draw call

Batching only works if the whole batch can see all its textures. Options:

| Approach | How | Pros | Cons |
|---|---|---|---|
| **Single texture per batch** | Flush when the texture changes | Simplest | Many draw calls if you mix textures |
| **Texture atlas** | Pack sprites into one big texture; sprites become UV rectangles | Fewer binds; very common in 2D | Need a packer; mips bleed (use none); atlas size limit |
| **Texture units array** | `uniform sampler2D uTex[16]`, vertex carries an index | Few flushes | Indexing a sampler array by a per-vertex value isn't guaranteed to work on all GPUs; limited by unit count |
| **2D array texture** | One `sampler2DArray`, `texIndex` = layer | Legal arbitrary layer index; one bind | All layers must have the same size and format |

Recommendation for learning: **single texture per batch first**, then an **atlas**. They give most of the benefit with the least risk. Use the texture-unit array only if you accept the portability caveat.

An atlas needs `Texture::Upload` with an offset (section 1.4) and a small packer (shelf or skyline packing is enough). Pad each sprite with 1-2 pixels of edge duplication, or sampling with `Linear` bleeds neighbouring sprites in at the borders.

## 2.5 The batcher

The core of the renderer: collect quads on the CPU, draw them in as few calls as possible.

```cpp
struct Sprite {
    vec2   position;            // world space
    vec2   size;
    float  rotation = 0.0f;     // radians
    vec2   origin   = {0.5f, 0.5f};  // pivot, normalized
    vec4   uvRect   = {0, 0, 1, 1};  // x, y, w, h in UV space (atlas region)
    uint32_t color  = 0xFFFFFFFF;
    float  layer    = 0.0f;
    TextureHandle texture;
};

class Batcher {
public:
    void Begin();                         // reset counts
    void Push(const Sprite&);             // append 4 vertices; flush first if full or state changed
    void Flush();                         // upload + draw
private:
    std::span<SpriteVertex> m_cpu;        // CPU-side scratch (a frame arena works well here)
    uint32_t m_quadCount;
    GLuint   m_currentTexture;
};
```

**Flush when:** the batch buffer is full, the texture changes (single-texture mode), the shader/blend mode changes, or the render target changes. `EndFrame` always flushes the remainder.

**Upload strategies**, easiest to fastest:

| Strategy | How | Notes |
|---|---|---|
| `glNamedBufferSubData` every flush | Copy CPU scratch into a dynamic buffer | Simplest, correct, good enough to start |
| Orphan then write | Invalidate old storage, write fresh | Avoids waiting on the GPU, more driver-dependent |
| Persistent mapped ring buffer (3 segments + `glFenceSync`) | Write straight into GPU-visible memory | Fastest; needs fence handling; this is the "AZDO" approach |

Start with the first. It's slow only when it's the bottleneck, and you'll know when.

**Per-frame memory:** the CPU-side scratch space is a textbook case for your frame/linear arena: allocate once per frame, bump-allocate sprites, reset at frame start, no individual frees.

## 2.6 Ordering, layers and blending

- **Alpha blending** (`glEnable(GL_BLEND)`, `glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)`, or `GL_ONE, GL_ONE_MINUS_SRC_ALPHA` with premultiplied alpha) requires **back-to-front order** (painter's algorithm). You can't freely reorder overlapping translucent sprites.
- **Sort key**, a single integer: `layer (high bits) | blendMode | texture id | insertion order`. Sort once before flushing. Sorting by layer first keeps correctness; sorting by texture within a layer reduces flushes.
- **Opaque-only sprites** can use the depth buffer with `layer` as Z and be drawn in any order. Most 2D games skip this and just sort.
- Premultiplied alpha is worth considering from the start: it blends correctly with filtering and avoids dark fringes, but your textures need premultiplying at load time.

## 2.7 Render targets

Needed for pixel-art upscaling, post-processing, minimaps and UI layers.

```cpp
class Framebuffer {      // glCreateFramebuffers, glNamedFramebufferTexture, glCheckNamedFramebufferStatus
public:
    static std::optional<Framebuffer> Create(uint32_t w, uint32_t h, TextureFormat colour);
    void Bind(); static void BindDefault();
    const Texture& colour() const;
};
```

A typical pixel-art pipeline: render the whole scene into a low-res target (say 320x180), then draw that target's texture as a single quad scaled by an integer factor to the window, with `Nearest` filtering. Reuses `Texture` with `usage = RenderTarget`.

## 2.8 Text

| Stage | Technique |
|---|---|
| First | Bitmap font atlas (pre-baked glyph grid) drawn as ordinary sprites with UV rects |
| Next | `stb_truetype` (or FreeType) to rasterize glyphs at a size into an `R8` atlas texture, one sprite per glyph |
| Later | Signed-distance-field fonts for crisp scaling |

Text is "just" sprites sampled from an `R8` atlas, so it plugs into the same batcher. You need per-glyph metrics (advance, bearing, UV rect) and a layout function; kerning is optional.

## 2.9 Resource handles

Sprites shouldn't hold a `Texture*` or a raw GL id. Use a small handle:

```cpp
struct TextureHandle { uint32_t index; uint32_t generation; };

class TextureManager {
public:
    TextureHandle Load(const char* path, const TextureDesc* overrides = nullptr);  // dedupes by path
    Texture*      Get(TextureHandle);        // nullptr if stale
    void          Release(TextureHandle);
};
```

The generation counter catches use-after-free. This is also the layer where a custom pool allocator fits naturally, and it keeps the GL objects alive independent of who's drawing with them.

## 2.10 Public API shape

```cpp
class Renderer2D {
public:
    bool Init(SDL_Window*);
    void BeginFrame(const Camera2D&);           // update camera UBO, clear, Batcher::Begin
    void DrawSprite(const Sprite&);
    void DrawQuad(vec2 pos, vec2 size, uint32_t color, float rot = 0.f);
    void DrawLine(vec2 a, vec2 b, float width, uint32_t color);
    void DrawText(const Font&, std::string_view, vec2 pos, uint32_t color);
    void SetRenderTarget(Framebuffer*);         // flushes first
    void EndFrame();                            // flush, then SDL_GL_SwapWindow
    void Shutdown();
};
```

Keep `Renderer2D` stateful-but-small. Everything else (resource creation, atlas packing) lives in the layers below.

## 2.11 Frame walkthrough

```
BeginFrame(camera)
  -> write camera matrices to UBO
  -> glClear
  -> batcher.Begin()

DrawSprite(s) x N
  -> compute 4 corners (rotate around origin, scale, translate)
  -> append 4 SpriteVertex to CPU scratch (arena)
  -> if full / state changed: Flush()

Flush()
  -> glNamedBufferSubData(vbo, 0, quadCount*4*sizeof(SpriteVertex), scratch)
  -> bind shader, vao, texture (glBindTextureUnit), sampler
  -> glDrawElements(GL_TRIANGLES, quadCount*6, GL_UNSIGNED_INT, 0)
  -> quadCount = 0

EndFrame()
  -> Flush() remainder
  -> SDL_GL_SwapWindow
```

Counting the work: 10,000 sprites in one atlas = 10,000 x 96 bytes = about 960 KB uploaded and **1 draw call**. That is the whole point of batching.

---

## 3. Debugging checklist

1. **Black or missing texture:** completeness (mip filter without mips), wrong `levels`, no upload, wrong binding unit, `glBindTextureUnit` index mismatch with `layout(binding=N)`.
2. **Image upside down:** image files are top-down, GL's UV origin is bottom-left. Flip at load (`stbi_set_flip_vertically_on_load`) *or* flip UVs, not both. With a top-left-origin ortho projection you usually want no flip.
3. **Skewed image:** `GL_UNPACK_ALIGNMENT` with odd row sizes.
4. **Dark fringes around sprites:** non-premultiplied blending with filtering, or transparent pixels with black RGB. Premultiply or bleed colour into transparent pixels.
5. **Atlas seams or bleeding:** padding, `ClampToEdge`, no mips.
6. **Everything is blank:** check the projection (Y flip, near/far), winding doesn't matter unless culling is enabled (disable face culling for 2D), blending enabled with alpha 0.
7. **Use `KHR_debug`** (`glEnable(GL_DEBUG_OUTPUT)` + `glDebugMessageCallback`) and **RenderDoc** (inspect textures, buffers and each draw call).

---

## 4. Suggested folder layout

```
engine/
  platform/
    window.hpp/.cpp          # SDL window + context
  gfx/
    format.hpp/.cpp          # TextureFormat, ToGL tables
    buffer.hpp/.cpp
    vertex_array.hpp/.cpp
    texture.hpp/.cpp
    sampler.hpp/.cpp
    shader.hpp/.cpp          # your existing wrapper
    framebuffer.hpp/.cpp
  renderer2d/
    camera2d.hpp/.cpp
    batcher.hpp/.cpp
    renderer2d.hpp/.cpp
    atlas.hpp/.cpp
    font.hpp/.cpp
  assets/
    image_loader.hpp/.cpp    # stb_image wrapper, ImageData
    texture_manager.hpp/.cpp
shaders/
  sprite.vert
  sprite.frag
```

Ask and I'll move your existing files into this layout.

---

## 5. Milestones

| # | Goal | Done when |
|---|---|---|
| 1 | Fix `Texture::Create` (count `1`, braces, desc-driven size/format, upload) | A loaded PNG displays on a hard-coded fullscreen quad |
| 2 | Format table + `ImageData` loader + RAII/move | No leaks; `Texture` can be returned and moved safely |
| 3 | `Buffer`, `VertexArray`, static index buffer | One hard-coded quad drawn from your wrappers |
| 4 | `Camera2D` + camera UBO | Moving the camera pans the quad; mouse-to-world is correct |
| 5 | `Batcher` with single texture, `DrawSprite` | 10k sprites, 1 draw call |
| 6 | White texture + `DrawQuad`/`DrawLine` | Coloured shapes through the same pipeline |
| 7 | Sorting by layer, alpha blending | Overlapping translucent sprites look right |
| 8 | Atlas packer + sub-rect `Upload` | Many sprites, still 1 draw call, no seams |
| 9 | Sampler cache | Per-draw filtering without re-setting texture params |
| 10 | `Framebuffer` + integer upscale | Crisp pixel-art output at any window size |
| 11 | Text via bitmap or `stb_truetype` | Strings render via the same batcher |
| 12 | Persistent mapped ring buffer (optional) | Same output, lower CPU time in a profiler |

---

## 6. References

- **docs.gl** (OpenGL 4 reference): `glCreateTextures`, `glTextureStorage2D`, `glTextureSubImage2D`, `glGenerateTextureMipmap`, `glCreateSamplers`, `glBindTextureUnit`, `glCreateBuffers`, `glNamedBufferStorage`, `glCreateVertexArrays`, `glVertexArrayVertexBuffer`, `glCreateFramebuffers`.
- **OpenGL 4.6 specification**, chapter 8 (Textures and Samplers) and chapter 10 (Vertex Specification and Drawing).
- **Khronos OpenGL wiki:** *Direct State Access*, *Texture*, *Sampler Object*, *Vertex Specification*, *Buffer Object Streaming*, *Common Mistakes*.
- **"Approaching Zero Driver Overhead" (AZDO)**, GDC 2014 talk by Cass Everitt, Tim Foley, John McDonald and Graham Sellers: persistent mapped buffers and batching ideas.
- **stb_image** and **stb_truetype** (Sean Barrett's single-header libraries): image loading and glyph rasterization.
- **RenderDoc**: the capture tool you'll want from milestone 1.
- **Learn OpenGL** (learnopengl.com): good background on blending and framebuffers, but it uses the older bind-to-edit API instead of DSA, so translate as you read.
