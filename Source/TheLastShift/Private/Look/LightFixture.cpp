// SPDX-License-Identifier: MIT

#include "Look/LightFixture.h"

#include "Components/LightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Light.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Run/TheLastShiftSettings.h"
#include "Time/TimeStateSubsystem.h"
#include "UObject/ConstructorHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LightFixture)

ALightFixture::ALightFixture()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	// After every device, the time state and the hall have ticked: the plate shows what its light is this frame.
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	SetRootComponent(Root);

	const auto Setup = [this](const TCHAR* Name)
	{
		UStaticMeshComponent* C = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		C->SetupAttachment(Root);
		C->SetMobility(EComponentMobility::Movable);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCollisionResponseToAllChannels(ECR_Ignore);
		C->SetGenerateOverlapEvents(false);
		C->SetCanEverAffectNavigation(false);
		return C;
	};
	// The body: ordinary geometry (a scan sees it, the flashlight lights it); the mesh's own slot gives its family.
	Body = Setup(TEXT("Body"));
	// The plate: light, not a surface. Never in a scan's capture, no shadow, no custom depth, no lighting of anything.
	Plate = Setup(TEXT("Plate"));
	Plate->SetCastShadow(false);
	Plate->bHiddenInSceneCapture = true;
	Plate->SetRenderCustomDepth(false);
	Plate->bAffectDistanceFieldLighting = false;
	Plate->bAffectDynamicIndirectLighting = false;
	Plate->SetVisibility(false);
	// The drop post of a hanging panel: geometry like the body (a scan sees it), from the panel's top up to the ceiling.
	Post = Setup(TEXT("Post"));
	Post->SetVisibility(false);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Bar(TEXT("/Game/TheLastShift/Art/Kit/SM_LampBar.SM_LampBar"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> BarGlow(TEXT("/Game/TheLastShift/Art/Kit/SM_LampBarGlow.SM_LampBarGlow"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Panel(TEXT("/Game/TheLastShift/Art/Kit/SM_LampPanel.SM_LampPanel"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> PanelGlow(TEXT("/Game/TheLastShift/Art/Kit/SM_LampPanelGlow.SM_LampPanelGlow"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Wall(TEXT("/Game/TheLastShift/Art/Kit/SM_LampWall.SM_LampWall"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> WallGlow(TEXT("/Game/TheLastShift/Art/Kit/SM_LampWallGlow.SM_LampWallGlow"));
	BarMesh = Bar.Succeeded() ? Bar.Object : nullptr;
	BarPlateMesh = BarGlow.Succeeded() ? BarGlow.Object : nullptr;
	PanelMesh = Panel.Succeeded() ? Panel.Object : nullptr;
	PanelPlateMesh = PanelGlow.Succeeded() ? PanelGlow.Object : nullptr;
	WallMesh = Wall.Succeeded() ? Wall.Object : nullptr;
	WallPlateMesh = WallGlow.Succeeded() ? WallGlow.Object : nullptr;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CornerPost(TEXT("/Game/TheLastShift/Art/Kit/SM_KitCornerPost.SM_KitCornerPost"));
	PostMesh = CornerPost.Succeeded() ? CornerPost.Object : nullptr;
	ApplyMeshes();
}

UStaticMesh* ALightFixture::GetBodyMeshOf(ELightFixtureKind InKind)
{
	const ALightFixture* D = GetDefault<ALightFixture>();
	switch (InKind)
	{
	case ELightFixtureKind::Panel: return D->PanelMesh;
	case ELightFixtureKind::Wall: return D->WallMesh;
	default: return D->BarMesh;
	}
}

UStaticMesh* ALightFixture::GetPlateMeshOf(ELightFixtureKind InKind)
{
	const ALightFixture* D = GetDefault<ALightFixture>();
	switch (InKind)
	{
	case ELightFixtureKind::Panel: return D->PanelPlateMesh;
	case ELightFixtureKind::Wall: return D->WallPlateMesh;
	default: return D->BarPlateMesh;
	}
}

FVector ALightFixture::GetLocalPlateNormal(ELightFixtureKind InKind)
{
	// The plates' own faces: the bar's and the panel's face straight down; the wall light's face out of the wall and down,
	// 42 degrees from straight down (the modelling session's SM_LampWallGlow).
	return InKind == ELightFixtureKind::Wall ? FVector(0.66, 0.0, -0.75).GetSafeNormal() : FVector(0.0, 0.0, -1.0);
}

void ALightFixture::ApplyMeshes()
{
	if (Body)
	{
		Body->SetStaticMesh(Kind == ELightFixtureKind::Panel ? PanelMesh : (Kind == ELightFixtureKind::Wall ? WallMesh : BarMesh));
	}
	if (Plate)
	{
		Plate->SetStaticMesh(Kind == ELightFixtureKind::Panel ? PanelPlateMesh : (Kind == ELightFixtureKind::Wall ? WallPlateMesh : BarPlateMesh));
	}
	if (Post)
	{
		// SM_KitCornerPost (pivot at its base centre, along +Z) scaled along its length only, standing on the panel's top.
		const bool bHanging = PostLength > 0.f && PostMesh;
		Post->SetStaticMesh(bHanging ? PostMesh.Get() : nullptr);
		const float MeshHeight = PostMesh ? FMath::Max(1.f, static_cast<float>(PostMesh->GetBoundingBox().GetSize().Z)) : 100.f;
		Post->SetRelativeLocation(FVector::ZeroVector);
		Post->SetRelativeScale3D(FVector(1.f, 1.f, FMath::Max(PostLength, 1.f) / MeshHeight));
		Post->SetVisibility(bHanging);
	}
}

UStaticMesh* ALightFixture::GetPostMesh()
{
	return GetDefault<ALightFixture>()->PostMesh;
}

void ALightFixture::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	ApplyMeshes();
}

void ALightFixture::SetKind(ELightFixtureKind InKind)
{
	Kind = InKind;
	ApplyMeshes();
	PlateMid = nullptr;
	UpdatePlate();
}

void ALightFixture::SetLight(ALight* InLight)
{
	Light = InLight;
	BaseIntensity = -1.f;
	SetActorTickEnabled(Light != nullptr);
	UpdatePlate();
}

FVector ALightFixture::GetPlateCentre() const
{
	const UStaticMesh* Mesh = Plate ? Plate->GetStaticMesh() : nullptr;
	const FVector Local = Mesh ? Mesh->GetBoundingBox().GetCenter() : FVector::ZeroVector;
	return GetActorTransform().TransformPosition(Local);
}

FVector ALightFixture::GetPlateNormal() const
{
	return GetActorTransform().TransformVectorNoScale(GetLocalPlateNormal(Kind)).GetSafeNormal();
}

void ALightFixture::BeginPlay()
{
	Super::BeginPlay();
	if (UWorld* World = GetWorld())
	{
		TimeState = World->GetSubsystem<UTimeStateSubsystem>();
	}
	ApplyMeshes();
	// A dead fixture never lights: it needs no tick. A fixture given a light later (the area's) starts ticking then.
	SetActorTickEnabled(Light != nullptr);
	UpdatePlate();
}

void ALightFixture::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UpdatePlate();
}

void ALightFixture::UpdatePlate()
{
	if (!Plate)
	{
		return;
	}
	const ULightComponent* Component = Light ? Light->GetLightComponent() : nullptr;
	const bool bStopped = TimeState && TimeState->IsStopped();
	const bool bLightOn = Component && Component->IsVisible() && !Light->IsHidden() && Component->Intensity > 0.f;
	bool bShow = false;
	if (!bPlateHiddenForTest)
	{
		bShow = bShownWhileStoppedForTest ? Component != nullptr && (bStopped || bLightOn) : (bLightOn && !bStopped);
	}
	if (bShow && Component)
	{
		if (BaseIntensity <= 0.f)
		{
			BaseIntensity = Component->Intensity;
		}
		// The light's hue at full value: the plate's colour; its level the settings', times the share of the light's intensity.
		FLinearColor Colour = Component->GetLightColor();
		if (Component->bUseTemperature)
		{
			Colour *= FLinearColor::MakeFromColorTemperature(Component->Temperature);
		}
		const float Peak = FMath::Max3(Colour.R, Colour.G, Colour.B);
		Colour = Peak > KINDA_SMALL_NUMBER ? Colour / Peak : FLinearColor::White;
		Colour.A = 1.f;
		const float Share = BaseIntensity > 0.f ? FMath::Clamp(Component->Intensity / BaseIntensity, 0.f, 1.f) : 1.f;
		const float Level = UTheLastShiftSettings::GetLampGlowLevel() * Share;
		if (!PlateMid)
		{
			UMaterialInterface* Base = Plate->GetMaterial(0);
			PlateMid = Base ? UMaterialInstanceDynamic::Create(Base, this) : nullptr;
			if (PlateMid)
			{
				Plate->SetMaterial(0, PlateMid);
			}
			PlateLevel = -1.f;
		}
		if (PlateMid && (!Colour.Equals(PlateColour, 1.e-4f) || !FMath::IsNearlyEqual(Level, PlateLevel, 1.e-4f)))
		{
			PlateMid->SetVectorParameterValue(TEXT("Colour"), Colour);
			PlateMid->SetScalarParameterValue(TEXT("Level"), Level);
		}
		PlateColour = Colour;
		PlateLevel = Level;
	}
	if (bShow != bLit || Plate->IsVisible() != bShow)
	{
		Plate->SetVisibility(bShow);
	}
	bLit = bShow;
}
