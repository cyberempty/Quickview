// Quickview - operating system features.
#pragma once
#include <string>
#include "image.h"

namespace shell {
bool available();
bool copyImage(void* window, const qv::Image& img);
// moves to the Recycle Bin or Trash
bool recycle(void* window, const std::string& path);
bool setWallpaper(const qv::Image& img);
enum class Print { Done, Cancelled, Failed };
Print print(void* window, const qv::Image& img, const std::string& title);
} // namespace shell
