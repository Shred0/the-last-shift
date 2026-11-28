// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "LightFixture.generated.h"

class ALight;
class UMaterialInstanceDynamic;
class UStaticMesh;
class UStaticMeshComponent;
class UTimeStateSubsystem;

/** The three fixtures (Brief 38): the bar along a corridor's ceiling, the panel on a room's, the wall light where the ceiling is too high. */
UENUM(BlueprintType)
enum class ELightFixtureKind : uint8
{
	Bar,
	Panel,
	Wall
};

/**
 * Brief 38: a light fixture, a body and its lit plate. The one class that owns a fixture's lit plate and what shows and
 * hides it: nothing else switches a plate.
 *
 * - The body (SM_LampBar, SM_LampPanel, SM_LampWall by Kind, MI_Surface_Accent on the mesh's own slot): ordinary geometry,
 *   in the tint of the structure it hangs in; a scan shows it as it shows any geometry. No collision, no navigation.
 * - The lit plate (SM_LampBarGlow, SM_LampPanelGlow, SM_LampWallGlow; MI_LampGlow, an instance of M_LampGlow: unlit,
 *   emissive, one colour and one level) is light, not surface: it shows only while its light is on and time is Normal,
 *   follows its light at once (on with it, off with it, read every frame after everything else has ticked), and is
 *   hidden while Stopped, never in a scan's capture, casting no shadow and lighting nothing. Its colour is its light's
 *   (the hue, at full value); its level is LampGlow.Level of UTheLastShiftSettings, times the share of its light's
 *   intensity the light has now (the battery's hall dims its lights in the Open aftermath, and the plate with them).
 * - A fixture with no light (Light empty), or whose light is off, is the body alone: a dead fixture.
 *
 * The hand-built maps place fixtures as level actors (tls.Lamp.Place); the area generator spawns one at each light of a
 * group of lights under a ceiling. The areas' dead fixtures along the ceilings are dressing (the structure graph's
 * instances of the same bodies), not actors of this class.
 */
UCLASS()
class THELASTSHIFT_API ALightFixture : public AActor
{
	GENERATED_BODY()

public:
	ALightFixture();

	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void Tick(float DeltaSeconds) override;

	/** Which fixture: its body and its plate. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Fixture")
	ELightFixtureKind Kind = ELightFixtureKind::Bar;

	/** The light this fixture stands for. Empty: a dead fixture, the body alone. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Fixture")
	TObjectPtr<ALight> Light;

	/** Where tls.Lamp.Place found Light before it moved it to this fixture's face (a record for the report and a rebuild). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Fixture")
	FVector LightPlacedFrom = FVector::ZeroVector;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Fixture")
	bool bLightMoved = false;

	/**
	 * A hanging panel's drop post (Brief 38's follow-up): SM_KitCornerPost scaled along its length, vertical, from the panel's
	 * top (the fixture's pivot) up to the ceiling's underside, cm. 0: no post, the fixture is on its surface. Geometry like the
	 * body: a scan sees it; no collision, no navigation.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Fixture", meta = (ClampMin = "0.0", ClampMax = "600.0", Units = "cm"))
	float PostLength = 0.f;

	/** Gives the fixture its light (null: dead). The plate follows it from this frame on. */
	UFUNCTION(BlueprintCallable, Category = "Fixture")
	void SetLight(ALight* InLight);

	/** Changes the kind and its meshes. */
	UFUNCTION(BlueprintCallable, Category = "Fixture")
	void SetKind(ELightFixtureKind InKind);

	/** The plate is shown now. */
	UFUNCTION(BlueprintPure, Category = "Fixture")
	bool IsLit() const { return bLit; }

	/** The plate's level now (LampGlow.Level times the share of its light's intensity; 0 while not lit). */
	UFUNCTION(BlueprintPure, Category = "Fixture")
	float GetPlateLevel() const { return bLit ? PlateLevel : 0.f; }

	UStaticMeshComponent* GetBody() const { return Body; }
	UStaticMeshComponent* GetPlate() const { return Plate; }
	UStaticMeshComponent* GetPost() const { return Post; }

	/** The drop post's mesh (SM_KitCornerPost, this class's default). */
	static UStaticMesh* GetPostMesh();

	/** The plate's centre and the way its lit face faces, in world space. */
	FVector GetPlateCentre() const;
	FVector GetPlateNormal() const;

	/** The meshes of a kind (this class's defaults), and the way its plate faces in the fixture's own space. */
	static UStaticMesh* GetBodyMeshOf(ELightFixtureKind InKind);
	static UStaticMesh* GetPlateMeshOf(ELightFixtureKind InKind);
	static FVector GetLocalPlateNormal(ELightFixtureKind InKind);

	/** Test only: the plate shown while Stopped too when the fixture has a light (to prove a scan does not capture it), or hidden in every state. */
	void SetShownWhileStoppedForTest(bool bShown) { bShownWhileStoppedForTest = bShown; UpdatePlate(); }
	void SetPlateHiddenForTest(bool bInHidden) { bPlateHiddenForTest = bInHidden; UpdatePlate(); }

	/** Reads the light and the time state now and shows or hides the plate. */
	void UpdatePlate();

protected:
	virtual void BeginPlay() override;

private:
	void ApplyMeshes();

	UPROPERTY(VisibleAnywhere, Category = "Fixture")
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(VisibleAnywhere, Category = "Fixture")
	TObjectPtr<UStaticMeshComponent> Body;

	UPROPERTY(VisibleAnywhere, Category = "Fixture")
	TObjectPtr<UStaticMeshComponent> Plate;

	UPROPERTY(VisibleAnywhere, Category = "Fixture")
	TObjectPtr<UStaticMeshComponent> Post;

	UPROPERTY(EditDefaultsOnly, Category = "Fixture|Meshes")
	TObjectPtr<UStaticMesh> PostMesh;

	UPROPERTY(EditDefaultsOnly, Category = "Fixture|Meshes")
	TObjectPtr<UStaticMesh> BarMesh;

	UPROPERTY(EditDefaultsOnly, Category = "Fixture|Meshes")
	TObjectPtr<UStaticMesh> BarPlateMesh;

	UPROPERTY(EditDefaultsOnly, Category = "Fixture|Meshes")
	TObjectPtr<UStaticMesh> PanelMesh;

	UPROPERTY(EditDefaultsOnly, Category = "Fixture|Meshes")
	TObjectPtr<UStaticMesh> PanelPlateMesh;

	UPROPERTY(EditDefaultsOnly, Category = "Fixture|Meshes")
	TObjectPtr<UStaticMesh> WallMesh;

	UPROPERTY(EditDefaultsOnly, Category = "Fixture|Meshes")
	TObjectPtr<UStaticMesh> WallPlateMesh;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> PlateMid;

	UPROPERTY(Transient)
	TObjectPtr<UTimeStateSubsystem> TimeState;

	/** The light's intensity when the fixture first followed it (the plate's level is LampGlow.Level at it). */
	float BaseIntensity = -1.f;
	float PlateLevel = 0.f;
	FLinearColor PlateColour = FLinearColor::White;
	bool bLit = false;
	bool bShownWhileStoppedForTest = false;
	bool bPlateHiddenForTest = false;
};
