#pragma once

#include <pxr/usd/usd/stage.h>

#include <string>

namespace wolfi::scene {

[[nodiscard]] pxr::UsdStageRefPtr OpenStageForYUpViewport(const std::string& path);

}  // namespace wolfi::scene
