// Copyright 2020, Roberto De Ioris.

#pragma once

#include "CoreMinimal.h"
#include "Exporters/Exporter.h"
#include "Dom/JsonObject.h"
#include "Animation/Skeleton.h"
#include "SkeletonExporterGLTF.generated.h"

class FglTFExportContext
{
public:
	FglTFExportContext();
	virtual ~FglTFExportContext() {};


class FglTFExportContextSkeleton : public FglTFExportContext
{
public:
	void GenerateSkeleton(USkeleton* Skeleton);
protected:
	void GetSkeletonBoneChildren(const FReferenceSkeleton& SkeletonRef, const int32 ParentBoneIndex, TArray<int32>& BoneChildrenIndices);
	FMatrix BuildBoneFullMatrix(const FReferenceSkeleton& SkeletonRef, const int32 ParentBoneIndex);
};

/**
 * 
 */
UCLASS()
class GLTFRUNTIMEEDITOR_API USkeletonExporterGLTF : public UExporter
{
	GENERATED_UCLASS_BODY()
	
public:
	virtual bool ExportText(const FExportObjectInnerContext* Context, UObject* Object, const TCHAR* Type, FOutputDevice& Ar, FFeedbackContext* Warn, uint32 PortFlags) override;
};
