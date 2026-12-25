// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Kismet/BlueprintFunctionLibrary.h"
#include "MeshShadeUpdateLibrary.generated.h"

class USkeletalMesh;

/** Both functions answer a JSON text with ok, then an error or figures. Vertices are numbered in the order of the mesh description. */
UCLASS()
class MESHSHADEUPDATE_API UMeshShadeUpdateLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    /** Write LOD 0 for MeshShade: surface, raw arrays, bones, weights and one file per morph target. Changes nothing. */
    UFUNCTION(BlueprintCallable, Category = "MeshShade")
    static FString ReadMesh(USkeletalMesh* Mesh, const FString& Folder);

    /** Check a folder made by mesh.export_unreal_update against LOD 0, then write it when bApply is true. Nothing is written after a failed check. */
    UFUNCTION(BlueprintCallable, Category = "MeshShade")
    static FString UpdateMesh(USkeletalMesh* Mesh, const FString& Folder, bool bApply, float MaxMoveCm = 12.f, float MaxMorphCm = 8.f);
};
