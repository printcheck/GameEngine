#pragma once


template <typename Tag>
struct Handle {
    uint32_t index      = 0;
    uint32_t generation = 0;
    bool IsValid() const { return generation != 0; }
    bool operator==(const Handle&) const = default;
};

using BufferHandle          = Handle<struct BufferTag>;
using TextureHandle         = Handle<struct TextureTag>;
using ShaderHandle          = Handle<struct ShaderTag>;
using PipelineHandle        = Handle<struct PipelineTag>;
using BindGroupLayoutHandle = Handle<struct BindGroupLayoutTag>;
using BindGroupHandle       = Handle<struct BindGroupTag>;