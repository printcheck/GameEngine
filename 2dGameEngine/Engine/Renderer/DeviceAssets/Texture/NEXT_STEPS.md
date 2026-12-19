# Texture Architecture: Next Implementation Steps

## Goal

Separate neutral texture descriptions from backend-specific GPU texture implementations.

The intended flow is:

```text
AssetManager
  -> TextureDesc + TextureSource
  -> TextureFactory
  -> ITexture
  -> GLTexture (now)
  -> VulkanTexture (later)
```

Keep asset loading and OpenGL/Vulkan API details separate.

## 1. Keep the Interface Backend-Neutral

`ITexture` should expose only operations that every backend can provide:

- `id()`
- `desc()`
- `Upload()`
- `GenerateMips()`

Do not add GL IDs, GL enums, Vk handles, or Vulkan structures to `ITexture`.

The interface should have a protected default constructor if derived classes need only base setup. Otherwise, it can remain as it is in `Texture.h`.

## 2. Implement the Texture Factory

Your `TextureFactory` currently returns `std::optional<std::unique_ptr<ITexture>>`. This is the main polymorphic backend boundary.

In `TextureFactory::Create()`:

1. Inspect `TextureDesc::format` or a backend selection parameter.
2. Create `GLTexture` through a static factory.
3. Convert the concrete result to `std::unique_ptr<ITexture>`.
4. Return `std::nullopt` on a creation failure.

A useful design is:

```cpp
static std::optional<std::unique_ptr<ITexture>> Create(
	const TextureDesc& desc,
	const TextureSource* source = nullptr,
	std::string* errorLog = nullptr);
```

The source parameter can remain optional for render targets and depth textures.

## 3. Change GLTexture to Match the Factory

`GLTexture::Create()` should return the concrete result in a form that can become an `ITexture` pointer:

```cpp
static std::optional<std::unique_ptr<GLTexture>> Create(
	const TextureDesc& desc,
	const TextureSource* source = nullptr);
```

The factory can then move it into `std::unique_ptr<ITexture>`.

Alternatively, have `GLTexture::Create()` return `std::optional<GLTexture>` and require the factory to allocate it:

```cpp
std::make_unique<GLTexture>(std::move(*texture));
```

Choose one pattern and use it consistently.

## 4. Implement GLTexture Move Semantics

Your GL texture owns an OpenGL name. It must not copy automatically.

Delete copy construction and copy assignment. Implement move construction and move assignment so they:

1. Transfer `m_GLTextureID`.
2. Transfer `m_desc`.
3. Set the moved-from texture ID to zero.
4. Release only the destination's previous ID before assignment.

This pattern prevents double deletion.

## 5. Separate `TextureDesc` and `TextureSource`

Keep these responsibilities distinct:

### TextureDesc

Describes allocation and intended usage:

- width
- height
- depth
- mipLevels
- format
- usage

### TextureSource

Contains CPU upload data:

- pixel data pointer
- source dimensions
- source format
- optional row pitch

Do not place upload bytes directly inside `TextureDesc` unless there is a deliberate reason. The description is otherwise useful for allocating render targets and textures without CPU pixels.

Remove the unused `TextureDesc::data` member from the shared description if it is not used. AssetManager data should become `TextureSource` rather than being stored twice in `TextureDesc`.

## 6. Finish GLTexture.cpp

Make sure the implementation checks:

- dimensions are non-zero
- source dimensions match the description
- source format matches the description
- source data is present when a source is supplied
- depth formats are not uploaded through normal pixel upload
- mip count is clamped to the full-chain maximum
- OpenGL texture creation and storage succeed
- all OpenGL errors are checked
- move operations never release the same texture twice

Place every OpenGL conversion and call inside `GLTexture.cpp`:

- `ToGL(...)`
- `ToGLUploadFormat(...)`
- `ToGLUploadType(...)`
- `glCreateTextures`
- `glTextureStorage*`
- `glTextureSubImage*`
- `glGenerateTextureMipmap`
- `glDeleteTextures`

## 7. Add `Release()` Carefully

`Release()` should:

- delete the texture only if `m_GLTextureID != 0`
- set the ID to zero
- be callable safely more than once
- be called by the destructor
- be called before moving into an existing `GLTexture`

Do not call OpenGL functions after the GL context has been destroyed unless your engine has explicit shutdown ordering.

## 8. Add Vulkan Later

Create:

```text
VulkanTexture.h
VulkanTexture.cpp
```

Do not add Vulkan members or functions to `ITexture` or `GLTexture`.

`TextureFactory` should be the location that routes creation by backend.

A future `IGraphicsDevice` factory can replace `TextureFactory` entirely:

```cpp
std::unique_ptr<ITexture> CreateTexture(const TextureDesc& desc,
										const TextureSource* source);
```

## 9. Update Existing Test Code

Keep testing through neutral behavior rather than concrete implementation assumptions.

Test:

- size mismatch rejection
- null source rejection
- zero dimensions rejection
- depth texture without upload succeeds
- depth texture with upload is rejected
- mip count clamping
- move construction empties the source object
- move assignment releases only the destination texture
- Upload updates the correct subregion
- GenerateMips works only for a texture with allocated mip levels

Avoid tests that directly depend on `GLTexture` unless they also verify OpenGL behavior.

## 10. Implementation Checklist

- [ ] Complete `ITexture`
- [ ] Complete `TextureFactory::Create()`
- [ ] Make `GLTexture::Create()` factory-compatible
- [ ] Implement GLTexture move semantics
- [ ] Implement GLTexture destruction and release
- [ ] Remove `TextureDesc::data`
- [ ] Complete upload validation
- [ ] Complete mip validation
- [ ] Move all GL calls into `GLTexture.cpp`
- [ ] Add or update tests
- [ ] Run a full build
