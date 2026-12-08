#include "scene/StageEditing.h"

#include "logging/Logger.h"
#include "scene/StageReferencing.h"

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/sdf/copyUtils.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/stagePopulationMask.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/scope.h>
#include <pxr/usd/usdGeom/subset.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdGeom/xformable.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <vector>

namespace wolfi::scene {

pxr::SdfPath MakeUniqueChildPath(const pxr::UsdStageRefPtr& stage, const pxr::SdfPath& parentPath, const std::string& baseName)
{
  std::string name = pxr::TfMakeValidIdentifier(baseName.empty() ? std::string("Imported") : baseName);
  pxr::SdfPath candidate = parentPath.AppendChild(pxr::TfToken(name));
  for (int suffix = 1; stage->GetPrimAtPath(candidate).IsValid(); ++suffix) {
    candidate = parentPath.AppendChild(pxr::TfToken(name + "_" + std::to_string(suffix)));
  }
  return candidate;
}

pxr::SdfPath ImportIntoStage(const pxr::UsdStageRefPtr& stage, const std::string& path)
{
  if (!stage) {
    return {};
  }

  pxr::UsdStageRefPtr sourceStage = pxr::UsdStage::Open(path);
  if (!sourceStage) {
    return {};
  }

  pxr::UsdPrim worldPrim = stage->GetPrimAtPath(kWorldPath);
  if (!worldPrim.IsValid()) {
    worldPrim = pxr::UsdGeomXform::Define(stage, kWorldPath).GetPrim();
    if (!stage->GetDefaultPrim().IsValid()) {
      stage->SetDefaultPrim(worldPrim);
    }
  }

  const std::string fileStem = std::filesystem::path(path).stem().string();
  const pxr::SdfPath importPath = MakeUniqueChildPath(stage, kWorldPath, fileStem);
  pxr::UsdGeomXform importXform = pxr::UsdGeomXform::Define(stage, importPath);
  if (!importXform) {
    return {};
  }

  // Bring the source content into the editor's Y-up space. /World may already carry a rotation
  // (OpenStageForYUpViewport rotates it for Z-up scenes), so compensate for it:
  // importLocal * worldLocal == upAxisCorrection  =>  importLocal = upAxisCorrection * worldLocal^-1
  pxr::GfMatrix4d worldLocal(1.0);
  if (const pxr::UsdGeomXformable worldXformable(worldPrim); worldXformable) {
    bool resetsXformStack = false;
    worldXformable.GetLocalTransformation(&worldLocal, &resetsXformStack, pxr::UsdTimeCode::Default());
  }
  const pxr::GfMatrix4d importLocal = GetUpAxisCorrection(sourceStage) * worldLocal.GetInverse();
  if (!pxr::GfIsClose(importLocal, pxr::GfMatrix4d(1.0), 1e-9)) {
    importXform.MakeMatrixXform().Set(importLocal);
  }

  ReferenceStageContent(sourceStage, stage, importPath, pxr::TfToken(), MakeReferenceIdentifier(path));
  return importPath;
}

namespace {

bool IsMaterialXAssetPath(const std::string& assetPath)
{
  std::string extension = std::filesystem::path(assetPath).extension().string();
  std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return extension == ".mtlx";
}

// The prim /World/Looks/<Name> holding `material` if it was created by ImportMaterialXAndBind (it
// references a .mtlx file), otherwise an empty path.
pxr::SdfPath FindMaterialXImportRoot(const pxr::UsdStageRefPtr& stage,
                                     const pxr::SdfPath& looksPath,
                                     const pxr::SdfPath& material)
{
  if (material.IsEmpty() || !material.HasPrefix(looksPath) || material == looksPath) {
    return {};
  }
  pxr::SdfPath root = material;
  while (root.GetParentPath() != looksPath) {
    root = root.GetParentPath();
  }
  const pxr::UsdPrim rootPrim = stage->GetPrimAtPath(root);
  if (!rootPrim.IsValid()) {
    return {};
  }
  for (const pxr::SdfPrimSpecHandle& spec : rootPrim.GetPrimStack()) {
    for (const pxr::SdfReference& reference : spec->GetReferenceList().GetAddedOrExplicitItems()) {
      if (IsMaterialXAssetPath(reference.GetAssetPath())) {
        return root;
      }
    }
  }
  return {};
}

// True if any material binding relationship on the stage (direct or collection, any purpose) targets
// `root` or something below it.
bool IsBindingTargetInUse(const pxr::UsdStageRefPtr& stage, const pxr::SdfPath& root)
{
  static const std::string kBindingPrefix = "material:binding";
  for (const pxr::UsdPrim& prim : stage->Traverse()) {
    for (const pxr::UsdRelationship& rel : prim.GetRelationships()) {
      if (!pxr::TfStringStartsWith(rel.GetName().GetString(), kBindingPrefix)) {
        continue;
      }
      pxr::SdfPathVector targets;
      rel.GetTargets(&targets);
      for (const pxr::SdfPath& target : targets) {
        if (target.HasPrefix(root)) {
          return true;
        }
      }
    }
  }
  return false;
}

}  // namespace

bool ImportMaterialXAndBind(const pxr::UsdStageRefPtr& stage,
                            const std::string& mtlxPath,
                            const pxr::SdfPath& meshPath,
                            MaterialXImportResult& result)
{
  result = MaterialXImportResult{};
  auto reject = [&](std::string reason) {
    result.error = std::move(reason);
    return false;
  };

  if (!stage) {
    return reject("no stage");
  }

  const pxr::UsdPrim meshPrim = stage->GetPrimAtPath(meshPath);
  if (!meshPrim.IsValid()) {
    return reject("no prim selected");
  }
  if (!meshPrim.IsA<pxr::UsdGeomMesh>()) {
    return reject(meshPath.GetString() + " is not a mesh (only meshes are supported)");
  }
  if (meshPrim.IsInstanceProxy()) {
    return reject(meshPath.GetString() + " is part of an instance and cannot be edited");
  }

  // A binding on an ancestor marked strongerThanDescendants wins over the mesh's own binding, so the new
  // material would never show up.
  pxr::UsdRelationship previousBindingRel;
  const pxr::UsdShadeMaterial previousMaterial = pxr::UsdShadeMaterialBindingAPI(meshPrim).ComputeBoundMaterial(
      pxr::UsdShadeTokens->allPurpose, &previousBindingRel);
  if (previousMaterial && previousBindingRel && previousBindingRel.GetPrim() != meshPrim &&
      pxr::UsdShadeMaterialBindingAPI::GetMaterialBindingStrength(previousBindingRel) ==
          pxr::UsdShadeTokens->strongerThanDescendants)
  {
    return reject("the material of " + meshPath.GetString() + " is forced by a stronger binding on " +
                  previousBindingRel.GetPrim().GetPath().GetString());
  }

  // usdMtlx translates the document into a layer with the materials under /MaterialX/Materials.
  const pxr::UsdStageRefPtr sourceStage = pxr::UsdStage::Open(mtlxPath);
  if (!sourceStage) {
    return reject("failed to read MaterialX file: " + mtlxPath);
  }

  std::vector<pxr::SdfPath> materials;
  for (const pxr::UsdPrim& prim : sourceStage->Traverse()) {
    if (prim.IsA<pxr::UsdShadeMaterial>()) {
      materials.push_back(prim.GetPath());
    }
  }
  result.materialCount = materials.size();
  if (materials.empty()) {
    return reject("no materials found in " + mtlxPath);
  }

  // Reference the whole root prim that holds the material so its node graphs and shaders come along and
  // the connections between them stay intact.
  const pxr::SdfPath& sourceMaterialPath = materials.front();
  pxr::SdfPath sourceRootPath = sourceMaterialPath;
  while (sourceRootPath.GetParentPath() != pxr::SdfPath::AbsoluteRootPath()) {
    sourceRootPath = sourceRootPath.GetParentPath();
  }

  // Undo history does not roll back a failed change, so remove whatever was created before a failure.
  pxr::SdfPathVector created;
  auto fail = [&](std::string reason) {
    for (auto it = created.rbegin(); it != created.rend(); ++it) {
      stage->RemovePrim(*it);
    }
    return reject(std::move(reason));
  };

  if (!stage->GetPrimAtPath(kWorldPath).IsValid()) {
    const pxr::UsdPrim worldPrim = pxr::UsdGeomXform::Define(stage, kWorldPath).GetPrim();
    if (!worldPrim.IsValid()) {
      return fail("failed to create " + kWorldPath.GetString());
    }
    created.push_back(kWorldPath);
    if (!stage->GetDefaultPrim().IsValid()) {
      stage->SetDefaultPrim(worldPrim);
    }
  }
  const pxr::SdfPath looksPath = kWorldPath.AppendChild(pxr::TfToken("Looks"));
  if (!stage->GetPrimAtPath(looksPath).IsValid()) {
    if (!pxr::UsdGeomScope::Define(stage, looksPath)) {
      return fail("failed to create " + looksPath.GetString());
    }
    created.push_back(looksPath);
  }

  const std::string fileStem = std::filesystem::path(mtlxPath).stem().string();
  const pxr::SdfPath importPath = MakeUniqueChildPath(stage, looksPath, fileStem);
  const pxr::UsdPrim importPrim = stage->DefinePrim(importPath);
  if (!importPrim.IsValid()) {
    return fail("failed to create " + importPath.GetString());
  }
  created.push_back(importPath);
  if (!importPrim.GetReferences().AddReference(MakeReferenceIdentifier(mtlxPath), sourceRootPath)) {
    return fail("failed to reference " + mtlxPath);
  }

  const pxr::SdfPath materialPath = sourceMaterialPath.ReplacePrefix(sourceRootPath, importPath);
  const pxr::UsdShadeMaterial material(stage->GetPrimAtPath(materialPath));
  if (!material) {
    return fail("referenced material not found at " + materialPath.GetString());
  }

  // Bind the mesh and its per-face material subsets, which would otherwise keep their own materials.
  // Validate first so a failure leaves no partial bindings behind.
  const std::vector<pxr::UsdGeomSubset> subsets =
      pxr::UsdShadeMaterialBindingAPI(meshPrim).GetMaterialBindSubsets();
  for (const pxr::UsdGeomSubset& subset : subsets) {
    if (subset.GetPrim().IsInstanceProxy()) {
      return fail(subset.GetPath().GetString() + " is part of an instance and cannot be edited");
    }
  }
  if (!pxr::UsdShadeMaterialBindingAPI::Apply(meshPrim).Bind(material)) {
    return fail("failed to bind " + materialPath.GetString() + " to " + meshPath.GetString());
  }
  for (const pxr::UsdGeomSubset& subset : subsets) {
    if (pxr::UsdShadeMaterialBindingAPI::Apply(subset.GetPrim()).Bind(material)) {
      ++result.reboundSubsets;
    }
  }

  // Drop the material this one replaces if it came from an earlier MaterialX import nothing uses anymore.
  if (previousMaterial) {
    const pxr::SdfPath previousImport = FindMaterialXImportRoot(stage, looksPath, previousMaterial.GetPath());
    if (!previousImport.IsEmpty() && previousImport != importPath && !IsBindingTargetInUse(stage, previousImport) &&
        stage->RemovePrim(previousImport))
    {
      result.removedImport = previousImport;
    }
  }

  result.material = materialPath;
  return true;
}

namespace {

// Drops invalid paths, duplicates and anything already covered by an ancestor in the list.
pxr::SdfPathVector GetRootPrimPaths(const pxr::SdfPathVector& paths)
{
  pxr::SdfPathVector roots;
  for (const pxr::SdfPath& path : paths) {
    if (path.IsEmpty() || !path.IsPrimPath() || path == pxr::SdfPath::AbsoluteRootPath()) {
      continue;
    }
    const bool coveredByAncestor = std::any_of(paths.begin(), paths.end(), [&](const pxr::SdfPath& other) {
      return other != path && !other.IsEmpty() && path.HasPrefix(other);
    });
    if (!coveredByAncestor && std::find(roots.begin(), roots.end(), path) == roots.end()) {
      roots.push_back(path);
    }
  }
  return roots;
}

}  // namespace

size_t DeleteStagePrims(const pxr::UsdStageRefPtr& stage, const pxr::SdfPathVector& paths)
{
  if (stage == nullptr) {
    return 0;
  }

  size_t removed = 0;
  for (const pxr::SdfPath& path : GetRootPrimPaths(paths)) {
    if (!stage->GetPrimAtPath(path).IsValid()) {
      continue;
    }

    stage->RemovePrim(path);

    // Opinions from other layers/references keep the prim alive; deactivate it instead.
    if (pxr::UsdPrim remaining = stage->GetPrimAtPath(path); remaining.IsValid() && remaining.IsActive()) {
      remaining.SetActive(false);
    }

    wolfi::logging::Logger::Log("Delete: removed " + path.GetString());
    ++removed;
  }
  return removed;
}

CopiedPrims CopyStagePrims(const pxr::UsdStageRefPtr& stage, const pxr::SdfPathVector& paths)
{
  CopiedPrims copied;
  if (stage == nullptr) {
    return copied;
  }

  pxr::SdfPathVector roots;
  for (const pxr::SdfPath& path : GetRootPrimPaths(paths)) {
    if (stage->GetPrimAtPath(path).IsValid()) {
      roots.push_back(path);
    }
  }
  if (roots.empty()) {
    return copied;
  }

  // Flatten only the copied prims (plus their ancestors) so the copy carries everything composed into
  // them, including content from references, and keeps working if the originals change or go away.
  // The session layer only holds editor state such as the selection, so it is left out.
  pxr::UsdStageRefPtr masked = pxr::UsdStage::OpenMasked(stage->GetRootLayer(), pxr::UsdStagePopulationMask(roots));
  if (masked == nullptr) {
    return copied;
  }
  copied.layer = masked->Flatten(/*addSourceFileComment=*/false);
  if (copied.layer == nullptr) {
    return copied;
  }
  for (const pxr::SdfPath& path : roots) {
    if (copied.layer->GetPrimAtPath(path)) {
      copied.paths.push_back(path);
    }
  }
  return copied;
}

pxr::SdfPathVector PasteStagePrims(const pxr::UsdStageRefPtr& stage, const CopiedPrims& copied)
{
  pxr::SdfPathVector pasted;
  if (stage == nullptr || copied.layer == nullptr) {
    return pasted;
  }

  const pxr::SdfLayerHandle target = stage->GetEditTarget().GetLayer();
  for (const pxr::SdfPath& source : copied.paths) {
    // Paste next to the original; fall back to /World when its parent no longer exists.
    pxr::SdfPath parent = source.GetParentPath();
    if (parent != pxr::SdfPath::AbsoluteRootPath() && !stage->GetPrimAtPath(parent).IsValid()) {
      parent = kWorldPath;
      if (!stage->GetPrimAtPath(parent).IsValid()) {
        pxr::UsdGeomXform::Define(stage, parent);
      }
    }

    const pxr::SdfPath destination = MakeUniqueChildPath(stage, parent, source.GetName());
    if (parent != pxr::SdfPath::AbsoluteRootPath() && !pxr::SdfCreatePrimInLayer(target, parent)) {
      continue;
    }
    // SdfCopySpec also retargets relationships and connections that point inside the copied prim.
    if (!pxr::SdfCopySpec(copied.layer, source, target, destination)) {
      wolfi::logging::Logger::Warning("Paste: failed to copy " + source.GetString());
      continue;
    }
    wolfi::logging::Logger::Log("Paste: " + source.GetString() + " -> " + destination.GetString());
    pasted.push_back(destination);
  }
  return pasted;
}

}  // namespace wolfi::scene
