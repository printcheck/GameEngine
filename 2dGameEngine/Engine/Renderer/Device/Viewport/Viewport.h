#pragma once



struct Viewport {
  int x{};
  int y{};
  int width{};
  int height{};

  bool dirty{true};
};