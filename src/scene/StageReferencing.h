#pragma once

// Helpers shared by stage loading (StageLoader) and stage editing (StageEditing) for bringing the
// content of another USD file into the editor stage via references.

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/tf/token.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/stage.h>

#include <string>

namespace wolfi::scene {

// Root prim of the editor stage. OpenStageForYUpViewport rotates it for Z-up source files, so
// anything placed below it must compensate for its transform (see GetUpAxisCorrection).
inline const pxr::SdfPath kWorldPath{"/World"};

// Rotation about X (in degrees) that turns Z-up content into the editor's Y-up space.
inline constexpr double kZUpToYUpRotateXDegrees = -90.0;

[[nodiscard]] bool IsZUpStage(const pxr::UsdStageRefPtr& stage);

// Transform that brings the content of `sourceStage` into Y-up space: a kZUpToYUpRotateXDegrees
// rotation for Z-up stages, identity otherwise.
[[nodiscard]] pxr::GfMatrix4d GetUpAxisCorrection(const pxr::UsdStageRefPtr& sourceStage);

// Absolute, generic-form path to use as a reference asset identifier. Falls back to `path` as given.
[[nodiscard]] std::string MakeReferenceIdentifier(const std::string& path);

// Adds references to the content of `sourceStage` below `parentPath`: the default prim if there is one,
// otherwise every root prim. The default prim is placed at `defaultPrimChildName`, or under its own name
// when that token is empty.
void ReferenceStageContent(const pxr::UsdStageRefPtr& sourceStage,
                           const pxr::UsdStageRefPtr& targetStage,
                           const pxr::SdfPath& parentPath,
                           const pxr::TfToken& defaultPrimChildName,
                           const std::string& identifier);

}  // namespace wolfi::scene
