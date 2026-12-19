#pragma once
#include<cstddef>
#include<type_traits>
#include"Vertexdesc.h"

namespace Atr{
  
    inline constexpr Layout::Attribute Position3D[1] = {

      {Position, Layout::VertexFormat::Float3, 0}};
   
    // Position + Color
    inline constexpr Layout::Attribute PositionColor[] = {
        {Position, Layout::VertexFormat::Float3, 0},
        {Color, Layout::VertexFormat::Float4, 0}};
 
   // Position + UV
    inline constexpr Layout::Attribute PositionUV[] = {
        {Position, Layout::VertexFormat::Float3, 0},
        {UV, Layout::VertexFormat::Float2, 0}};


    // Position + Normal
    inline constexpr Layout::Attribute PositionNormal[] = {
        {Position, Layout::VertexFormat::Float3, 0},
        {Normal, Layout::VertexFormat::Float3, 0}};


    // Common textured/lit mesh
    inline constexpr Layout::Attribute PositionNormalUV[] = {
        {Position, Layout::VertexFormat::Float3, 0},
        {Normal, Layout::VertexFormat::Float3, 0},
        {UV, Layout::VertexFormat::Float2, 0}};


    // Position + Color + UV
    inline constexpr Layout::Attribute PositionColorUV[] = {
        {Position, Layout::VertexFormat::Float3, 0},
        {Color, Layout::VertexFormat::Float4, 0},
        {UV, Layout::VertexFormat::Float2, 0}};


    // Full basic vertex
    inline constexpr Layout::Attribute Standard[] = {
        {Position, Layout::VertexFormat::Float3, 0},
        {Normal, Layout::VertexFormat::Float3, 0},
        {Color, Layout::VertexFormat::Float4, 0},
        {UV, Layout::VertexFormat::Float2, 0}};
}
