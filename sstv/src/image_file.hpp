#pragma once

#include "core/sstv.hpp"

#include <filesystem>

namespace kmsstv::detail {

std::unique_ptr<qo100::sstv::Image> loadImage(const std::filesystem::path& file);

} // namespace kmsstv::detail
