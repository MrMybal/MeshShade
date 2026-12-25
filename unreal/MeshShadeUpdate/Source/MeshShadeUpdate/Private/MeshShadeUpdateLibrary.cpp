// SPDX-License-Identifier: GPL-3.0-or-later
#include "MeshShadeUpdateLibrary.h"
#include "Animation/MorphTarget.h"
#include "Animation/Skeleton.h"
#include "AssetCompilingManager.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "MeshDescription.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ReferenceSkeleton.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "SkeletalMeshAttributes.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, MeshShadeUpdate)

namespace
{
// Raw rows shared with MeshShade, in centimetres and little endian.
struct FHeadRow { FVector3f Before, After, Normal; float HasNormal; };
struct FMorphRow { int32 Id; FVector3f Delta; };
struct FRestRow { float Index; float Q[4], T[3]; };
struct FBoneRow { int32 Parent; float Q[4], T[3], S[3]; float CQ[4], CT[3], CS[3]; };
static_assert(sizeof(FHeadRow) == 40 && sizeof(FMorphRow) == 16 && sizeof(FRestRow) == 32 && sizeof(FBoneRow) == 84);

FString Text(const TSharedRef<FJsonObject>& Object)
{
    FString Result;
    FJsonSerializer::Serialize(Object, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Result));
    return Result;
}
FString Fail(const FString& Error)
{
    auto Object = MakeShared<FJsonObject>();
    Object->SetBoolField(TEXT("ok"), false);
    Object->SetStringField(TEXT("error"), Error);
    return Text(Object);
}
template<class Row>
bool Save(const FString& Path, const TArray<Row>& Rows)
{
    return FFileHelper::SaveArrayToFile(TArrayView64<const uint8>(reinterpret_cast<const uint8*>(Rows.GetData()), int64(Rows.Num()) * sizeof(Row)), *Path);
}
template<class Row>
bool Load(const FString& Path, TArray<Row>& Rows)
{
    TArray64<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes, *Path) || Bytes.Num() % sizeof(Row) || Bytes.Num() / int64(sizeof(Row)) > MAX_int32) return false;
    Rows.SetNumUninitialized(int32(Bytes.Num() / sizeof(Row)));
    FMemory::Memcpy(Rows.GetData(), Bytes.GetData(), Bytes.Num());
    return true;
}
// Positions pass through metres in 32 bits. Allow that rounding and nothing more.
bool SamePlace(const FVector3f& A, const FVector3f& B)
{
    for (int32 K = 0; K < 3; ++K) if (!(FMath::Abs(A[K] - B[K]) <= FMath::Max(2.e-5f, 3.e-7f * FMath::Abs(B[K])))) return false;
    return true;
}
uint32 WeightsCrc(const FMeshDescription& Desc)
{
    uint32 Crc = 0;
    const FSkeletalMeshConstAttributes Attr(Desc);
    const auto Weights = Attr.GetVertexSkinWeights();
    for (const FVertexID V : Desc.Vertices().GetElementIDs())
        for (const UE::AnimationCore::FBoneWeight W : Weights.Get(V))
        {
            const uint32 Row[2] = {uint32(W.GetBoneIndex()), uint32(W.GetRawWeight())};
            Crc = FCrc::MemCrc32(Row, sizeof(Row), Crc);
        }
    return Crc;
}
FMeshDescription* Description(USkeletalMesh* Mesh)
{
    FAssetCompilingManager::Get().FinishAllCompilation();
    return Mesh->GetMeshDescription(0);
}

// MSF1 version 5: positions in metres, triangles, then tagged blocks.
class FSurfaceWriter
{
public:
    explicit FSurfaceWriter(const FString& Path) : File(IFileManager::Get().CreateFileWriter(*Path)) {}
    bool IsOpen() const { return File.IsValid(); }
    template<class T> void Value(T V) { File->Serialize(&V, sizeof(V)); }
    template<class T> void Rows(const TArray<T>& V) { File->Serialize(const_cast<T*>(V.GetData()), int64(V.Num()) * sizeof(T)); }
    void Block(const char* Tag, TFunctionRef<void()> Write)
    {
        File->Serialize(const_cast<char*>(Tag), 4);
        const int64 Start = File->Tell();
        Value(uint64(0));
        Write();
        const int64 End = File->Tell();
        File->Seek(Start);
        Value(uint64(End - Start - 8));
        File->Seek(End);
    }
    bool Close() { return File->Close() && !File->IsError(); }

private:
    TUniquePtr<FArchive> File;
};
}

FString UMeshShadeUpdateLibrary::ReadMesh(USkeletalMesh* Mesh, const FString& Folder)
{
    if (!Mesh) return Fail(TEXT("No skeletal mesh"));
    FMeshDescription* Desc = Description(Mesh);
    if (!Desc) return Fail(TEXT("This mesh has no editable LOD 0"));
    FSkeletalMeshAttributes Attr(*Desc);
    const FString Morphs = Folder / TEXT("Morphs");
    if (!IFileManager::Get().MakeDirectory(*Morphs, true)) return Fail(TEXT("Cannot create ") + Morphs);

    const auto P = Attr.GetVertexPositions();
    TMap<FVertexID, int32> Map;
    TArray<FVector3f> Points, Metres, Normals;
    TArray<FVector2f> UV;
    Map.Reserve(Desc->Vertices().Num());
    for (const FVertexID V : Desc->Vertices().GetElementIDs())
    {
        Map.Add(V, Points.Add(P[V]));
        Metres.Add(P[V] * .01f);
    }
    UV.Init(FVector2f::ZeroVector, Points.Num());
    Normals.Init(FVector3f::ZeroVector, Points.Num());
    const auto CornerUV = Attr.GetVertexInstanceUVs();
    const auto CornerNormal = Attr.GetVertexInstanceNormals();
    for (const FVertexInstanceID I : Desc->VertexInstances().GetElementIDs())
    {
        const int32 Id = Map[Desc->GetVertexInstanceVertex(I)];
        UV[Id] = CornerUV.Get(I, 0);
        Normals[Id] = CornerNormal[I];
    }
    TArray<int32> Faces, Groups;
    for (const FTriangleID T : Desc->Triangles().GetElementIDs())
    {
        for (const FVertexID V : Desc->GetTriangleVertices(T)) Faces.Add(Map[V]);
        Groups.Add(Desc->GetTrianglePolygonGroup(T).GetValue());
    }

    const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
    const int32 BoneCount = Ref.GetRawBoneNum();
    TArray<FTransform> Full;
    TArray<FBoneRow> Bones;
    FString Names;
    for (int32 I = 0; I < BoneCount; ++I)
    {
        const int32 Up = Ref.GetRawParentIndex(I);
        const FTransform L = Ref.GetRawRefBonePose()[I];
        const FTransform C = Full.Add_GetRef(Up < 0 ? L : L * Full[Up]);
        const FQuat4f Q(L.GetRotation()), K(C.GetRotation());
        const FVector3f T(L.GetTranslation()), S(L.GetScale3D()), V(C.GetTranslation()), Z(C.GetScale3D());
        Bones.Add({Up, {Q.X, Q.Y, Q.Z, Q.W}, {T.X, T.Y, T.Z}, {S.X, S.Y, S.Z}, {K.X, K.Y, K.Z, K.W}, {V.X, V.Y, V.Z}, {Z.X, Z.Y, Z.Z}});
        Names += Ref.GetRawRefBoneInfo()[I].Name.ToString() + TEXT("\n");
    }
    TArray<int32> Joints;
    TArray<float> Weights;
    TArray<uint8> Used;
    struct FInfluence { uint32 Bone; float Weight; };
    TArray<FInfluence> Influences;
    int32 Most = 0;
    const auto Skin = Attr.GetVertexSkinWeights();
    for (const FVertexID V : Desc->Vertices().GetElementIDs())
    {
        // The largest influences come first.
        const auto Row = Skin.Get(V);
        const int32 Count = FMath::Min(8, Row.Num());
        Most = FMath::Max(Most, Row.Num());
        float Sum = 0;
        for (int32 J = 0; J < 8; ++J)
        {
            Joints.Add(J < Count ? int32(Row[J].GetBoneIndex()) : 0);
            Weights.Add(J < Count ? Row[J].GetWeight() : 0.f);
            Sum += Weights.Last();
        }
        uint8 Kept = 0;
        for (int32 J = 0; J < Count; ++J) if (const float W = Row[J].GetWeight(); W > 0)
        {
            Influences.Add({uint32(Row[J].GetBoneIndex()) + 1, W / Sum});
            ++Kept;
        }
        Used.Add(Kept);
    }

    if (!Save(Folder / TEXT("xyz.f32"), Points) || !Save(Folder / TEXT("tri.i32"), Faces) || !Save(Folder / TEXT("uv.f32"), UV) ||
        !Save(Folder / TEXT("norm.f32"), Normals) || !Save(Folder / TEXT("group.i32"), Groups) || !Save(Folder / TEXT("bones.bin"), Bones) ||
        !Save(Folder / TEXT("joints.i32"), Joints) || !Save(Folder / TEXT("weights.f32"), Weights) ||
        !FFileHelper::SaveStringToFile(Names, *(Folder / TEXT("bones.txt")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        return Fail(TEXT("Cannot write in ") + Folder);

    FSurfaceWriter Surface(Folder / TEXT("surface.msf"));
    if (!Surface.IsOpen()) return Fail(TEXT("Cannot write surface.msf"));
    for (const uint32 V : {0x3146534du, 5u, uint32(Points.Num()), uint32(Faces.Num() / 3)}) Surface.Value(V);
    Surface.Rows(Metres);
    Surface.Rows(Faces);
    Surface.Block("UV0 ", [&] { Surface.Rows(UV); });
    Surface.Block("NORM", [&] { Surface.Rows(Normals); });
    if (BoneCount)
    {
        // MeshShade numbers bones from 1. A bone points to its first child.
        TArray<TSharedPtr<FJsonValue>> List;
        const auto Point = [](const FVector& V) {
            return TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z)};
        };
        for (int32 I = 0; I < BoneCount; ++I)
        {
            const FVector Head = Full[I].GetTranslation() * .01;
            FVector Tail = Head + FVector(0, 0, .01);
            for (int32 J = I + 1; J < BoneCount; ++J) if (Bones[J].Parent == I && FVector::Dist(Full[J].GetTranslation() * .01, Head) > .001)
            {
                Tail = Full[J].GetTranslation() * .01;
                break;
            }
            auto Bone = MakeShared<FJsonObject>();
            Bone->SetNumberField(TEXT("bone"), I + 1);
            Bone->SetNumberField(TEXT("parent"), Bones[I].Parent + 1);
            Bone->SetStringField(TEXT("name"), Ref.GetRawRefBoneInfo()[I].Name.ToString().Left(63));
            Bone->SetArrayField(TEXT("head"), Point(Head));
            Bone->SetArrayField(TEXT("tail"), Point(Tail));
            List.Add(MakeShared<FJsonValueObject>(Bone));
        }
        auto Rig = MakeShared<FJsonObject>();
        Rig->SetArrayField(TEXT("bones"), List);
        Rig->SetNumberField(TEXT("max_influences"), 8);
        const FTCHARToUTF8 Json(*Text(Rig));
        Surface.Block("SKIN", [&] {
            TArray<uint8> Letters(reinterpret_cast<const uint8*>(Json.Get()), Json.Length());
            Surface.Value(uint32(Letters.Num()));
            Surface.Rows(Letters);
            Surface.Value(uint64(Used.Num()));
            Surface.Value(uint64(Influences.Num()));
            Surface.Rows(Used);
            Surface.Rows(Influences);
        });
    }
    if (!Surface.Close()) return Fail(TEXT("Cannot write surface.msf"));

    int32 Targets = 0;
    for (const FName Key : Attr.GetMorphTargetNames())
    {
        const auto D = Attr.GetVertexMorphPositionDelta(Key);
        if (!D.IsValid()) continue;
        TArray<FMorphRow> Rows;
        int32 I = 0;
        for (const FVertexID V : Desc->Vertices().GetElementIDs())
        {
            if (const FVector3f Delta = D[V]; !Delta.IsNearlyZero(1.e-7f)) Rows.Add({I, Delta});
            ++I;
        }
        if (!Save(Morphs / (Key.ToString() + TEXT(".morph")), Rows)) return Fail(TEXT("Cannot write the target ") + Key.ToString());
        ++Targets;
    }
    auto Report = MakeShared<FJsonObject>();
    Report->SetBoolField(TEXT("ok"), true);
    Report->SetNumberField(TEXT("vertices"), Points.Num());
    Report->SetNumberField(TEXT("triangles"), Groups.Num());
    Report->SetNumberField(TEXT("morphs"), Targets);
    Report->SetNumberField(TEXT("bones"), BoneCount);
    Report->SetNumberField(TEXT("most_influences"), Most);
    Report->SetNumberField(TEXT("weights_crc"), WeightsCrc(*Desc));
    Report->SetNumberField(TEXT("materials"), Mesh->GetMaterials().Num());
    return Text(Report);
}

FString UMeshShadeUpdateLibrary::UpdateMesh(USkeletalMesh* Mesh, const FString& Folder, bool bApply, float MaxMoveCm, float MaxMorphCm)
{
    if (!Mesh) return Fail(TEXT("No skeletal mesh"));
    FMeshDescription* Desc = Description(Mesh);
    if (!Desc) return Fail(TEXT("This mesh has no editable LOD 0"));
    FSkeletalMeshAttributes Attr(*Desc);
    auto P = Attr.GetVertexPositions();
    TArray<FVertexID> Ids;
    TMap<FVertexID, int32> Map;
    Map.Reserve(Desc->Vertices().Num());
    for (const FVertexID V : Desc->Vertices().GetElementIDs()) Map.Add(V, Ids.Add(V));

    // Read and check every file before touching the mesh.
    if (!FPaths::FileExists(Folder / TEXT("update.json"))) return Fail(TEXT("update.json is missing. The export did not finish"));
    TArray<FHeadRow> Head;
    TArray<uint8> Zone;
    if (!Load(Folder / TEXT("head.f32"), Head) || !Load(Folder / TEXT("zone.u8"), Zone)) return Fail(TEXT("head.f32 or zone.u8 is missing"));
    if (Head.Num() != Ids.Num() || Zone.Num() != Ids.Num())
        return Fail(FString::Printf(TEXT("The files hold %d vertices and this mesh %d"), Head.Num(), Ids.Num()));
    float Most = 0;
    int32 Moved = 0;
    for (int32 I = 0; I < Ids.Num(); ++I)
    {
        const auto& R = Head[I];
        if (!SamePlace(R.Before, P[Ids[I]])) return Fail(FString::Printf(TEXT("Vertex %d is elsewhere in this mesh. Read it again before the edit"), I));
        const float Move = (R.After - R.Before).Size();
        if (R.After.ContainsNaN() || !(Move <= MaxMoveCm)) return Fail(FString::Printf(TEXT("Vertex %d moves by %.2f cm"), I, Move));
        if (R.HasNormal > 0 && !R.Normal.IsNormalized()) return Fail(FString::Printf(TEXT("Vertex %d has an invalid normal"), I));
        Most = FMath::Max(Most, Move);
        Moved += R.Before != R.After;
    }
    const TArray<FName> Known = Attr.GetMorphTargetNames();
    TMap<FName, TArray<FMorphRow>> Targets;
    TArray<FString> Files;
    IFileManager::Get().FindFiles(Files, *(Folder / TEXT("*.morph")), true, false);
    float MostMorph = 0;
    for (const FString& File : Files)
    {
        const FName Key(*FPaths::GetBaseFilename(File));
        if (!Known.Contains(Key)) return Fail(TEXT("This mesh has no morph target named ") + Key.ToString());
        TArray<FMorphRow>& Rows = Targets.Add(Key);
        if (!Load(Folder / File, Rows)) return Fail(TEXT("Cannot read ") + File);
        for (const auto& R : Rows)
        {
            if (!Ids.IsValidIndex(R.Id) || !Zone[R.Id]) return Fail(FString::Printf(TEXT("%s moves vertex %d outside the zone"), *File, R.Id));
            const float Size = R.Delta.Size();
            if (R.Delta.ContainsNaN() || !(Size <= MaxMorphCm)) return Fail(FString::Printf(TEXT("%s moves vertex %d by %.2f cm"), *File, R.Id, Size));
            MostMorph = FMath::Max(MostMorph, Size);
        }
    }
    TArray<FRestRow> Pose;
    const FString PoseFile = Folder / TEXT("bones.f32");
    const int32 BoneCount = Mesh->GetRefSkeleton().GetRawBoneNum();
    if (FPaths::FileExists(PoseFile))
    {
        if (!Load(PoseFile, Pose)) return Fail(TEXT("Cannot read bones.f32"));
        for (const auto& R : Pose)
        {
            const FQuat Q(R.Q[0], R.Q[1], R.Q[2], R.Q[3]);
            const int32 I = FMath::RoundToInt32(R.Index);
            if (I < 0 || I >= BoneCount || !Q.IsNormalized() || !FMath::IsFinite(R.T[0]) || !FMath::IsFinite(R.T[1]) || !FMath::IsFinite(R.T[2]))
                return Fail(FString::Printf(TEXT("bones.f32 holds an invalid bone %d"), I));
        }
        if (Pose.Num() && !Mesh->GetSkeleton()) return Fail(TEXT("This mesh has no skeleton"));
    }
    const uint32 Weights = WeightsCrc(*Desc);
    auto Report = MakeShared<FJsonObject>();
    Report->SetBoolField(TEXT("ok"), true);
    Report->SetBoolField(TEXT("applied"), false);
    Report->SetNumberField(TEXT("vertices"), Ids.Num());
    Report->SetNumberField(TEXT("moved"), Moved);
    Report->SetNumberField(TEXT("max_move_cm"), Most);
    Report->SetNumberField(TEXT("morphs"), Targets.Num());
    Report->SetNumberField(TEXT("max_morph_cm"), MostMorph);
    Report->SetNumberField(TEXT("moved_bones"), Pose.Num());
    Report->SetNumberField(TEXT("bones"), BoneCount);
    Report->SetNumberField(TEXT("weights_crc"), Weights);
    // Levels generated from this one follow it. Imported levels keep their old shape.
    int32 Imported = 0;
    for (int32 L = 1; L < Mesh->GetLODNum(); ++L) Imported += Mesh->HasMeshDescription(L) && !Mesh->IsReductionActive(L);
    if (Imported) Report->SetNumberField(TEXT("other_imported_lods"), Imported);
    if (!bApply) return Text(Report);

    auto N = Attr.GetVertexInstanceNormals();
    auto T = Attr.GetVertexInstanceTangents();
    for (const FVertexInstanceID I : Desc->VertexInstances().GetElementIDs())
    {
        const auto& R = Head[Map[Desc->GetVertexInstanceVertex(I)]];
        if (R.HasNormal <= 0) continue;
        const FVector3f Tangent = T[I], Normal = FMath::Lerp(FVector3f(N[I]), R.Normal, FMath::Min(R.HasNormal, 1.f)).GetSafeNormal();
        if (Normal.IsZero()) continue;
        N[I] = Normal;
        T[I] = (Tangent - Normal * (Tangent | Normal)).GetSafeNormal();
    }
    for (int32 I = 0; I < Ids.Num(); ++I) if (Head[I].Before != Head[I].After) P[Ids[I]] = Head[I].After;
    int32 Outside = 0;
    for (const auto& Target : Targets)
    {
        if (Attr.HasMorphTargetNormalsAttribute(Target.Key))
        {
            // Imported normals belong to the old shape. The build computes new ones when there are none.
            TArray<FVector3f> Kept;
            const auto Old = Attr.GetVertexMorphPositionDelta(Target.Key);
            for (const FVertexID V : Ids) Kept.Add(Old[V]);
            Attr.UnregisterMorphTargetAttribute(Target.Key);
            Attr.RegisterMorphTargetAttribute(Target.Key, false);
            auto New = Attr.GetVertexMorphPositionDelta(Target.Key);
            for (int32 I = 0; I < Ids.Num(); ++I) New[Ids[I]] = Kept[I];
        }
        auto D = Attr.GetVertexMorphPositionDelta(Target.Key);
        for (int32 I = 0; I < Ids.Num(); ++I)
        {
            if (Zone[I]) D[Ids[I]] = FVector3f::ZeroVector;
            else Outside += !D[Ids[I]].IsNearlyZero(1.e-7f);
        }
        for (const auto& R : Target.Value) D[Ids[R.Id]] = R.Delta;
    }
    USkeleton* Rig = Mesh->GetSkeleton();
    if (Pose.Num())
    {
        FReferenceSkeletonModifier Modifier(Mesh->GetRefSkeleton(), Rig);
        for (const auto& R : Pose)
        {
            const int32 I = FMath::RoundToInt32(R.Index);
            Modifier.UpdateRefPoseTransform(I, FTransform(FQuat(R.Q[0], R.Q[1], R.Q[2], R.Q[3]).GetNormalized(), FVector(R.T[0], R.T[1], R.T[2]),
                                                          Mesh->GetRefSkeleton().GetRawRefBonePose()[I].GetScale3D()));
        }
    }
    if (Pose.Num())
    {
        Mesh->GetRefBasesInvMatrix().Empty();
        Mesh->CalculateInvRefMatrices();
    }
    if (!Mesh->CommitMeshDescription(0)) return Fail(TEXT("Unreal refused the new mesh. Reload it without saving"));
    Mesh->PostEditChange();
    if (Pose.Num())
    {
        Rig->UpdateReferencePoseFromMesh(Mesh);
        Rig->MarkPackageDirty();
    }
    Mesh->MarkPackageDirty();

    // Read the result back.
    Desc = Description(Mesh);
    if (!Desc || Desc->Vertices().Num() != Head.Num()) return Fail(TEXT("The number of vertices changed. Reload the mesh without saving"));
    const FSkeletalMeshConstAttributes Now(*Desc);
    const auto Positions = Now.GetVertexPositions();
    float Gap = 0, MorphGap = 0;
    Ids.Reset();
    for (const FVertexID V : Desc->Vertices().GetElementIDs())
    {
        const int32 I = Ids.Add(V);
        Gap = FMath::Max(Gap, (Positions[V] - Head[I].After).Size());
    }
    for (const auto& Target : Targets)
    {
        const auto D = Now.GetVertexMorphPositionDelta(Target.Key);
        if (!D.IsValid()) return Fail(TEXT("A morph target disappeared: ") + Target.Key.ToString() + TEXT(". Reload the mesh without saving"));
        for (const auto& R : Target.Value) MorphGap = FMath::Max(MorphGap, (D[Ids[R.Id]] - R.Delta).Size());
    }
    const uint32 NewWeights = WeightsCrc(*Desc);
    if (Mesh->GetRefSkeleton().GetRawBoneNum() != BoneCount || NewWeights != Weights)
        return Fail(TEXT("The bones or the skin weights changed. Reload the mesh without saving"));
    Report->SetBoolField(TEXT("applied"), true);
    Report->SetNumberField(TEXT("position_gap_mm"), 10 * Gap);
    Report->SetNumberField(TEXT("morph_gap_mm"), 10 * MorphGap);
    Report->SetNumberField(TEXT("kept_outside_zone"), Outside);
    return Text(Report);
}
