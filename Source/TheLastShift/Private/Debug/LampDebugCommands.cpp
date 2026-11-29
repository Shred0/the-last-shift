// SPDX-License-Identifier: MIT

// Brief 38: the light fixtures. Development builds only.
//
// tls.Lamp.Place [dry] (editor, a hand-built map open, no play session): gives every light of a light group (beacons left
// out) a fixture at its place and moves the light into the fixture, 2.5 cm behind its plate's centre (inside the housing,
// half a centimetre behind the diffuser: it lights the room and nothing of its own fixture): under a ceiling up to 6 m above the floor the bar
// (where the space is narrow: a corridor) or the panel, flat against the ceiling, the light moved 50 cm at most; where the
// ceiling is higher, the wall light across the nearest joint between two rows of wall panels, between two ribs, its back
// 5.5 cm off the panels' face (in the battery's hall above the gallery's level: 7 m up or more), the light moved 2 m at most.
// A light that cannot be served so keeps its place and gets no fixture: listed. In Prologue_Arrival the hangar also gets dead
// wall lights, one every 8 m along each wall, across the joint above the first row of panels. Every fixture clear of what is
// there (its box meets no triangle of another piece, it stands in no door's, hatch's or panel's travel and nowhere below
// 2.2 m over a floor). A run first puts back the lights its last run moved and removes its fixtures; dry logs and changes
// nothing. Save the map after.
// tls.Lamp.Report: every light of the map's light groups and every fixture, with the distance from each light to its plate.
// tls.Lamp.Level [Level]: LampGlow's level for the session (no argument: logs it, with its ini line).
// tls.LampCheck [levels] (PIE, a hand-built map or an area): see the command's help. Shots to Saved/Screenshots/Brief38.

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "Area/AreaExit.h"
#include "Area/AreaGenerator.h"
#include "Area/AreaInfo.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Debug/TestLidarCharacter.h"
#include "Energy/DoorDevice.h"
#include "Energy/LightGroupDevice.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Light.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Entity/EntityFigureShape.h"
#include "Epilogue/ChamberBattery.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ImageUtils.h"
#include "LidarScanComponent.h"
#include "Look/LightFixture.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Prologue/PrologueHatch.h"
#include "Prologue/PrologueSlidingPanel.h"
#include "Run/TheLastShiftSettings.h"
#include "Scan/ScanCueWidget.h"
#include "Scan/ScanDirectorComponent.h"
#include "TheLastShift.h"
#include "Time/HomeStateSubsystem.h"
#include "Time/TimeStateSubsystem.h"
#include "TlsDebugCommon.h"
#include "UnrealClient.h"

namespace LampDebug
{
	// ---------------------------------------------------------------------------------------------------------------
	// Shared: lights, pieces, triangles, travel
	// ---------------------------------------------------------------------------------------------------------------

	static FString MapShort(const UWorld* World)
	{
		FString Name = World ? World->GetOutermost()->GetName() : FString();
		int32 Slash = INDEX_NONE;
		if (Name.FindLastChar(TEXT('/'), Slash))
		{
			Name = Name.Mid(Slash + 1);
		}
		Name.RemoveFromStart(World ? World->StreamingLevelsPrefix : FString());
		return Name;
	}

	static FString LabelOf(const AActor* A)
	{
#if WITH_EDITOR
		return A ? A->GetActorLabel() : FString(TEXT("-"));
#else
		return GetNameSafe(A);
#endif
	}

	/** The lights that light a walked space: every light of a light group, the beacons' left out (they keep their own body). */
	static void GatherLights(UWorld* World, TArray<ALight*>& Out)
	{
		Out.Reset();
		for (TActorIterator<ALightGroupDevice> It(World); It; ++It)
		{
			if (It->ActorHasTag(AAreaInfo::BeaconTag))
			{
				continue;
			}
			for (ALight* L : It->Lights)
			{
				if (L && L->GetLightComponent())
				{
					Out.AddUnique(L);
				}
			}
		}
	}

	static ALightGroupDevice* GroupOf(UWorld* World, const ALight* Light)
	{
		for (TActorIterator<ALightGroupDevice> It(World); It; ++It)
		{
			if (It->Lights.Contains(Light))
			{
				return *It;
			}
		}
		return nullptr;
	}

	struct FPiece
	{
		TWeakObjectPtr<UStaticMeshComponent> Component;
		int32 Instance = INDEX_NONE;
		FTransform Transform;
		FBox Box;
		FString Describe() const
		{
			const UStaticMeshComponent* C = Component.Get();
			return FString::Printf(TEXT("%s%s of %s"), *GetNameSafe(C ? C->GetStaticMesh() : nullptr), Instance != INDEX_NONE ? *FString::Printf(TEXT("[%d]"), Instance) : TEXT(""),
				*LabelOf(C ? C->GetOwner() : nullptr));
		}
	};

	static bool IsShown(const UStaticMeshComponent* C, bool bGame)
	{
		const AActor* Owner = C ? C->GetOwner() : nullptr;
		if (!C || !Owner || !C->IsRegistered() || !C->GetStaticMesh() || !C->bRenderInMainPass)
		{
			return false;
		}
		return bGame ? (C->IsVisible() && !C->bHiddenInGame && !Owner->IsHidden()) : C->IsVisible();
	}

	/** Every shown static mesh piece (a component, or one instance of an instanced one). */
	static void GatherPieces(UWorld* World, bool bGame, TArray<FPiece>& Out)
	{
		Out.Reset();
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			TArray<UStaticMeshComponent*> Components;
			It->GetComponents(Components);
			for (UStaticMeshComponent* C : Components)
			{
				if (!IsShown(C, bGame))
				{
					continue;
				}
				const FBox Local = C->GetStaticMesh()->GetBoundingBox();
				if (const UInstancedStaticMeshComponent* ISM = Cast<UInstancedStaticMeshComponent>(C))
				{
					for (int32 I = 0; I < ISM->GetInstanceCount(); ++I)
					{
						FPiece& P = Out.AddDefaulted_GetRef();
						P.Component = C;
						P.Instance = I;
						ISM->GetInstanceTransform(I, P.Transform, true);
						P.Box = Local.TransformBy(P.Transform);
					}
				}
				else
				{
					FPiece& P = Out.AddDefaulted_GetRef();
					P.Component = C;
					P.Transform = C->GetComponentTransform();
					P.Box = Local.TransformBy(P.Transform);
				}
			}
		}
	}

	struct FTri
	{
		FVector A, B, C, N;
		double D = 0.0;
	};

	static TMap<const UStaticMesh*, TPair<TArray<FVector>, TArray<uint32>>> GMeshCache;

	static void Tris(const UStaticMesh* Mesh, const FTransform& T, TArray<FTri>& Out)
	{
		Out.Reset();
		if (!Mesh)
		{
			return;
		}
		TPair<TArray<FVector>, TArray<uint32>>* Cached = GMeshCache.Find(Mesh);
		if (!Cached)
		{
			Cached = &GMeshCache.Add(Mesh);
			FEntityFigureShape::ReadMeshTriangles(Mesh, Cached->Key, Cached->Value);
		}
		const TArray<FVector>& V = Cached->Key;
		const TArray<uint32>& I = Cached->Value;
		for (int32 K = 0; K + 2 < I.Num(); K += 3)
		{
			FTri Tr;
			Tr.A = T.TransformPosition(V[I[K]]);
			Tr.B = T.TransformPosition(V[I[K + 1]]);
			Tr.C = T.TransformPosition(V[I[K + 2]]);
			const FVector Cross = FVector::CrossProduct(Tr.B - Tr.A, Tr.C - Tr.A);
			const double Area2 = Cross.Size();
			if (Area2 < 0.02)
			{
				continue;
			}
			// The engine's front faces wind the other way: the outward normal is the opposite of this cross product.
			Tr.N = -Cross / Area2;
			Tr.D = FVector::DotProduct(Tr.N, Tr.A);
			Out.Add(Tr);
		}
	}

	static void PieceTris(const FPiece& P, TArray<FTri>& Out)
	{
		const UStaticMeshComponent* C = P.Component.Get();
		Tris(C ? C->GetStaticMesh() : nullptr, P.Transform, Out);
	}

	/** Triangle (in a box's own frame) against the axis-aligned box of half size H at the origin: separating axes. */
	static bool TriMeetsBox(const FVector& V0In, const FVector& V1In, const FVector& V2In, const FVector& H)
	{
		const FVector V[3] = { V0In, V1In, V2In };
		const FVector E[3] = { V[1] - V[0], V[2] - V[1], V[0] - V[2] };
		auto Separated = [&](const FVector& Axis)
		{
			if (Axis.SizeSquared() < 1.e-12)
			{
				return false;
			}
			const double P0 = FVector::DotProduct(V[0], Axis), P1 = FVector::DotProduct(V[1], Axis), P2 = FVector::DotProduct(V[2], Axis);
			const double R = H.X * FMath::Abs(Axis.X) + H.Y * FMath::Abs(Axis.Y) + H.Z * FMath::Abs(Axis.Z);
			return FMath::Min3(P0, P1, P2) > R || FMath::Max3(P0, P1, P2) < -R;
		};
		static const FVector Axes[3] = { FVector(1, 0, 0), FVector(0, 1, 0), FVector(0, 0, 1) };
		for (const FVector& A : Axes)
		{
			if (Separated(A)) { return false; }
		}
		if (Separated(FVector::CrossProduct(E[0], E[1])))
		{
			return false;
		}
		for (const FVector& A : Axes)
		{
			for (const FVector& Ed : E)
			{
				if (Separated(FVector::CrossProduct(A, Ed))) { return false; }
			}
		}
		return true;
	}

	/** The pieces (other than those of Ignore) one of whose triangles enters the box Local (in Frame), shrunk by Shrink. */
	static int32 PiecesInBox(const TArray<FPiece>& Pieces, const FTransform& Frame, const FBox& Local, double Shrink, const AActor* Ignore, FString* OutWhat)
	{
		const FBox Inner(Local.Min + FVector(Shrink), Local.Max - FVector(Shrink));
		const FVector Centre = Inner.GetCenter();
		const FVector Half = Inner.GetExtent();
		const FBox World = Local.TransformBy(Frame);
		int32 Count = 0;
		TArray<FTri> T;
		for (const FPiece& P : Pieces)
		{
			const UStaticMeshComponent* C = P.Component.Get();
			if (!C || (Ignore && C->GetOwner() == Ignore) || !P.Box.Intersect(World))
			{
				continue;
			}
			PieceTris(P, T);
			for (const FTri& Tr : T)
			{
				const FVector A = Frame.InverseTransformPosition(Tr.A) - Centre;
				const FVector B = Frame.InverseTransformPosition(Tr.B) - Centre;
				const FVector Cc = Frame.InverseTransformPosition(Tr.C) - Centre;
				if (TriMeetsBox(A, B, Cc, Half))
				{
					++Count;
					if (OutWhat)
					{
						*OutWhat += FString::Printf(TEXT("%s%s"), OutWhat->IsEmpty() ? TEXT("") : TEXT(", "), *P.Describe());
					}
					break;
				}
			}
		}
		return Count;
	}

	/**
	 * The travel of every door, hatch and sliding panel, conservatively, from its opening alone (a world box): a door rises its
	 * opening's height above it; a panel slides up or down by its height; a hatch either way. Grown by Margin.
	 */
	static void TravelBoxes(UWorld* World, double Margin, TArray<FBox>& Out)
	{
		Out.Reset();
		for (TActorIterator<ADoorDevice> It(World); It; ++It)
		{
			FBox B = It->GetOpeningBox();
			if (!B.IsValid)
			{
				continue;
			}
			B.Max.Z += B.GetSize().Z;
			Out.Add(B.ExpandBy(Margin));
		}
		auto AddOpening = [&Out, Margin](const AActor* A, const FVector& Size, bool bUp, bool bDown)
		{
			const FTransform Frame(A->GetActorRotation(), A->GetActorLocation());
			const FBox Local(FVector(-0.5 * Size.X, -0.5 * Size.Y, bDown ? -Size.Z : 0.0), FVector(0.5 * Size.X, 0.5 * Size.Y, bUp ? 2.0 * Size.Z : Size.Z));
			Out.Add(Local.TransformBy(Frame).ExpandBy(Margin));
		};
		for (TActorIterator<APrologueSlidingPanel> It(World); It; ++It)
		{
			AddOpening(*It, It->OpeningSize, It->Slide == EProloguePanelSlide::Up, It->Slide == EProloguePanelSlide::Down);
		}
		for (TActorIterator<APrologueHatch> It(World); It; ++It)
		{
			AddOpening(*It, It->OpeningSize, true, true);
		}
	}

	/** The fixture's body box in its own space (its mesh's bounds). */
	static FBox BodyBox(ELightFixtureKind Kind)
	{
		const UStaticMesh* Mesh = ALightFixture::GetBodyMeshOf(Kind);
		return Mesh ? Mesh->GetBoundingBox() : FBox(FVector(-1.0), FVector(1.0));
	}

	static const TCHAR* KindName(ELightFixtureKind K)
	{
		return K == ELightFixtureKind::Panel ? TEXT("panel") : (K == ELightFixtureKind::Wall ? TEXT("wall") : TEXT("bar"));
	}

	/**
	 * Where a fixture's light sits: at its plate's centre, 2.5 cm behind it (the plate stands 2 cm in front of the diffuser):
	 * half a centimetre behind the diffuser, inside the housing. Every face of the body the player sees (the diffuser, the
	 * lip, the bars, the housing's chamfered sides) faces away from it, so it lights the room and nothing of its own fixture.
	 */
	static FVector LightPlaceFor(ELightFixtureKind Kind, const FTransform& T)
	{
		const UStaticMesh* PlateMesh = ALightFixture::GetPlateMeshOf(Kind);
		const FVector Plate = PlateMesh ? PlateMesh->GetBoundingBox().GetCenter() : FVector::ZeroVector;
		return T.TransformPosition(Plate - ALightFixture::GetLocalPlateNormal(Kind) * 2.5);
	}

	static UWorld* EditorWorld()
	{
		if (!GEngine)
		{
			return nullptr;
		}
		for (const FWorldContext& Ctx : GEngine->GetWorldContexts())
		{
			if (Ctx.WorldType == EWorldType::Editor)
			{
				return Ctx.World();
			}
		}
		return nullptr;
	}

	// ---------------------------------------------------------------------------------------------------------------
	// tls.Lamp.Place
	// ---------------------------------------------------------------------------------------------------------------

	struct FJoint
	{
		FTransform Fixture;
		FVector Normal = FVector::ZeroVector;
		double Plane = 0.0;
		double Along = 0.0;
		double FloorZ = 0.0;
		bool bFirstRow = false;
		const UStaticMeshComponent* Lower = nullptr;
	};

	/** Every place a wall light fits on the map's wall panels: across a joint between two rows, between the ribs, back 5.5 cm off the face. */
	static void GatherJoints(UWorld* World, const TArray<FPiece>& Pieces, TArray<FJoint>& Out)
	{
		Out.Reset();
		struct FPanel { const FPiece* P; FVector X, Y; double Base, Top, Height, Width; double ScaleZ, ScaleX; };
		TArray<FPanel> Panels;
		for (const FPiece& P : Pieces)
		{
			const UStaticMeshComponent* C = P.Component.Get();
			if (!C || C->GetStaticMesh()->GetName() != TEXT("SM_KitWallPanel"))
			{
				continue;
			}
			FPanel W;
			W.P = &P;
			W.X = P.Transform.GetUnitAxis(EAxis::X);
			W.Y = P.Transform.GetUnitAxis(EAxis::Y);
			if (FMath::Abs(W.X.Z) > 0.01)
			{
				continue;
			}
			const FVector S = P.Transform.GetScale3D().GetAbs();
			W.ScaleZ = S.Z;
			W.ScaleX = S.X;
			W.Height = 350.0 * S.Z;
			W.Width = 100.0 * S.Y;
			W.Base = P.Transform.GetLocation().Z;
			W.Top = W.Base + W.Height;
			Panels.Add(W);
		}
		FCollisionQueryParams Params(TEXT("TlsLampJoint"), true);
		for (const FPanel& A : Panels)
		{
			const FVector LocA = A.P->Transform.GetLocation();
			for (const FPanel& B : Panels)
			{
				if (&A == &B || FVector::DotProduct(A.X, B.X) < 0.999 || FMath::Abs(B.Base - A.Top) > 2.0)
				{
					continue;
				}
				const FVector D = B.P->Transform.GetLocation() - LocA;
				if (FMath::Abs(FVector::DotProduct(D, A.Y)) > 2.0 || FMath::Abs(FVector::DotProduct(D, A.X)) > 1.0)
				{
					continue;
				}
				// From the lower panel's upper frame (2.55 m of 3.5) to the upper panel's louvre (0.40 m of 3.5).
				const double Lo = A.Base + 255.0 * A.ScaleZ;
				const double Hi = B.Base + 40.0 * B.ScaleZ;
				if (Hi - Lo < 122.0 || FMath::Min(A.Width, B.Width) * 0.85 < 42.0)
				{
					continue;
				}
				FJoint J;
				// The back 5.5 cm off the face (the top band and the plinth stand 5 cm proud), scaled with the panel's thickness.
				const FVector At = FVector(LocA.X, LocA.Y, 0.5 * (Lo + Hi)) + A.X * (5.0 * FMath::Max(A.ScaleX, B.ScaleX) + 0.5);
				J.Fixture = FTransform(A.X.Rotation(), At);
				J.Normal = A.X;
				J.Plane = FVector::DotProduct(LocA, A.X);
				J.Along = FVector::DotProduct(LocA, A.Y.GetSafeNormal());
				J.Lower = A.P->Component.Get();
				// The floor in front of the wall, and whether the lower panel stands on it (the first row).
				FHitResult Hit;
				const FVector Probe = FVector(LocA.X, LocA.Y, A.Base + 100.0) + A.X * 100.0;
				J.FloorZ = World->LineTraceSingleByChannel(Hit, Probe, Probe - FVector(0, 0, 3000.0), ECC_Visibility, Params) ? Hit.ImpactPoint.Z : -1.e9;
				J.bFirstRow = FMath::Abs(J.FloorZ - A.Base) <= 50.0;
				Out.Add(J);
			}
		}
	}

	struct FPlaceResult
	{
		bool bOk = false;
		ELightFixtureKind Kind = ELightFixtureKind::Bar;
		FTransform T;
		FVector LightTo = FVector::ZeroVector;
		FString Why;
		/** A hanging panel's drop post (cm), 0 on a surface. */
		double PostCm = 0.0;
	};

	/**
	 * The ceiling above L (Brief 38's follow-up), by a vertical line up from it: 1 when the first thing it meets is a ceiling
	 * (a plate turned over, `SM_KitFloorPlate`, or anything with nothing above it), its underside's height in OutZ; 2 when it
	 * meets something else first (a beam, the crane, a walkway, the ship: OutWhat names it); 0 when it meets nothing in 30 m.
	 */
	/** The nearest hit along Dir from From or from four points 6 cm round it (a single line can slip through the seam between two plates). */
	static bool NearestHit(UWorld* World, const FVector& From, const FVector& Dir, double Distance, FHitResult& Out)
	{
		FCollisionQueryParams Params(TEXT("TlsLampNearestHit"), true);
		bool bAny = false;
		for (const FVector2D& O : { FVector2D(0, 0), FVector2D(6, 0), FVector2D(-6, 0), FVector2D(0, 6), FVector2D(0, -6) })
		{
			FHitResult H;
			const FVector P = From + FVector(O.X, O.Y, 0.0);
			if (World->LineTraceSingleByChannel(H, P, P + Dir * Distance, ECC_Visibility, Params) && (!bAny || H.Distance < Out.Distance))
			{
				Out = H;
				bAny = true;
			}
		}
		return bAny;
	}

	static int32 CeilingAbove(UWorld* World, const FVector& L, double& OutZ, FString& OutWhat)
	{
		FCollisionQueryParams Params(TEXT("TlsLampCeilingAbove"), true);
		FHitResult H;
		if (!NearestHit(World, L, FVector(0, 0, 1), 3000.0, H))
		{
			OutWhat = TEXT("nothing above it within 30 m");
			return 0;
		}
		OutZ = H.ImpactPoint.Z;
		const UStaticMeshComponent* C = Cast<UStaticMeshComponent>(H.GetComponent());
		const FString Mesh = GetNameSafe(C ? C->GetStaticMesh() : nullptr);
		OutWhat = FString::Printf(TEXT("%s of %s"), *Mesh, *LabelOf(H.GetActor()));
		FHitResult Above;
		const FVector From(L.X, L.Y, H.ImpactPoint.Z + 15.0);
		const bool bAbove = World->LineTraceSingleByChannel(Above, From, From + FVector(0, 0, 3000.0), ECC_Visibility, Params);
		return (Mesh.Contains(TEXT("FloorPlate")) || !bAbove) ? 1 : 2;
	}

	/** The fixture at T is clear: no piece's triangle in its box, in no travel, not below 2.2 m over a floor. */
	static bool IsClear(UWorld* World, const TArray<FPiece>& Pieces, const TArray<FBox>& Travel, ELightFixtureKind Kind, const FTransform& T, FString& Why)
	{
		const FBox Local = BodyBox(Kind);
		FString What;
		if (PiecesInBox(Pieces, T, Local, 0.3, nullptr, &What) > 0)
		{
			Why = TEXT("meets ") + What;
			return false;
		}
		const FBox WorldBox = Local.TransformBy(T);
		for (const FBox& B : Travel)
		{
			if (B.Intersect(WorldBox))
			{
				Why = TEXT("in a door's, a hatch's or a panel's travel");
				return false;
			}
		}
		FHitResult Hit;
		FCollisionQueryParams Params(TEXT("TlsLampFloor"), true);
		const FVector C = WorldBox.GetCenter();
		const FVector From(C.X, C.Y, WorldBox.Min.Z - 1.0);
		if (World->LineTraceSingleByChannel(Hit, From, From - FVector(0, 0, 3000.0), ECC_Visibility, Params) && WorldBox.Min.Z - Hit.ImpactPoint.Z < 220.0)
		{
			Why = FString::Printf(TEXT("%.0f cm over the floor"), WorldBox.Min.Z - Hit.ImpactPoint.Z);
			return false;
		}
		return true;
	}

	/**
	 * A panel hanging at L from a drop post (Brief 38's follow-up): the light keeps its place, 2.5 cm behind the panel's plate;
	 * the post (SM_KitCornerPost, 20 x 20 cm, scaled along its length) stands on the panel's top up to the ceiling's face, at
	 * most 6 m; the panel at least 2.3 m over the floor; neither the post nor the panel meets another piece's triangle or a
	 * door's, a hatch's or a panel's travel.
	 */
	static FPlaceResult PlaceHanging(UWorld* World, const TArray<FPiece>& Pieces, const TArray<FBox>& Travel, const FVector& L, double CeilingZ, double Floor, const FVector& Along)
	{
		FPlaceResult R;
		R.Kind = ELightFixtureKind::Panel;
		const FVector Ax = Along.GetSafeNormal2D();
		R.T = FTransform(Ax.Rotation(), L + FVector(0.0, 0.0, 4.0));
		R.LightTo = L;
		// The ceiling's face over the post: the lowest flat face turned down over its footprint (recesses stand above it).
		FCollisionQueryParams Params(TEXT("TlsLampHang"), true);
		double Face = CeilingZ;
		for (const FVector2D& O : { FVector2D(0, 0), FVector2D(-9, -9), FVector2D(9, -9), FVector2D(9, 9), FVector2D(-9, 9) })
		{
			FHitResult Hit;
			const FVector P(L.X + O.X, L.Y + O.Y, L.Z);
			if (World->LineTraceSingleByChannel(Hit, P, P + FVector(0, 0, 3000.0), ECC_Visibility, Params) && FMath::Abs(Hit.ImpactPoint.Z - CeilingZ) < 20.0)
			{
				Face = FMath::Min(Face, static_cast<double>(Hit.ImpactPoint.Z));
			}
		}
		const double Top = R.T.GetLocation().Z;
		R.PostCm = Face - Top;
		const FBox PanelBox = BodyBox(ELightFixtureKind::Panel);
		if (R.PostCm > 600.0)
		{
			R.Why = FString::Printf(TEXT("its post would be %.0f cm, more than 6 m"), R.PostCm);
			return R;
		}
		if (Top + PanelBox.Min.Z - Floor < 230.0)
		{
			R.Why = FString::Printf(TEXT("the panel would hang %.0f cm over the floor, under 2.3 m"), Top + PanelBox.Min.Z - Floor);
			return R;
		}
		FString What;
		if (PiecesInBox(Pieces, R.T, PanelBox, 0.3, nullptr, &What) > 0)
		{
			R.Why = TEXT("the panel meets ") + What;
			return R;
		}
		const FBox PostBox(FVector(-10.0, -10.0, 0.0), FVector(10.0, 10.0, R.PostCm));
		if (PiecesInBox(Pieces, R.T, PostBox, 0.3, nullptr, &What) > 0)
		{
			R.Why = TEXT("its post crosses ") + What;
			return R;
		}
		const FBox WorldPanel = PanelBox.TransformBy(R.T);
		const FBox WorldPost = PostBox.TransformBy(R.T);
		for (const FBox& B : Travel)
		{
			if (B.Intersect(WorldPanel) || B.Intersect(WorldPost))
			{
				R.Why = TEXT("its post or panel stands in a door's, a hatch's or a panel's travel");
				return R;
			}
		}
		R.bOk = true;
		return R;
	}

	static FPlaceResult PlaceUnderCeiling(UWorld* World, const TArray<FPiece>& Pieces, const TArray<FBox>& Travel, const FVector& L, double CeilingZ, bool bBar, const FVector& Along)
	{
		FPlaceResult R;
		R.Kind = bBar ? ELightFixtureKind::Bar : ELightFixtureKind::Panel;
		const FVector Ax = Along.GetSafeNormal2D();
		const FVector Ay(-Ax.Y, Ax.X, 0.0);
		const FRotator Rot = Ax.Rotation();
		double BestDist = TNumericLimits<double>::Max();
		FCollisionQueryParams Params(TEXT("TlsLampCeiling"), true);
		// The ceiling's face: the lowest flat face turned down near the light (its plates' grooves and joints are recesses above it).
		double Face = TNumericLimits<double>::Max();
		for (int32 I = -2; I <= 2; ++I)
		{
			for (int32 J = -2; J <= 2; ++J)
			{
				FHitResult Hit;
				const FVector P = L + Ax * (I * 15.0) + Ay * (J * 15.0);
				if (World->LineTraceSingleByChannel(Hit, P, P + FVector(0, 0, 1000.0), ECC_Visibility, Params) && Hit.ImpactNormal.Z < -0.99 && FMath::Abs(Hit.ImpactPoint.Z - CeilingZ) < 20.0)
				{
					Face = FMath::Min(Face, Hit.ImpactPoint.Z);
				}
			}
		}
		if (Face == TNumericLimits<double>::Max())
		{
			R.Why = FString::Printf(TEXT("no flat face turned down near %.0f"), CeilingZ);
			return R;
		}
		CeilingZ = Face;
		for (int32 I = -12; I <= 12; ++I)
		{
			for (int32 J = -6; J <= 6; ++J)
			{
				const FVector P = L + Ax * (I * 5.0) + Ay * (J * 5.0);
				// The ceiling's underside right above this place.
				FHitResult Hit;
				// The ceiling right above: its face, or a recess in it (up to 15 cm), never lower (a beam: the box test sees it too).
				if (!World->LineTraceSingleByChannel(Hit, FVector(P.X, P.Y, L.Z), FVector(P.X, P.Y, L.Z + 1000.0), ECC_Visibility, Params)
					|| Hit.ImpactPoint.Z < CeilingZ - 0.5 || Hit.ImpactPoint.Z > CeilingZ + 15.0)
				{
					if (I == 0 && J == 0)
					{
						R.Why = FString::Printf(TEXT("at the light the ceiling's underside is not flat at %.0f (%s)"), CeilingZ, *GetNameSafe(Cast<UStaticMeshComponent>(Hit.GetComponent()) ? Cast<UStaticMeshComponent>(Hit.GetComponent())->GetStaticMesh() : nullptr));
					}
					continue;
				}
				const FTransform T(Rot, FVector(P.X, P.Y, CeilingZ));
				const FVector To = LightPlaceFor(R.Kind, T);
				const double Dist = FVector::Dist(To, L);
				if (Dist >= BestDist)
				{
					continue;
				}
				FString Why;
				if (!IsClear(World, Pieces, Travel, R.Kind, T, Why))
				{
					if (I == 0 && J == 0)
					{
						R.Why = TEXT("at the light: ") + Why;
					}
					continue;
				}
				BestDist = Dist;
				R.bOk = true;
				R.T = T;
				R.LightTo = To;
			}
		}
		return R;
	}

	// tls.Lamp.Place names and files the fixtures it places (actor labels, outliner folders): editor-only calls. Outside the
	// editor the command is not registered, as tls.Chamber.Build is not.
#if WITH_EDITOR
	static void Place(const TArray<FString>& Args, UWorld*)
	{
		const bool bDry = Args.Contains(TEXT("dry"));
		UWorld* World = EditorWorld();
		if (!World || World->WorldType != EWorldType::Editor)
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("tls.Lamp.Place: open a hand-built map in the editor (no play session) first."));
			return;
		}
		const FString Map = MapShort(World);
		const bool bArrival = Map.Contains(TEXT("Arrival"));
		const bool bChamber = Map.Contains(TEXT("Chamber"));
		// Put back what the last run did.
		int32 Removed = 0;
		if (!bDry)
		{
			TArray<ALightFixture*> Old;
			for (TActorIterator<ALightFixture> It(World); It; ++It)
			{
				Old.Add(*It);
			}
			for (ALightFixture* F : Old)
			{
				if (F->Light && F->bLightMoved)
				{
					F->Light->Modify();
					F->Light->SetActorLocation(F->LightPlacedFrom);
				}
				Removed += World->EditorDestroyActor(F, true) ? 1 : 0;
			}
		}
		TArray<FPiece> Pieces;
		GatherPieces(World, false, Pieces);
		Pieces.RemoveAll([](const FPiece& P) { const UStaticMeshComponent* C = P.Component.Get(); return C && C->GetOwner() && C->GetOwner()->IsA<ALightFixture>(); });
		TArray<FBox> Travel;
		TravelBoxes(World, 5.0, Travel);
		TArray<FJoint> Joints;
		GatherJoints(World, Pieces, Joints);
		TArray<ALight*> Lights;
		GatherLights(World, Lights);
		UE_LOG(LogTheLastShift, Display, TEXT("LAMP PLACE %s%s: %d lights of the light groups, %d wall joints, %d travel boxes, %d fixtures removed"), *Map, bDry ? TEXT(" (dry)") : TEXT(""),
			Lights.Num(), Joints.Num(), Travel.Num(), Removed);

		struct FNew { FPlaceResult R; ALight* Light = nullptr; FVector From; };
		TArray<FNew> New;
		TArray<int32> UsedJoints;
		FString Listed;
		FCollisionQueryParams Params(TEXT("TlsLampPlace"), true);
		for (ALight* Light : Lights)
		{
			const FVector L = Light->GetActorLocation();
			FHitResult Down;
			const bool bDown = NearestHit(World, L, FVector(0, 0, -1), 3000.0, Down);
			const double Floor = bDown ? Down.ImpactPoint.Z : L.Z - 300.0;
			// The width across X and Y 1.5 m above the floor under the light (a corridor is narrow; at the light's height beams cut across).
			const FVector Mid(L.X, L.Y, Floor + 150.0);
			auto Reach = [&](const FVector& Dir)
			{
				FHitResult H;
				return World->LineTraceSingleByChannel(H, Mid, Mid + Dir * 5000.0, ECC_Visibility, Params) ? H.Distance : 5000.0;
			};
			const double WX = Reach(FVector(1, 0, 0)) + Reach(FVector(-1, 0, 0));
			const double WY = Reach(FVector(0, 1, 0)) + Reach(FVector(0, -1, 0));
			double CeilZ = 0.0;
			FString CeilWhat;
			const int32 Ceil = CeilingAbove(World, L, CeilZ, CeilWhat);
			FString Line = FString::Printf(TEXT("%s at (%.0f, %.0f, %.0f): floor %.0f, %s, %.0f cm across X, %.0f across Y"), *LabelOf(Light), L.X, L.Y, L.Z, Floor,
				Ceil == 1 ? *FString::Printf(TEXT("ceiling %.0f cm above it (%s)"), CeilZ - L.Z, *CeilWhat)
					: (Ceil == 2 ? *FString::Printf(TEXT("its vertical line meets %s %.0f cm above it"), *CeilWhat, CeilZ - L.Z) : *CeilWhat), WX, WY);
			FPlaceResult R;
			const FVector Along = WX >= WY ? FVector(1, 0, 0) : FVector(0, 1, 0);
			if (Ceil == 1)
			{
				// Under a ceiling: on it, the light moved into the fixture 30 cm at most; else hanging at the light from a drop post.
				const bool bBar = FMath::Min(WX, WY) <= 450.0;
				R = PlaceUnderCeiling(World, Pieces, Travel, L, CeilZ, bBar, Along);
				const double Move = R.bOk ? FVector::Dist(R.LightTo, L) : -1.0;
				if (!R.bOk || Move > 30.0)
				{
					const FString OnCeiling = R.bOk ? FString::Printf(TEXT("on the ceiling it would move %.0f cm"), Move) : FString::Printf(TEXT("no place on the ceiling (%s)"), *R.Why);
					R = PlaceHanging(World, Pieces, Travel, L, CeilZ, Floor, Along);
					if (!R.bOk)
					{
						R.Why = OnCeiling + TEXT("; hanging: ") + R.Why;
					}
				}
			}
			else
			{
				R.Why = Ceil == 2 ? FString::Printf(TEXT("its vertical line meets %s before a ceiling"), *CeilWhat) : CeilWhat;
			}
			const double Move = R.bOk ? FVector::Dist(R.LightTo, L) : -1.0;
			if (!R.bOk)
			{
				Line += FString::Printf(TEXT(" -> NO FIXTURE (%s)"), *R.Why);
				Listed += FString::Printf(TEXT("%s%s"), Listed.IsEmpty() ? TEXT("") : TEXT(", "), *LabelOf(Light));
				UE_LOG(LogTheLastShift, Display, TEXT("  LIGHT %s"), *Line);
				continue;
			}
			if (R.PostCm > 0.0)
			{
				Line += FString::Printf(TEXT(" -> hanging panel at (%.0f, %.0f, %.0f), its post %.0f cm, %.0f cm over the floor; the light keeps its place"), R.T.GetLocation().X, R.T.GetLocation().Y,
					R.T.GetLocation().Z, R.PostCm, R.T.GetLocation().Z - 8.0 - Floor);
			}
			else
			{
				Line += FString::Printf(TEXT(" -> %s at (%.0f, %.0f, %.0f) yaw %.0f, the light moved %.1f cm to (%.0f, %.0f, %.0f)"), KindName(R.Kind), R.T.GetLocation().X, R.T.GetLocation().Y,
					R.T.GetLocation().Z, R.T.Rotator().Yaw, Move, R.LightTo.X, R.LightTo.Y, R.LightTo.Z);
			}
			UE_LOG(LogTheLastShift, Display, TEXT("  LIGHT %s"), *Line);
			New.Add({ R, Light, L });
		}

		// The arrival's hangar: dead wall lights, one every 8 m along each wall, across the joint above the first row of panels.
		int32 Dead = 0;
		if (bArrival)
		{
			TMap<FString, TArray<int32>> Lines;
			for (int32 J = 0; J < Joints.Num(); ++J)
			{
				const FJoint& Jt = Joints[J];
				if (!Jt.bFirstRow || UsedJoints.Contains(J))
				{
					continue;
				}
				// Only where the space in front is the hangar's (no ceiling within 6 m of its floor).
				FHitResult H;
				const FVector Probe = FVector(Jt.Fixture.GetLocation().X, Jt.Fixture.GetLocation().Y, Jt.FloorZ + 200.0) + Jt.Normal * 150.0;
				if (World->LineTraceSingleByChannel(H, Probe, Probe + FVector(0, 0, 3000.0), ECC_Visibility, Params) && H.ImpactPoint.Z - Jt.FloorZ <= 600.0)
				{
					continue;
				}
				const FString Key = FString::Printf(TEXT("%d_%d"), FMath::RoundToInt(Jt.Normal.Rotation().Yaw), FMath::RoundToInt(Jt.Plane / 5.0));
				Lines.FindOrAdd(Key).Add(J);
			}
			for (TPair<FString, TArray<int32>>& Pair : Lines)
			{
				Pair.Value.Sort([&Joints](int32 A, int32 B) { return Joints[A].Along < Joints[B].Along; });
				const double Start = Joints[Pair.Value[0]].Along;
				double Last = -TNumericLimits<double>::Max();
				for (const int32 J : Pair.Value)
				{
					const FJoint& Jt = Joints[J];
					if (Jt.Along < Start + 350.0 || Jt.Along < Last + 800.0)
					{
						continue;
					}
					FString Why;
					if (!IsClear(World, Pieces, Travel, ELightFixtureKind::Wall, Jt.Fixture, Why))
					{
						UE_LOG(LogTheLastShift, Display, TEXT("  DEAD skipped at (%.0f, %.0f, %.0f): %s"), Jt.Fixture.GetLocation().X, Jt.Fixture.GetLocation().Y, Jt.Fixture.GetLocation().Z, *Why);
						continue;
					}
					FPlaceResult R;
					R.bOk = true;
					R.Kind = ELightFixtureKind::Wall;
					R.T = Jt.Fixture;
					New.Add({ R, nullptr, FVector::ZeroVector });
					Last = Jt.Along;
					++Dead;
					UE_LOG(LogTheLastShift, Display, TEXT("  DEAD wall light at (%.0f, %.0f, %.0f) yaw %.0f (wall %s)"), Jt.Fixture.GetLocation().X, Jt.Fixture.GetLocation().Y,
						Jt.Fixture.GetLocation().Z, Jt.Fixture.Rotator().Yaw, *Pair.Key);
				}
			}
		}

		int32 Placed = 0;
		double MaxMove = 0.0;
		if (!bDry)
		{
			for (const FNew& N : New)
			{
				FActorSpawnParameters P;
				P.bDeferConstruction = true;
				ALightFixture* F = World->SpawnActor<ALightFixture>(ALightFixture::StaticClass(), N.R.T, P);
				if (!F)
				{
					continue;
				}
				F->Kind = N.R.Kind;
				F->PostLength = static_cast<float>(N.R.PostCm);
				F->FinishSpawning(N.R.T);
				F->Light = N.Light;
				if (bChamber)
				{
					F->Tags.AddUnique(TEXT("Chamber"));
				}
				if (N.Light && N.R.PostCm > 0.0)
				{
					F->LightPlacedFrom = N.From;
					F->bLightMoved = false;
					F->SetActorLabel(FString::Printf(TEXT("Fixture_%s"), *LabelOf(N.Light)));
				}
				else if (N.Light)
				{
					F->LightPlacedFrom = N.From;
					F->bLightMoved = true;
					N.Light->Modify();
					N.Light->SetActorLocation(N.R.LightTo);
					MaxMove = FMath::Max(MaxMove, FVector::Dist(N.From, N.R.LightTo));
					F->SetActorLabel(FString::Printf(TEXT("Fixture_%s"), *LabelOf(N.Light)));
				}
				else
				{
					F->SetActorLabel(FString::Printf(TEXT("Fixture_Dead%02d"), Placed));
				}
				F->SetFolderPath(bChamber ? TEXT("Chamber/Fixtures") : TEXT("Fixtures"));
				++Placed;
			}
			World->GetCurrentLevel()->MarkPackageDirty();
		}
		UE_LOG(LogTheLastShift, Display, TEXT("LAMP PLACE %s%s: %d fixtures (%d at lights, %d dead), lights moved at most %.1f cm; no fixture: %s.%s"), *Map, bDry ? TEXT(" (dry)") : TEXT(""),
			bDry ? New.Num() : Placed, New.Num() - Dead, Dead, MaxMove, Listed.IsEmpty() ? TEXT("none") : *Listed, bDry ? TEXT("") : TEXT(" Save the map."));
	}

	static FAutoConsoleCommandWithWorldAndArgs GPlaceCmd(
		TEXT("tls.Lamp.Place"),
		TEXT("tls.Lamp.Place [dry]: (editor, a hand-built map open, no play session) gives every light of a light group a fixture: under a ceiling, the bar (narrow space) or the panel on it, the light moved into it 30 cm at most; else a panel hanging at the light from a drop post up to the ceiling (at most 6 m, crossing nothing, the panel 2.3 m or more over the floor), the light kept in place; a light that cannot be served is listed with its ceiling's height and keeps its place. In Prologue_Arrival also the hangar's dead wall lights every 8 m. Puts back what its last run did first; dry changes nothing. Save the map after."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Place));
#endif

	// ---------------------------------------------------------------------------------------------------------------
	// tls.Lamp.Report, tls.Lamp.Level
	// ---------------------------------------------------------------------------------------------------------------

	static void Report(const TArray<FString>&, UWorld* InWorld)
	{
		UWorld* World = TimeStateDebug::ResolveGameWorld(InWorld);
		if (!World)
		{
			World = EditorWorld();
		}
		if (!World)
		{
			return;
		}
		TArray<ALight*> Lights;
		GatherLights(World, Lights);
		int32 ByKind[3] = { 0, 0, 0 };
		int32 DeadCount = 0;
		for (TActorIterator<ALightFixture> It(World); It; ++It)
		{
			++ByKind[static_cast<int32>(It->Kind)];
			DeadCount += It->Light ? 0 : 1;
			const FVector P = It->GetPlateCentre();
			UE_LOG(LogTheLastShift, Display, TEXT("  FIXTURE %s: %s at %s, light %s%s, plate %s%s"), *LabelOf(*It), KindName(It->Kind), *It->GetActorLocation().ToCompactString(), *LabelOf(It->Light),
				It->Light ? *FString::Printf(TEXT(" (plate %.1f cm from it)"), FVector::Dist(P, It->Light->GetActorLocation())) : TEXT(""), It->IsLit() ? TEXT("lit") : TEXT("dark"),
				It->bLightMoved ? *FString::Printf(TEXT(", light moved %.1f cm"), FVector::Dist(It->LightPlacedFrom, It->Light ? It->Light->GetActorLocation() : It->LightPlacedFrom)) : TEXT(""));
		}
		int32 Served = 0;
		for (const ALight* L : Lights)
		{
			bool bHas = false;
			for (TActorIterator<ALightFixture> It(World); It; ++It)
			{
				bHas |= It->Light == L;
			}
			Served += bHas ? 1 : 0;
			if (!bHas)
			{
				UE_LOG(LogTheLastShift, Display, TEXT("  LIGHT WITHOUT FIXTURE %s at %s"), *LabelOf(L), *L->GetActorLocation().ToCompactString());
			}
		}
		const AAreaGenerator* Gen = nullptr;
		for (TActorIterator<AAreaGenerator> It(World); It; ++It)
		{
			Gen = *It;
		}
		UE_LOG(LogTheLastShift, Display, TEXT("LAMP REPORT %s: %d lights of the light groups, %d with a fixture; fixtures: %d bars, %d panels, %d wall lights (%d dead)%s; LampGlowLevel %.3f"), *MapShort(World),
			Lights.Num(), Served, ByKind[0], ByKind[1], ByKind[2], DeadCount,
			Gen ? *FString::Printf(TEXT("; the dressing's dead fixtures: %d bars, %d panels"), Gen->DressLampBars.Num(), Gen->DressLampPanels.Num()) : TEXT(""), UTheLastShiftSettings::GetLampGlowLevel());
	}

	static FAutoConsoleCommandWithWorldAndArgs GReportCmd(TEXT("tls.Lamp.Report"),
		TEXT("tls.Lamp.Report: every light of the map's light groups and every fixture (kind, place, light, the plate's distance from it, lit or dark, how far its light was moved), and the area's dead fixtures."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Report));

	static void Level(const TArray<FString>& Args, UWorld*)
	{
		if (Args.Num() > 0)
		{
			GetMutableDefault<UTheLastShiftSettings>()->LampGlowLevel = FCString::Atof(*Args[0]);
		}
		UE_LOG(LogTheLastShift, Display, TEXT("LAMP level %.3f (ini: LampGlowLevel=%.3f)"), UTheLastShiftSettings::GetLampGlowLevel(), UTheLastShiftSettings::GetLampGlowLevel());
	}

	static FAutoConsoleCommandWithWorldAndArgs GLevelCmd(TEXT("tls.Lamp.Level"), TEXT("tls.Lamp.Level [Level]: the lit plates' level for the session (no argument: logs it)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Level));
}

// -------------------------------------------------------------------------------------------------------------------
// tls.LampCheck
// -------------------------------------------------------------------------------------------------------------------

namespace LampCheck
{
	using namespace LampDebug;

	struct FStep
	{
		FString Label;
		TFunction<float()> Run;
		TFunction<bool()> Until;
		float Timeout = 0.f;
	};

	struct FShot
	{
		int32 Width = 0;
		int32 Height = 0;
		TArray<FColor> Pixels;
	};

	/** A fixture of the map: an actor, or one of the area's dressing instances (dead). */
	struct FFix
	{
		TWeakObjectPtr<ALightFixture> Actor;
		TWeakObjectPtr<UInstancedStaticMeshComponent> Ism;
		int32 Instance = INDEX_NONE;
		ELightFixtureKind Kind = ELightFixtureKind::Bar;
		FTransform T;
		FString Describe() const
		{
			return FString::Printf(TEXT("%s %s at (%.0f, %.0f, %.0f)"), KindName(Kind), Actor.IsValid() ? *LabelOf(Actor.Get()) : *FString::Printf(TEXT("dressing[%d]"), Instance),
				T.GetLocation().X, T.GetLocation().Y, T.GetLocation().Z);
		}
	};

	struct FPose
	{
		bool bOk = false;
		FVector Stand = FVector::ZeroVector;
		FVector Look = FVector::ZeroVector;
		double Distance = 0.0;
	};

	struct FRun
	{
		TArray<FStep> Steps;
		int32 Next = 0;
		double WaitUntil = 0.0;
		double StepStarted = -1.0;
		int32 Passed = 0;
		int32 Failed = 0;
		bool bLevelsOnly = false;
		bool bArea = false;
		FTSTicker::FDelegateHandle Ticker;
		FDelegateHandle ShotHandle;
		FDelegateHandle PostTick;
		FString ShotName;
		bool bShotReady = false;
		TMap<FString, FShot> Shots;
		TMap<FString, TArray<float>> Depths;
		TArray<FFix> Fixes;
		// The fixtures tried for "lit means lit", with the pose each is seen from.
		TArray<TWeakObjectPtr<ALightFixture>> Lit;
		TArray<FPose> LitPoses;
		TArray<FPose> CapPoses;
		TArray<TWeakObjectPtr<ALight>> Unserved;
		// The group sampled every frame: its plates against its lights.
		TWeakObjectPtr<ALightGroupDevice> Group;
		int32 Samples = 0;
		int32 Mismatches = 0;
		float SavedPowered = 0.f;
		double SavedBattery = 1.0;
		double SavedHome = 0.0;
		int32 ScanCountBefore = 0;
		TArray<double> Levels;
		FVector LastCamera = FVector::ZeroVector;
		FRotator LastCameraRot = FRotator::ZeroRotator;
		int32 StillTicks = 0;
		TArray<bool> ViewMoved;
	};
	static FRun G;

	static UWorld* W() { return TimeStateDebug::ResolveGameWorld(nullptr); }
	static APlayerController* PC() { UWorld* World = W(); return World ? World->GetFirstPlayerController() : nullptr; }
	static ACharacter* Pawn() { const APlayerController* C = PC(); return C ? Cast<ACharacter>(C->GetPawn()) : nullptr; }
	static UTimeStateSubsystem* TS() { UWorld* World = W(); return World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr; }
	static UScanDirectorComponent* Director() { UWorld* World = W(); return World ? TimeStateDebug::FindPlayerDirector(World) : nullptr; }
	static ULidarScanComponent* Lidar() { const UScanDirectorComponent* D = Director(); return D ? D->GetLidarScan() : nullptr; }
	static AAreaGenerator* Gen() { UWorld* World = W(); if (!World) { return nullptr; } for (TActorIterator<AAreaGenerator> It(World); It; ++It) { return *It; } return nullptr; }
	static bool IsStopped() { const UTimeStateSubsystem* T = TS(); return T && T->IsStopped(); }
	static void StopTime() { if (UTimeStateSubsystem* T = TS(); T && !T->IsStopped()) { T->Stop(); } }
	static void ResumeTime() { if (UTimeStateSubsystem* T = TS(); T && T->IsStopped()) { T->Resume(); } }
	static bool IsFlashlightOn() { const ATestLidarCharacter* C = Cast<ATestLidarCharacter>(Pawn()); return C && C->IsFlashlightOn(); }

	/** The area's group of lights (beacons left out), the one the group's checks pay; null where the area has none (areas 1 and 4). */
	static ALightGroupDevice* FindGroup()
	{
		UWorld* World = W();
		if (!World)
		{
			return nullptr;
		}
		for (TActorIterator<ALightGroupDevice> It(World); It; ++It)
		{
			if (!It->ActorHasTag(AAreaInfo::BeaconTag))
			{
				return *It;
			}
		}
		return nullptr;
	}

	/** Whether any fixture of the map has a light (what "lit means lit" and the Stopped and scan checks look at). */
	static bool HasFixtureWithLight()
	{
		UWorld* World = W();
		if (!World)
		{
			return false;
		}
		for (TActorIterator<ALightFixture> It(World); It; ++It)
		{
			if (It->Light)
			{
				return true;
			}
		}
		return false;
	}

	static void Note(const FString& Text) { UE_LOG(LogTheLastShift, Display, TEXT("LampCheck   ..  %s"), *Text); }
	static void Check(bool bOk, const FString& Text)
	{
		(bOk ? G.Passed : G.Failed)++;
		UE_LOG(LogTheLastShift, Display, TEXT("LampCheck   %s  %s"), bOk ? TEXT("OK  ") : TEXT("FAIL"), *Text);
	}
	static FStep Do(const FString& Label, TFunction<float()> Fn) { FStep S; S.Label = Label; S.Run = MoveTemp(Fn); return S; }
	static FStep WaitFor(const FString& Label, TFunction<bool()> Until, float Timeout, TFunction<float()> Then = nullptr)
	{
		FStep S;
		S.Label = Label;
		S.Until = MoveTemp(Until);
		S.Timeout = Timeout;
		S.Run = Then ? MoveTemp(Then) : TFunction<float()>([]() { return 0.f; });
		return S;
	}

	static int32 Level(const FColor& C) { return FMath::Max3(C.R, C.G, C.B); }

	/** Waits until the camera has stood still (within 0.01 cm and 0.01 degrees) for 20 ticks in a row: the pawn has landed. */
	static FStep WaitStill(const FString& Label)
	{
		return WaitFor(Label + TEXT(": the camera still"), []()
		{
			const APlayerController* C = PC();
			const APlayerCameraManager* M = C ? C->PlayerCameraManager : nullptr;
			if (!M)
			{
				return true;
			}
			const FVector L = M->GetCameraLocation();
			const FRotator R = M->GetCameraRotation();
			if (L.Equals(G.LastCamera, 0.01) && R.Equals(G.LastCameraRot, 0.01))
			{
				++G.StillTicks;
			}
			else
			{
				G.StillTicks = 0;
			}
			G.LastCamera = L;
			G.LastCameraRot = R;
			return G.StillTicks >= 20;
		}, 10.f);
	}

	// --- shots ---

	static void HandleShot(int32 Width, int32 Height, const TArray<FColor>& Pixels)
	{
		FShot& S = G.Shots.Add(G.ShotName);
		S.Width = Width;
		S.Height = Height;
		S.Pixels = Pixels;
		if (!G.ShotName.StartsWith(TEXT("_")))
		{
			TArray64<uint8> Png;
			FImageUtils::PNGCompressImageArray(Width, Height, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
			const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Screenshots"), TEXT("Brief38"),
				FString::Printf(TEXT("LampCheck_%s_%s.png"), *MapShort(W()), *G.ShotName)));
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			FFileHelper::SaveArrayToFile(Png, *Path);
			Note(FString::Printf(TEXT("shot %s (%d x %d): %s"), *G.ShotName, Width, Height, *Path));
		}
		G.bShotReady = true;
	}

	static void AddShot(TArray<FStep>& S, const FString& Name)
	{
		S.Add(Do(Name + TEXT(": shot"), [Name]()
		{
			if (!G.ShotHandle.IsValid())
			{
				G.ShotHandle = UGameViewportClient::OnScreenshotCaptured().AddStatic(&HandleShot);
			}
			G.ShotName = Name;
			G.bShotReady = false;
			FScreenshotRequest::RequestScreenshot(FString(), false, false);
			return 0.f;
		}));
		S.Add(WaitFor(Name + TEXT(": shot taken"), []() { return G.bShotReady; }, 5.f));
	}

	static double MeanLuma(const FShot& S)
	{
		double Sum = 0.0;
		for (const FColor& C : S.Pixels)
		{
			Sum += 0.299 * C.R + 0.587 * C.G + 0.114 * C.B;
		}
		return S.Pixels.Num() > 0 ? Sum / S.Pixels.Num() : 0.0;
	}

	// --- poses ---

	static double EyeAbove()
	{
		const ACharacter* P = Pawn();
		const double Half = P && P->GetCapsuleComponent() ? P->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.0;
		return Half + 2.0 + (P ? P->BaseEyeHeight : 64.0);
	}

	/** Stands the pawn on the floor at Stand (X, Y; its Z the floor's) looking at Look. */
	static void StandAt(const FVector& Stand, const FVector& Look)
	{
		ACharacter* P = Pawn();
		APlayerController* C = PC();
		if (!P || !C)
		{
			return;
		}
		const double Half = P->GetCapsuleComponent() ? P->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.0;
		P->SetActorLocation(FVector(Stand.X, Stand.Y, Stand.Z + Half + 2.0), false, nullptr, ETeleportType::TeleportPhysics);
		P->GetCharacterMovement()->StopMovementImmediately();
		C->SetControlRotation((Look - P->GetPawnViewLocation()).Rotation());
	}

	/** A floor place from which Target is seen from about Wanted cm, in front of its face (Normal), with nothing between. */
	static FPose FindPose(const FVector& Target, const FVector& Normal, double Wanted, double Tolerance)
	{
		FPose Best;
		UWorld* World = W();
		if (!World)
		{
			return Best;
		}
		FCollisionQueryParams Params(TEXT("TlsLampPose"), true, Pawn());
		const double Eye = EyeAbove();
		double BestErr = TNumericLimits<double>::Max();
		for (double R = 50.0; R <= Wanted + 50.0; R += 25.0)
		{
			for (int32 A = 0; A < 24; ++A)
			{
				const double Ang = A * 2.0 * PI / 24.0;
				const FVector2D Q(Target.X + R * FMath::Cos(Ang), Target.Y + R * FMath::Sin(Ang));
				// Floors under this place, from the target's height down.
				FHitResult Hit;
				FVector From(Q.X, Q.Y, Target.Z - 30.0);
				for (int32 Floor = 0; Floor < 4; ++Floor)
				{
					if (!World->LineTraceSingleByChannel(Hit, From, From - FVector(0, 0, 3000.0), ECC_Visibility, Params) || Hit.ImpactNormal.Z < 0.9)
					{
						break;
					}
					From = Hit.ImpactPoint - FVector(0, 0, 50.0);
					const FVector EyeAt(Q.X, Q.Y, Hit.ImpactPoint.Z + Eye);
					const double Dist = FVector::Dist(EyeAt, Target);
					const double Err = FMath::Abs(Dist - Wanted);
					if (Err > Tolerance || Err >= BestErr || FVector::DotProduct((EyeAt - Target).GetSafeNormal(), Normal) < 0.35)
					{
						continue;
					}
					// Room for the pawn, and nothing between its eye and the target.
					FHitResult Block;
					if (World->LineTraceSingleByChannel(Block, EyeAt, Target + (EyeAt - Target).GetSafeNormal() * 3.0, ECC_Visibility, Params))
					{
						continue;
					}
					if (World->LineTraceSingleByChannel(Block, Hit.ImpactPoint + FVector(0, 0, 5.0), EyeAt, ECC_Visibility, Params))
					{
						continue;
					}
					BestErr = Err;
					Best.bOk = true;
					Best.Stand = Hit.ImpactPoint;
					Best.Look = Target;
					Best.Distance = Dist;
				}
			}
		}
		return Best;
	}

	/** The rectangle of the screen the fixture's body covers (from the shot's size), grown by Grow pixels. */
	static FIntRect ScreenRect(const FFix& F, int32 W, int32 H, int32 Grow)
	{
		FIntRect R(INT32_MAX, INT32_MAX, INT32_MIN, INT32_MIN);
		const APlayerController* C = PC();
		const FBox Box = BodyBox(F.Kind);
		int32 SX = 0, SY = 0;
		if (C)
		{
			C->GetViewportSize(SX, SY);
		}
		for (int32 K = 0; K < 8 && C; ++K)
		{
			const FVector Corner((K & 1) ? Box.Max.X : Box.Min.X, (K & 2) ? Box.Max.Y : Box.Min.Y, (K & 4) ? Box.Max.Z : Box.Min.Z);
			FVector2D P;
			if (C->ProjectWorldLocationToScreen(F.T.TransformPosition(Corner), P, false) && SX > 0 && SY > 0)
			{
				const int32 X = FMath::FloorToInt(P.X * W / SX);
				const int32 Y = FMath::FloorToInt(P.Y * H / SY);
				R.Min.X = FMath::Min(R.Min.X, X);
				R.Min.Y = FMath::Min(R.Min.Y, Y);
				R.Max.X = FMath::Max(R.Max.X, X);
				R.Max.Y = FMath::Max(R.Max.Y, Y);
			}
		}
		R.Min.X = FMath::Clamp(R.Min.X - Grow, 0, W - 1);
		R.Min.Y = FMath::Clamp(R.Min.Y - Grow, 0, H - 1);
		R.Max.X = FMath::Clamp(R.Max.X + Grow, 0, W - 1);
		R.Max.Y = FMath::Clamp(R.Max.Y + Grow, 0, H - 1);
		return R;
	}

	/** The shot's pixels whose centre lies on the plate's own triangles as projected now (what the plate covers on screen). */
	static TArray<int32> PlateMask(const ALightFixture* F, int32 W, int32 H)
	{
		TArray<int32> Out;
		const APlayerController* C = PC();
		if (!F || !C)
		{
			return Out;
		}
		int32 SX = 0, SY = 0;
		C->GetViewportSize(SX, SY);
		TArray<FTri> T;
		Tris(F->GetPlate()->GetStaticMesh(), F->GetActorTransform(), T);
		TSet<int32> Seen;
		for (const FTri& Tr : T)
		{
			FVector2D P[3];
			bool bOk = SX > 0 && SY > 0;
			const FVector V[3] = { Tr.A, Tr.B, Tr.C };
			for (int32 K = 0; K < 3 && bOk; ++K)
			{
				bOk = C->ProjectWorldLocationToScreen(V[K], P[K], false);
				P[K] = FVector2D(P[K].X * W / SX, P[K].Y * H / SY);
			}
			if (!bOk)
			{
				continue;
			}
			const int32 X0 = FMath::Clamp(FMath::FloorToInt(FMath::Min3(P[0].X, P[1].X, P[2].X)), 0, W - 1);
			const int32 X1 = FMath::Clamp(FMath::CeilToInt(FMath::Max3(P[0].X, P[1].X, P[2].X)), 0, W - 1);
			const int32 Y0 = FMath::Clamp(FMath::FloorToInt(FMath::Min3(P[0].Y, P[1].Y, P[2].Y)), 0, H - 1);
			const int32 Y1 = FMath::Clamp(FMath::CeilToInt(FMath::Max3(P[0].Y, P[1].Y, P[2].Y)), 0, H - 1);
			for (int32 Y = Y0; Y <= Y1; ++Y)
			{
				for (int32 X = X0; X <= X1; ++X)
				{
					const FVector2D Q(X + 0.5, Y + 0.5);
					const double D0 = FVector2D::CrossProduct(P[1] - P[0], Q - P[0]);
					const double D1 = FVector2D::CrossProduct(P[2] - P[1], Q - P[1]);
					const double D2 = FVector2D::CrossProduct(P[0] - P[2], Q - P[2]);
					if (((D0 >= 0 && D1 >= 0 && D2 >= 0) || (D0 <= 0 && D1 <= 0 && D2 <= 0)) && !Seen.Contains(Y * W + X))
					{
						Seen.Add(Y * W + X);
						Out.Add(Y * W + X);
					}
				}
			}
		}
		return Out;
	}

	// --- inventory ---

	static void GatherFixes()
	{
		G.Fixes.Reset();
		UWorld* World = W();
		for (TActorIterator<ALightFixture> It(World); It; ++It)
		{
			FFix F;
			F.Actor = *It;
			F.Kind = It->Kind;
			F.T = It->GetActorTransform();
			G.Fixes.Add(F);
		}
		const UStaticMesh* Bar = ALightFixture::GetBodyMeshOf(ELightFixtureKind::Bar);
		const UStaticMesh* Panel = ALightFixture::GetBodyMeshOf(ELightFixtureKind::Panel);
		for (TObjectIterator<UInstancedStaticMeshComponent> It; It; ++It)
		{
			if (It->GetWorld() != World || !It->IsRegistered() || (It->GetStaticMesh() != Bar && It->GetStaticMesh() != Panel) || Cast<ALightFixture>(It->GetOwner()))
			{
				continue;
			}
			for (int32 I = 0; I < It->GetInstanceCount(); ++I)
			{
				FFix F;
				F.Ism = *It;
				F.Instance = I;
				F.Kind = It->GetStaticMesh() == Bar ? ELightFixtureKind::Bar : ELightFixtureKind::Panel;
				It->GetInstanceTransform(I, F.T, true);
				G.Fixes.Add(F);
			}
		}
	}

	static void ShowPlatesWhileStopped(bool bShow)
	{
		for (TActorIterator<ALightFixture> It(W()); It; ++It)
		{
			It->SetShownWhileStoppedForTest(bShow);
		}
	}

	static void HideBodies(bool bHide)
	{
		for (const FFix& F : G.Fixes)
		{
			if (ALightFixture* A = F.Actor.Get())
			{
				A->GetBody()->SetVisibility(!bHide);
				A->GetPost()->SetVisibility(!bHide && A->PostLength > 0.f);
			}
			else if (UInstancedStaticMeshComponent* C = F.Ism.Get())
			{
				C->SetVisibility(!bHide);
			}
		}
	}

	static void SetLightOn(ALight* L, bool bOn)
	{
		UWorld* World = W();
		ALightGroupDevice* D = World ? GroupOf(World, L) : nullptr;
		if (G.bArea && D)
		{
			if (bOn) { D->PowerOn(); } else { D->PowerOff(); }
		}
		else if (L && L->GetLightComponent())
		{
			L->GetLightComponent()->SetVisibility(bOn);
		}
	}

	// --- 1: every light has its fixture, no lit plate without one ---

	static void CheckInventory()
	{
		UWorld* World = W();
		TArray<ALight*> Lights;
		GatherLights(World, Lights);
		int32 Ok = 0, LeftOut = 0;
		FString Bad;
		double Largest = 0.0;
		for (const ALight* L : Lights)
		{
			double Best = TNumericLimits<double>::Max();
			for (TActorIterator<ALightFixture> It(World); It; ++It)
			{
				if (It->Light == L)
				{
					Best = FMath::Min(Best, FVector::Dist(It->GetPlateCentre(), L->GetActorLocation()));
				}
			}
			if (Best <= 60.0)
			{
				++Ok;
				Largest = FMath::Max(Largest, Best);
				continue;
			}
			G.Unserved.Add(const_cast<ALight*>(L));
			// Could it have one? A ceiling within 6.6 m above it on a free vertical line (within 60 cm is the same line).
			double CeilZ = 0.0;
			FString What;
			const int32 Ceil = CeilingAbove(World, L->GetActorLocation(), CeilZ, What);
			const double Above = CeilZ - L->GetActorLocation().Z;
			const FString Where = FString::Printf(TEXT("%s at %s (%s)"), *LabelOf(L), *L->GetActorLocation().ToCompactString(),
				Best < TNumericLimits<double>::Max() ? *FString::Printf(TEXT("its plate %.0f cm from it"), Best) : TEXT("no fixture"));
			if (Ceil == 1 && Above <= 660.0)
			{
				Bad += FString::Printf(TEXT("%s%s, a ceiling %.0f cm above it on a free line"), Bad.IsEmpty() ? TEXT("") : TEXT("; "), *Where, Above);
			}
			else
			{
				++LeftOut;
				Note(FString::Printf(TEXT("LEFT OUT %s: %s"), *Where, Ceil == 1 ? *FString::Printf(TEXT("its ceiling %.0f cm above it, more than 6.6 m"), Above)
					: (Ceil == 2 ? *FString::Printf(TEXT("its vertical line meets %s %.0f cm above it before a ceiling"), *What, Above) : *What)));
			}
		}
		if (Lights.Num() == 0)
		{
			// A map with no light of a light group (areas 1 and 4): nothing to serve, left out and not failed.
			Note(FString::Printf(TEXT("LEFT OUT 1 every light that could have a fixture has one: %s has no light of a light group"), *MapShort(World)));
		}
		else
		{
			Check(Ok + LeftOut == Lights.Num(), FString::Printf(TEXT("1 every light that could have a fixture has one: %d of %d lights of the light groups have their fixture's plate within 60 cm (largest %.1f cm), %d left out by the rules (LEFT OUT lines, not failures)%s%s"),
				Ok, Lights.Num(), Largest, LeftOut, Bad.IsEmpty() ? TEXT("") : TEXT("; could and have none: "), *Bad));
		}
		int32 LitPlates = 0, Orphans = 0;
		for (TActorIterator<ALightFixture> It(World); It; ++It)
		{
			if (It->GetPlate()->IsVisible())
			{
				++LitPlates;
				const ULightComponent* C = It->Light ? It->Light->GetLightComponent() : nullptr;
				Orphans += C && C->IsVisible() && Lights.Contains(It->Light.Get()) ? 0 : 1;
			}
		}
		Check(Orphans == 0, FString::Printf(TEXT("1 no lit plate stands without a light: %d plates lit, %d without a lit light of a group"), LitPlates, Orphans));
		int32 ByKind[3] = { 0, 0, 0 }, Dead = 0, Dressing = 0;
		for (const FFix& F : G.Fixes)
		{
			++ByKind[static_cast<int32>(F.Kind)];
			Dead += (!F.Actor.IsValid() || !F.Actor->Light) ? 1 : 0;
			Dressing += F.Ism.IsValid() ? 1 : 0;
		}
		Note(FString::Printf(TEXT("FIXTURES %s: %d (bars %d, panels %d, wall lights %d), %d dead of which %d the dressing's; %d lights"), *MapShort(World), G.Fixes.Num(), ByKind[0], ByKind[1], ByKind[2],
			Dead, Dressing, Lights.Num()));
	}

	// --- clear of the rest ---

	static void CheckClear()
	{
		UWorld* World = W();
		TArray<FPiece> Pieces;
		GatherPieces(World, true, Pieces);
		TArray<FBox> Travel;
		TravelBoxes(World, 0.0, Travel);
		int32 SameFacing = 0, Low = 0, InTravel = 0, Colliding = 0, Meets = 0;
		FString SameAt, LowAt, TravelAt, CollideAt, MeetsAt;
		double OppositeArea = 0.0;
		FCollisionQueryParams Params(TEXT("TlsLampClear"), true, Pawn());
		TArray<FTri> Mine, Other;
		const double CosTol = FMath::Cos(FMath::DegreesToRadians(1.0));
		for (const FFix& F : G.Fixes)
		{
			// The fixture's own faces: the body's, and the plate's (an actor's).
			Tris(ALightFixture::GetBodyMeshOf(F.Kind), F.T, Mine);
			// A hanging panel's post is the fixture's too.
			const ALightFixture* Owner = F.Actor.Get();
			const double PostCm = Owner ? Owner->PostLength : 0.0;
			if (PostCm > 0.0 && Owner->GetPost())
			{
				TArray<FTri> PostTris;
				Tris(ALightFixture::GetPostMesh(), Owner->GetPost()->GetComponentTransform(), PostTris);
				Mine.Append(PostTris);
			}
			TArray<FTri> PlateTris;
			Tris(ALightFixture::GetPlateMeshOf(F.Kind), F.T, PlateTris);
			const FBox Box = BodyBox(F.Kind).TransformBy(F.T);
			double Same = 0.0;
			FVector At = FVector::ZeroVector;
			auto Compare = [&](const TArray<FTri>& A, const TArray<FTri>& B)
			{
				for (const FTri& X : A)
				{
					const FBox XB = FBox(TArray<FVector>{ X.A, X.B, X.C }).ExpandBy(1.0);
					for (const FTri& Y : B)
					{
						const double Dot = FVector::DotProduct(X.N, Y.N);
						if (FMath::Abs(Dot) < CosTol)
						{
							continue;
						}
						const double DA = FMath::Abs(FVector::DotProduct(X.N, Y.A) - X.D);
						const double DB = FMath::Abs(FVector::DotProduct(X.N, Y.B) - X.D);
						const double DC = FMath::Abs(FVector::DotProduct(X.N, Y.C) - X.D);
						if (FMath::Max3(DA, DB, DC) >= 1.0 || !XB.Intersect(FBox(TArray<FVector>{ Y.A, Y.B, Y.C })))
						{
							continue;
						}
						// Overlap in the plane, by sampling X's triangle on a 1 cm grid of its own (small faces).
						FVector U, V;
						X.N.FindBestAxisVectors(U, V);
						auto Inside = [&](const FVector& P)
						{
							const FVector2D Q(FVector::DotProduct(P, U), FVector::DotProduct(P, V));
							const FVector2D T0(FVector::DotProduct(Y.A, U), FVector::DotProduct(Y.A, V));
							const FVector2D T1(FVector::DotProduct(Y.B, U), FVector::DotProduct(Y.B, V));
							const FVector2D T2(FVector::DotProduct(Y.C, U), FVector::DotProduct(Y.C, V));
							const double D0 = FVector2D::CrossProduct(T1 - T0, Q - T0), D1 = FVector2D::CrossProduct(T2 - T1, Q - T1), D2 = FVector2D::CrossProduct(T0 - T2, Q - T2);
							return (D0 >= 0 && D1 >= 0 && D2 >= 0) || (D0 <= 0 && D1 <= 0 && D2 <= 0);
						};
						double Area = 0.0;
						const double Ab = (X.B - X.A).Size(), Ac = (X.C - X.A).Size();
						const int32 N = FMath::Clamp(FMath::CeilToInt(FMath::Max(Ab, Ac)), 2, 200);
						const double Cell = 0.5 * FVector::CrossProduct(X.B - X.A, X.C - X.A).Size() / (0.5 * N * N);
						for (int32 I = 0; I < N; ++I)
						{
							for (int32 J = 0; I + J < N; ++J)
							{
								const FVector P = X.A + (X.B - X.A) * ((I + 0.33) / N) + (X.C - X.A) * ((J + 0.33) / N);
								Area += Inside(P) ? Cell : 0.0;
							}
						}
						if (Area < 1.0)
						{
							continue;
						}
						if (Dot > 0.0)
						{
							Same += Area;
							At = (X.A + X.B + X.C) / 3.0;
						}
						else
						{
							OppositeArea += Area;
						}
					}
				}
			};
			for (const FPiece& P : Pieces)
			{
				const UStaticMeshComponent* C = P.Component.Get();
				if (!C || !P.Box.Intersect(Box.ExpandBy(2.0)))
				{
					continue;
				}
				const bool bOwn = (F.Actor.IsValid() && C->GetOwner() == F.Actor.Get()) || (F.Ism.IsValid() && C == F.Ism.Get() && P.Instance == F.Instance);
				if (bOwn)
				{
					// The plate against its own body (the modelling session put it 2 cm in front of its diffuser).
					if (F.Actor.IsValid() && C == F.Actor->GetPlate())
					{
						Compare(PlateTris, Mine);
					}
					continue;
				}
				PieceTris(P, Other);
				Compare(Mine, Other);
				Compare(PlateTris, Other);
				// Nothing of another piece in the fixture's box, nor in its post's.
				TArray<FBox> Boxes = { BodyBox(F.Kind) };
				if (PostCm > 0.0)
				{
					Boxes.Add(FBox(FVector(-10.0, -10.0, 0.0), FVector(10.0, 10.0, PostCm)));
				}
				bool bMet = false;
				for (int32 BoxIndex = 0; BoxIndex < Boxes.Num() && !bMet; ++BoxIndex)
				{
					const FBox Inner(Boxes[BoxIndex].Min + FVector(0.3), Boxes[BoxIndex].Max - FVector(0.3));
					for (const FTri& Tr : Other)
					{
						if (TriMeetsBox(F.T.InverseTransformPosition(Tr.A) - Inner.GetCenter(), F.T.InverseTransformPosition(Tr.B) - Inner.GetCenter(),
							F.T.InverseTransformPosition(Tr.C) - Inner.GetCenter(), Inner.GetExtent()))
						{
							++Meets;
							MeetsAt += FString::Printf(TEXT("%s%s%s meets %s"), MeetsAt.IsEmpty() ? TEXT("") : TEXT("; "), *F.Describe(), BoxIndex == 0 ? TEXT("") : TEXT(" (its post)"), *P.Describe());
							bMet = true;
							break;
						}
					}
				}
			}
			if (Same > 0.0)
			{
				++SameFacing;
				SameAt += FString::Printf(TEXT("%s%s: %.1f cm2 at %s"), SameAt.IsEmpty() ? TEXT("") : TEXT("; "), *F.Describe(), Same, *At.ToCompactString());
			}
			// Below 2.2 m over a floor.
			FHitResult Hit;
			const FVector From(Box.GetCenter().X, Box.GetCenter().Y, Box.Min.Z - 1.0);
			const double LowLimit = PostCm > 0.0 ? 230.0 : 220.0;
			if (World->LineTraceSingleByChannel(Hit, From, From - FVector(0, 0, 3000.0), ECC_Visibility, Params) && Box.Min.Z - Hit.ImpactPoint.Z < LowLimit)
			{
				++Low;
				LowAt += FString::Printf(TEXT("%s%s %.0f cm over the floor"), LowAt.IsEmpty() ? TEXT("") : TEXT("; "), *F.Describe(), Box.Min.Z - Hit.ImpactPoint.Z);
			}
			const FBox PostWorld = PostCm > 0.0 ? FBox(FVector(-10.0, -10.0, 0.0), FVector(10.0, 10.0, PostCm)).TransformBy(F.T) : FBox(ForceInit);
			for (const FBox& T : Travel)
			{
				if (T.Intersect(Box) || (PostWorld.IsValid && T.Intersect(PostWorld)))
				{
					++InTravel;
					TravelAt += FString::Printf(TEXT("%s%s"), TravelAt.IsEmpty() ? TEXT("") : TEXT("; "), *F.Describe());
					break;
				}
			}
			// No collision and no navigation.
			TArray<const UPrimitiveComponent*> Prims;
			if (const ALightFixture* A = F.Actor.Get())
			{
				Prims = { A->GetBody(), A->GetPlate(), A->GetPost() };
			}
			else if (const UInstancedStaticMeshComponent* C = F.Ism.Get())
			{
				Prims = { C };
			}
			for (const UPrimitiveComponent* P : Prims)
			{
				if (P && (P->GetCollisionEnabled() != ECollisionEnabled::NoCollision || P->CanEverAffectNavigation()))
				{
					++Colliding;
					CollideAt += FString::Printf(TEXT("%s%s (%s)"), CollideAt.IsEmpty() ? TEXT("") : TEXT("; "), *F.Describe(), *GetNameSafe(P));
				}
			}
		}
		const int32 N = G.Fixes.Num();
		Check(N > 0 && SameFacing == 0, FString::Printf(TEXT("1 clear: no face of the %d fixtures within 1 cm of the plane of a face it overlaps and faces the same way as (%d with one%s%s; back to back or face to face: %.1f cm2, unseen)"),
			N, SameFacing, SameAt.IsEmpty() ? TEXT("") : TEXT(": "), *SameAt, OppositeArea));
		Check(Meets == 0, FString::Printf(TEXT("1 clear: no triangle of another piece inside a fixture's body box (%d%s%s)"), Meets, MeetsAt.IsEmpty() ? TEXT("") : TEXT(": "), *MeetsAt));
		Check(Low == 0, FString::Printf(TEXT("1 clear: none below 2.2 m over a walked floor, no hanging panel below 2.3 m (%d%s%s)"), Low, LowAt.IsEmpty() ? TEXT("") : TEXT(": "), *LowAt));
		Check(InTravel == 0, FString::Printf(TEXT("1 clear: none in a door's, a hatch's or a panel's travel (%d travel boxes; %d%s%s)"), Travel.Num(), InTravel, TravelAt.IsEmpty() ? TEXT("") : TEXT(": "), *TravelAt));
		Check(Colliding == 0, FString::Printf(TEXT("1 clear: no collision and no navigation on any fixture's component (%d%s%s)"), Colliding, CollideAt.IsEmpty() ? TEXT("") : TEXT(": "), *CollideAt));
	}

	// --- area: the pitch, the plan ---

	static int64 ReferenceHash(int32 Act)
	{
		// The layout hashes of the four areas at their first seeds (tls.WallCheck's, tls.BackdropCheck's, tls.DoorCheck's reference).
		switch (Act)
		{
		case 1: return static_cast<int64>(0x7f1032152054f0a3ull);
		case 2: return static_cast<int64>(0xf2a87c443cf7c500ull);
		case 3: return static_cast<int64>(0xf7db963f34395881ull);
		case 4: return static_cast<int64>(0x6cf097ae1c4679cfull);
		default: return 0;
		}
	}

	static void CheckAreaDressing()
	{
		const AAreaGenerator* A = Gen();
		UWorld* World = W();
		if (!A || !World)
		{
			Check(false, TEXT("area: no area generator"));
			return;
		}
		const int64 Ref = ReferenceHash(A->GetAct());
		Check(Ref != 0 && A->GetLayoutHash() == Ref && A->bLastValidationPassed && A->LastSeedsTried == 1,
			FString::Printf(TEXT("area: the layout hash %016llx is the reference's %016llx, the validation passed at the first seed (%s, seeds tried %d)"),
				static_cast<uint64>(A->GetLayoutHash()), static_cast<uint64>(Ref), A->bLastValidationPassed ? TEXT("passed") : TEXT("FAILED"), A->LastSeedsTried));
		Check(A->LastDressingReport.Contains(TEXT("fixtures: lamp bars")), FString::Printf(TEXT("area: the DRESSING line gives the fixtures (%s)"),
			*A->LastDressingReport.Mid(FMath::Max(0, A->LastDressingReport.Find(TEXT("fixtures:"))))));
		// Each dead fixture under a ceiling (the ceiling's underside within 1 cm above its mounting face), so none on a catwalk or in a hall.
		FCollisionQueryParams Params(TEXT("TlsLampArea"), true, Pawn());
		int32 Under = 0, NotUnder = 0, Midway = 0, NotMidway = 0, Twice = 0, PastExit = 0;
		FString NotUnderAt, NotMidwayAt;
		TArray<FVector> All;
		for (const TArray<FTransform>* Arr : { &A->DressLampBars, &A->DressLampPanels })
		{
			for (const FTransform& T : *Arr)
			{
				const FVector P = T.GetLocation();
				FHitResult Hit;
				const bool bHit = World->LineTraceSingleByChannel(Hit, P - FVector(0, 0, 50.0), P + FVector(0, 0, 500.0), ECC_Visibility, Params);
				if (bHit && FMath::Abs(Hit.ImpactPoint.Z - P.Z) <= 1.0)
				{
					++Under;
				}
				else
				{
					++NotUnder;
					NotUnderAt += FString::Printf(TEXT(" %s"), *P.ToCompactString());
				}
				// Midway between two beams: the nearest beam crossing its axis half a beam spacing away.
				const FVector Ax = T.GetUnitAxis(EAxis::X);
				double Nearest = TNumericLimits<double>::Max();
				for (const FTransform& B : A->DressCeilingBeams)
				{
					const FVector D = B.GetLocation() - P;
					if (FMath::Abs(FVector::DotProduct(D, FVector::CrossProduct(Ax, FVector::UpVector))) <= 0.5 * A->DressBeamLength * B.GetScale3D().Y + 1.0)
					{
						Nearest = FMath::Min(Nearest, FMath::Abs(FVector::DotProduct(D, Ax)));
					}
				}
				if (FMath::Abs(Nearest - 0.5 * A->DressBeamSpacing) <= 1.0 || A->DressBeamSpacing <= 0.f)
				{
					++Midway;
				}
				else
				{
					++NotMidway;
					NotMidwayAt += FString::Printf(TEXT(" %s (%.0f cm)"), *P.ToCompactString(), Nearest);
				}
				for (const FVector& Q : All)
				{
					Twice += FVector::Dist2D(P, Q) < 200.0 ? 1 : 0;
				}
				All.Add(P);
				for (TActorIterator<AAreaExit> It(World); It; ++It)
				{
					const UBoxComponent* V = It->GetVolume();
					const FVector F = It->GetActorForwardVector();
					const FVector D = P - V->GetComponentLocation();
					const FVector Ext = V->GetScaledBoxExtent();
					if (FMath::Abs(FVector::DotProduct(D, It->GetActorRightVector())) <= Ext.Y + 50.0 && FVector::DotProduct(D, F) > -Ext.X - 60.0
						&& FVector::DotProduct(D, F) < Ext.X + It->RunPastExit + 100.0)
					{
						++PastExit;
					}
				}
			}
		}
		const int32 Count = A->DressLampBars.Num() + A->DressLampPanels.Num();
		Check(Count > 0 && NotUnder == 0, FString::Printf(TEXT("area: every dead fixture (%d: %d bars, %d panels) right under a ceiling (none on a catwalk or in a hall) (%d not%s)"), Count,
			A->DressLampBars.Num(), A->DressLampPanels.Num(), NotUnder, *NotUnderAt));
		Check(NotMidway == 0, FString::Printf(TEXT("area: every dead fixture midway between two beams (%d of %d%s%s)"), Midway, Count, NotMidwayAt.IsEmpty() ? TEXT("") : TEXT("; not:"), *NotMidwayAt));
		// The pitch: along each corridor the next bar FixturePitchM on, where none was dropped or refused.
		TArray<double> Gaps;
		for (const FTransform& T : A->DressLampBars)
		{
			double Best = TNumericLimits<double>::Max();
			for (const FTransform& U : A->DressLampBars)
			{
				const FVector D = U.GetLocation() - T.GetLocation();
				if (!D.IsNearlyZero() && FMath::Abs(FVector::DotProduct(D.GetSafeNormal(), T.GetUnitAxis(EAxis::X))) > 0.999)
				{
					Best = FMath::Min(Best, D.Size());
				}
			}
			if (Best < TNumericLimits<double>::Max())
			{
				Gaps.Add(Best);
			}
		}
		Gaps.Sort();
		const double Pitch = A->FixturePitchM * 100.0;
		const int32 AtPitch = Gaps.FilterByPredicate([Pitch](double X) { return FMath::Abs(X - Pitch) <= 1.0; }).Num();
		Check(Twice == 0 && Gaps.Num() > 0 && Gaps[0] >= Pitch - 1.0 && AtPitch * 2 >= Gaps.Num(),
			FString::Printf(TEXT("area: the bars at the pitch: no two within 2 m (%d), nearest neighbours along a corridor %d, the closest %.0f cm, %d at %.0f cm (the rest farther: a place dropped or refused)"),
				Twice, Gaps.Num(), Gaps.Num() ? Gaps[0] : -1.0, AtPitch, Pitch));
		Check(PastExit == 0, FString::Printf(TEXT("area: no fixture past the exit's trigger, in the exit corridor (%d)"), PastExit));
		// The groups' fixtures: one at each light under a ceiling (their lights at the planner's height: Part 0).
		int32 GroupLights = 0, Served = 0;
		double Horizontal = 0.0, Vertical = 0.0;
		for (TActorIterator<ALightGroupDevice> It(World); It; ++It)
		{
			if (It->ActorHasTag(AAreaInfo::BeaconTag))
			{
				continue;
			}
			for (const ALight* L : It->Lights)
			{
				++GroupLights;
				for (TActorIterator<ALightFixture> F(World); F; ++F)
				{
					if (F->Light == L)
					{
						++Served;
						const FVector D = F->GetPlateCentre() - L->GetActorLocation();
						Horizontal = FMath::Max(Horizontal, D.Size2D());
						Vertical = FMath::Max(Vertical, FMath::Abs(D.Z));
					}
				}
			}
		}
		Note(FString::Printf(TEXT("area: the groups' lights %d, with a fixture %d; the plate at most %.1f cm across from its light and %.1f cm above it"), GroupLights, Served, Horizontal, Vertical));
	}

	// --- the steps ---

	static void AddLitCase(TArray<FStep>& S, int32 Index)
	{
		const FString Tag = FString::Printf(TEXT("Lit%d"), Index);
		S.Add(Do(Tag + TEXT(": pose, the light on"), [Index]()
		{
			ALightFixture* F = G.Lit[Index].Get();
			const FPose& P = G.LitPoses[Index];
			ResumeTime();
			SetLightOn(F->Light, true);
			StandAt(P.Stand, P.Look);
			Note(FString::Printf(TEXT("lit case %d: %s %s seen from %.0f cm (stand %s)"), Index, KindName(F->Kind), *LabelOf(F), P.Distance, *P.Stand.ToCompactString()));
			G.StillTicks = 0;
			return 1.0f;
		}));
		S.Add(WaitStill(Tag));
		AddShot(S, Tag + TEXT("_On"));
		S.Add(Do(Tag + TEXT(": plate hidden"), [Index]() { G.Lit[Index]->SetPlateHiddenForTest(true); return 0.3f; }));
		AddShot(S, TEXT("_") + Tag + TEXT("_OnHidden"));
		S.Add(Do(Tag + TEXT(": measure, the light off"), [Index, Tag]()
		{
			ALightFixture* F = G.Lit[Index].Get();
			F->SetPlateHiddenForTest(false);
			const FShot* A = G.Shots.Find(Tag + TEXT("_On"));
			const FShot* B = G.Shots.Find(TEXT("_") + Tag + TEXT("_OnHidden"));
			FFix Fx;
			Fx.Actor = F;
			Fx.Kind = F->Kind;
			Fx.T = F->GetActorTransform();
			int32 Plate = 0, Weak = 0, Above = 0, MinDiff = 255, MaxLevel = 0, Covered = 0;
			int32 Mask = 0;
			if (A && B && A->Pixels.Num() == B->Pixels.Num())
			{
				// Over the plate's own pixels only: around it the room's metal ceiling reflects what is bright, plate or not.
				const TArray<int32> Pixels = PlateMask(F, A->Width, A->Height);
				Mask = Pixels.Num();
				for (const int32 I : Pixels)
				{
					{
						const int32 D = Level(A->Pixels[I]) - Level(B->Pixels[I]);
						if (FMath::Abs(D) <= 5)
						{
							continue;
						}
						// Darker with the plate than without: what the plate covers is brighter than it there (its own cells' walls,
						// lit by its light behind the plate, which covers them whenever the light is on). Counted apart.
						if (D < 0)
						{
							++Covered;
							continue;
						}
						++Plate;
						Weak += D < 60 ? 1 : 0;
						MinDiff = FMath::Min(MinDiff, D);
						MaxLevel = FMath::Max(MaxLevel, Level(A->Pixels[I]));
						Above += Level(A->Pixels[I]) > 240 ? 1 : 0;
					}
				}
			}
			Check(Plate >= 20 && Weak * 100 <= Plate && Above == 0, FString::Printf(TEXT("lit means lit (%s, %.0f cm): over the %d pixels the plate covers on screen it shows on %d, %d of them under 60 levels above the shot with the plate hidden (1%% allowed), the least %d; the brightest %d (none above 240: %d); %d pixels darker with the plate (what it covers is brighter: its cells' walls lit behind it), apart"),
				KindName(F->Kind), G.LitPoses[Index].Distance, Mask, Plate, Weak, MinDiff, MaxLevel, Above, Covered));
			SetLightOn(F->Light, false);
			return 0.3f;
		}));
		AddShot(S, TEXT("_") + Tag + TEXT("_Off"));
		S.Add(Do(Tag + TEXT(": plate hidden, light off"), [Index]()
		{
			ALightFixture* F = G.Lit[Index].Get();
			Check(!F->IsLit() && !F->GetPlate()->IsVisible(), FString::Printf(TEXT("lit means lit (%s): the light off, the plate dark at once"), KindName(F->Kind)));
			F->SetPlateHiddenForTest(true);
			return 0.3f;
		}));
		AddShot(S, TEXT("_") + Tag + TEXT("_OffHidden"));
		S.Add(Do(Tag + TEXT(": compare, the light on again"), [Index, Tag]()
		{
			ALightFixture* F = G.Lit[Index].Get();
			F->SetPlateHiddenForTest(false);
			const FShot* A = G.Shots.Find(TEXT("_") + Tag + TEXT("_Off"));
			const FShot* B = G.Shots.Find(TEXT("_") + Tag + TEXT("_OffHidden"));
			FFix Fx;
			Fx.Actor = F;
			Fx.Kind = F->Kind;
			Fx.T = F->GetActorTransform();
			int32 Differ = 0, Largest = 0, Count = 0;
			if (A && B && A->Pixels.Num() == B->Pixels.Num())
			{
				const FIntRect R = ScreenRect(Fx, A->Width, A->Height, 10);
				for (int32 Y = R.Min.Y; Y <= R.Max.Y; ++Y)
				{
					for (int32 X = R.Min.X; X <= R.Max.X; ++X)
					{
						const int32 I = Y * A->Width + X;
						const int32 D = FMath::Abs(Level(A->Pixels[I]) - Level(B->Pixels[I]));
						++Count;
						Differ += D > 3 ? 1 : 0;
						Largest = FMath::Max(Largest, D);
					}
				}
			}
			Check(Count > 0 && Differ == 0, FString::Printf(TEXT("lit means lit (%s): with its light off the two shots are one over the fixture (%d pixels, %d differ by more than 3 levels, the frames' own noise, largest %d)"),
				KindName(F->Kind), Count, Differ, Largest));
			SetLightOn(F->Light, true);
			return 0.5f;
		}));
	}

	static void AddCapture(TArray<FStep>& S, const FString& Key, int32 Pose, bool bPlates, bool bHideBodies)
	{
		S.Add(Do(Key + TEXT(": pose"), [Pose, bPlates, bHideBodies]()
		{
			ResumeTime();
			const FPose& P = G.CapPoses[Pose];
			StandAt(P.Stand, P.Look);
			ShowPlatesWhileStopped(bPlates);
			HideBodies(bHideBodies);
			return 0.8f;
		}));
		S.Add(Do(Key + TEXT(": Stop"), []() { const ULidarScanComponent* L = Lidar(); G.ScanCountBefore = L ? L->GetScanCount() : 0; StopTime(); return 0.f; }));
		S.Add(WaitFor(Key + TEXT(": the first scan"), []() { const ULidarScanComponent* L = Lidar(); return L && L->GetScanCount() > G.ScanCountBefore; }, 5.f, [Key, bPlates]()
		{
			if (bPlates && G.Lit.Num() > 0 && G.Lit[0].IsValid())
			{
				Check(G.Lit[0]->GetPlate()->IsVisible(), FString::Printf(TEXT("%s: for the test, the plates shown while Stopped"), *Key));
			}
			return 0.3f;
		}));
		S.Add(Do(Key + TEXT(": read the depth"), [Key]()
		{
			TArray<float> Depth;
			int32 DW = 0, DH = 0;
			FLidarScanContext Context;
			const ULidarScanComponent* L = Lidar();
			const bool bOk = L && L->ReadNewestScanDepth(Depth, DW, DH, Context);
			Note(FString::Printf(TEXT("%s: scan %d depth %d x %d read %d"), *Key, Context.ScanIndex, DW, DH, bOk ? 1 : 0));
			G.Depths.Add(Key, Depth);
			ResumeTime();
			ShowPlatesWhileStopped(false);
			HideBodies(false);
			return 1.0f;
		}));
	}

	static void Compare(const FString& Base, const FString& With, bool bSame, const FString& What)
	{
		const TArray<float>* A = G.Depths.Find(Base);
		const TArray<float>* B = G.Depths.Find(With);
		int32 Differ = 0;
		double Largest = 0.0;
		if (A && B && A->Num() == B->Num())
		{
			for (int32 I = 0; I < A->Num(); ++I)
			{
				const double D = FMath::Abs((*A)[I] - (*B)[I]);
				Differ += D > 0.5 ? 1 : 0;
				Largest = FMath::Max(Largest, D);
			}
		}
		const bool bRead = A && B && A->Num() > 1000 && A->Num() == B->Num();
		Check(bRead && (bSame ? Differ == 0 : Differ >= 20), FString::Printf(TEXT("never in a scan: %s (%d texels, %d differ by more than 0.5 cm, largest %.1f cm)"), *What, A ? A->Num() : -1, Differ, Largest));
	}

	static bool Tick(float)
	{
		if (FPlatformTime::Seconds() < G.WaitUntil)
		{
			return true;
		}
		if (!G.Steps.IsValidIndex(G.Next))
		{
			if (G.ShotHandle.IsValid())
			{
				UGameViewportClient::OnScreenshotCaptured().Remove(G.ShotHandle);
				G.ShotHandle.Reset();
			}
			if (G.PostTick.IsValid())
			{
				FWorldDelegates::OnWorldPostActorTick.Remove(G.PostTick);
				G.PostTick.Reset();
			}
			ShowPlatesWhileStopped(false);
			HideBodies(false);
			UE_LOG(LogTheLastShift, Display, TEXT("LampCheck summary (%s) in %s: %d checks passed, %d failed."), G.Failed ? TEXT("FAIL") : TEXT("PASS"), *MapShort(W()), G.Passed, G.Failed);
			G.Ticker.Reset();
			return false;
		}
		FStep& Step = G.Steps[G.Next];
		if (Step.Until)
		{
			if (G.StepStarted < 0.0)
			{
				G.StepStarted = FPlatformTime::Seconds();
			}
			if (!Step.Until())
			{
				if (FPlatformTime::Seconds() - G.StepStarted > Step.Timeout)
				{
					Check(false, Step.Label + TEXT(" (timed out)"));
					G.StepStarted = -1.0;
					++G.Next;
				}
				return true;
			}
			G.StepStarted = -1.0;
		}
		++G.Next;
		const float Wait = Step.Run ? Step.Run() : 0.f;
		G.WaitUntil = FPlatformTime::Seconds() + Wait;
		return true;
	}

	/** Prologue_Home's four views of tls.Views lights (Brief 15), at eye height. */
	struct FHomeView { const TCHAR* Name; double X, Y; FVector Look; };
	static TArray<FHomeView> HomeViews()
	{
		return { { TEXT("PrintRoom"), 740.0, 0.0, FVector(0.0, 0.0, 0.0) }, { TEXT("Corridor"), 860.0, 0.0, FVector(2810.0, 0.0, 0.0) },
			{ TEXT("MonitorRoom"), 1810.0, 220.0, FVector(1810.0, 1570.0, 0.0) }, { TEXT("Hangar"), 2880.0, 0.0, FVector(5830.0, 0.0, 0.0) } };
	}

	static FString LevelsFile() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Brief38"), TEXT("HomeLevels_Before.txt")); }

	static void AddHomeLevels(TArray<FStep>& S)
	{
		for (const FHomeView& V : HomeViews())
		{
			S.Add(Do(FString(TEXT("levels: ")) + V.Name, [V]()
			{
				ACharacter* P = Pawn();
				APlayerController* C = PC();
				UWorld* World = W();
				if (P && C && World)
				{
					FHitResult Hit;
					FCollisionQueryParams Params(TEXT("TlsLampLevels"), false, P);
					const double Half = P->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
					const FVector From(V.X, V.Y, FMath::Max(P->GetActorLocation().Z, Half) + 150.0);
					double Z = P->GetActorLocation().Z;
					if (World->LineTraceSingleByChannel(Hit, From, From - FVector(0, 0, 2000.0), ECC_Visibility, Params))
					{
						Z = Hit.ImpactPoint.Z + Half + 2.0;
					}
					P->SetActorLocation(FVector(V.X, V.Y, Z), false, nullptr, ETeleportType::TeleportPhysics);
					P->GetCharacterMovement()->StopMovementImmediately();
					const FVector Eye = P->GetPawnViewLocation();
					C->SetControlRotation((FVector(V.Look.X, V.Look.Y, Eye.Z) - Eye).Rotation());
				}
				return 1.0f;
			}));
			S.Add(Do(FString(TEXT("levels: lights in view ")) + V.Name, []()
			{
				// A view whose lights moved into fixtures: a light moved by tls.Lamp.Place seen from the eye on a free line.
				bool bMoved = false;
				const ACharacter* P = Pawn();
				UWorld* World = W();
				if (P && World)
				{
					const FVector Eye = P->GetPawnViewLocation();
					FCollisionQueryParams Params(TEXT("TlsLampViewLights"), true, P);
					for (TActorIterator<ALightFixture> It(World); It; ++It)
					{
						FHitResult Hit;
						bMoved |= It->bLightMoved && It->Light && !World->LineTraceSingleByChannel(Hit, Eye, It->Light->GetActorLocation(), ECC_Visibility, Params);
					}
				}
				G.ViewMoved.Add(bMoved);
				return 0.f;
			}));
			AddShot(S, FString(TEXT("Levels_")) + V.Name + (G.bLevelsOnly ? TEXT("_Before") : TEXT("_After")));
		}
		S.Add(Do(TEXT("levels: measure"), []()
		{
			TArray<double> Now;
			for (const FHomeView& V : HomeViews())
			{
				const FShot* Sh = G.Shots.Find(FString(TEXT("Levels_")) + V.Name + (G.bLevelsOnly ? TEXT("_Before") : TEXT("_After")));
				Now.Add(Sh ? MeanLuma(*Sh) : -1.0);
			}
			if (G.bLevelsOnly)
			{
				FString Text;
				for (const double L : Now)
				{
					Text += FString::Printf(TEXT("%.3f\n"), L);
				}
				FFileHelper::SaveStringToFile(Text, *LevelsFile());
				Note(FString::Printf(TEXT("LEVELS before: %.1f, %.1f, %.1f, %.1f (saved to %s)"), Now[0], Now[1], Now[2], Now[3], *LevelsFile()));
				return 0.f;
			}
			FString Text;
			TArray<double> Before;
			if (FFileHelper::LoadFileToString(Text, *LevelsFile()))
			{
				TArray<FString> Lines;
				Text.ParseIntoArrayLines(Lines);
				for (const FString& L : Lines)
				{
					Before.Add(FCString::Atod(*L));
				}
			}
			const TArray<FHomeView> Views = HomeViews();
			for (int32 I = 0; I < Views.Num(); ++I)
			{
				const double B = Before.IsValidIndex(I) ? Before[I] : -1.0;
				// A tenth; the corridor's view 15% (its lights moved 26 cm into their bars: declared, the design accepts it and the
				// developer judges by eye).
				const bool bCorridor = FCString::Strcmp(Views[I].Name, TEXT("Corridor")) == 0;
				const bool bMoved = G.ViewMoved.IsValidIndex(I) && G.ViewMoved[I];
				const double Share = bCorridor ? 0.15 : 0.1;
				Check(B > 0.0 && FMath::Abs(Now[I] - B) <= Share * B, FString::Printf(TEXT("2 home lit as before: %s view, mean level %.1f now, %.1f before (%s; %s: %.1f to %.1f)"),
					Views[I].Name, Now[I], B, bMoved ? TEXT("lights moved into fixtures in view") : TEXT("no light moved in view"), bCorridor ? TEXT("the corridor, within 15%") : TEXT("within a tenth"),
					(1.0 - Share) * B, (1.0 + Share) * B));
			}
			return 0.f;
		}));
	}

	static void Start(const TArray<FString>& Args, UWorld* InWorld)
	{
		if (G.Ticker.IsValid())
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("tls.LampCheck is already running."));
			return;
		}
		G = FRun();
		UWorld* World = W();
		if (!World || !Pawn())
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("tls.LampCheck: start it in a play session (a hand-built map or an area)."));
			return;
		}
		G.bLevelsOnly = Args.Contains(TEXT("levels"));
		G.bArea = Gen() != nullptr;
		const FString Map = MapShort(World);
		TArray<FStep>& S = G.Steps;
		UE_LOG(LogTheLastShift, Display, TEXT("LampCheck in %s (%s), LampGlowLevel %.3f"), *Map, G.bArea ? TEXT("an area") : TEXT("a hand-built map"), UTheLastShiftSettings::GetLampGlowLevel());
		if (G.bLevelsOnly)
		{
			AddHomeLevels(S);
			G.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick));
			return;
		}
		S.Add(Do(TEXT("inventory"), []()
		{
			GatherFixes();
			CheckInventory();
			CheckClear();
			if (G.bArea)
			{
				CheckAreaDressing();
			}
			// The fixtures seen lit: one of each kind with a light, each from about 3 m.
			UWorld* World = W();
			bool bKind[3] = { false, false, false };
			for (TActorIterator<ALightFixture> It(World); It; ++It)
			{
				if (!It->Light || bKind[static_cast<int32>(It->Kind)])
				{
					continue;
				}
				FPose P = FindPose(It->GetPlateCentre(), It->GetPlateNormal(), 300.0, 30.0);
				if (!P.bOk)
				{
					P = FindPose(It->GetPlateCentre(), It->GetPlateNormal(), 500.0, 250.0);
				}
				if (!P.bOk)
				{
					continue;
				}
				bKind[static_cast<int32>(It->Kind)] = true;
				G.Lit.Add(*It);
				G.LitPoses.Add(P);
			}
			if (!HasFixtureWithLight())
			{
				// A map whose fixtures all lack a light (areas 1 and 4: no group of lights): nothing to see lit, left out and not failed.
				Note(FString::Printf(TEXT("LEFT OUT lit means lit: %s has no fixture with a light"), *MapShort(World)));
			}
			else
			{
				Check(G.Lit.Num() > 0, FString::Printf(TEXT("lit means lit: %d fixtures with a light seen from about 3 m (one of each kind found: bar %d, panel %d, wall %d)"), G.Lit.Num(),
					bKind[0] ? 1 : 0, bKind[1] ? 1 : 0, bKind[2] ? 1 : 0));
			}
			return 0.f;
		}));
		// Lit means lit: up to three kinds. (Steps are added once the inventory has run: see below.)
		S.Add(Do(TEXT("lit cases"), []()
		{
			TArray<FStep> More;
			for (int32 I = 0; I < G.Lit.Num(); ++I)
			{
				AddLitCase(More, I);
			}
			// Each light left without a fixture, shot for the design (from below it, as near 4 m as the floors allow).
			for (int32 I = 0; I < G.Unserved.Num(); ++I)
			{
				const ALight* L = G.Unserved[I].Get();
				if (!L)
				{
					continue;
				}
				const FVector At = L->GetActorLocation();
				FPose P = FindPose(At, FVector(0.0, 0.0, -1.0), 400.0, 150.0);
				if (!P.bOk)
				{
					P = FindPose(At, FVector(0.0, 0.0, -1.0), 1200.0, 1100.0);
				}
				const FString Name = FString::Printf(TEXT("NoFixture_%s"), *LabelOf(L));
				More.Add(Do(Name + TEXT(": pose"), [P, At, Name]()
				{
					if (P.bOk) { StandAt(P.Stand, At); }
					Note(FString::Printf(TEXT("%s: the light at %s, seen from %.0f cm"), *Name, *At.ToCompactString(), P.bOk ? P.Distance : -1.0));
					return 1.0f;
				}));
				AddShot(More, Name);
			}
			// A dead fixture (an actor): its plate hidden or not, the two shots are one.
			ALightFixture* Dead = nullptr;
			for (TActorIterator<ALightFixture> It(W()); It; ++It)
			{
				if (!It->Light)
				{
					Dead = *It;
					break;
				}
			}
			if (Dead)
			{
				const FPose P = FindPose(Dead->GetPlateCentre(), Dead->GetPlateNormal(), 300.0, 150.0);
				More.Add(Do(TEXT("dead: pose"), [P, Dead]() { StandAt(P.Stand, P.Look); Note(FString::Printf(TEXT("dead: %s from %.0f cm"), *LabelOf(Dead), P.Distance)); G.StillTicks = 0; return 1.0f; }));
				More.Add(WaitStill(TEXT("dead")));
				AddShot(More, TEXT("Dead"));
				More.Add(Do(TEXT("dead: hidden"), [Dead]() { Dead->SetPlateHiddenForTest(true); return 0.3f; }));
				AddShot(More, TEXT("_DeadHidden"));
				More.Add(Do(TEXT("dead: compare"), [Dead]()
				{
					Dead->SetPlateHiddenForTest(false);
					const FShot* A = G.Shots.Find(TEXT("Dead"));
					const FShot* B = G.Shots.Find(TEXT("_DeadHidden"));
					FFix Fx;
					Fx.Actor = Dead;
					Fx.Kind = Dead->Kind;
					Fx.T = Dead->GetActorTransform();
					int32 Differ = 0, Count = 0;
					if (A && B && A->Pixels.Num() == B->Pixels.Num())
					{
						const FIntRect R = ScreenRect(Fx, A->Width, A->Height, 10);
						for (int32 Y = R.Min.Y; Y <= R.Max.Y; ++Y)
						{
							for (int32 X = R.Min.X; X <= R.Max.X; ++X)
							{
								++Count;
								Differ += FMath::Abs(Level(A->Pixels[Y * A->Width + X]) - Level(B->Pixels[Y * A->Width + X])) > 3 ? 1 : 0;
							}
						}
					}
					Check(Count > 0 && Differ == 0 && !Dead->IsLit(), FString::Printf(TEXT("lit means lit: on a dead fixture the two shots are one (%d pixels, %d differ)"), Count, Differ));
					return 0.f;
				}));
			}
			else if (G.bArea)
			{
				const AAreaGenerator* A = Gen();
				Note(FString::Printf(TEXT("dead: the area's dead fixtures are the dressing's bodies alone (%d instances of the bodies, no plate mesh among them)"),
					A ? A->DressLampBars.Num() + A->DressLampPanels.Num() : 0));
			}
			// Never while Stopped: a lit fixture in view, a shot before the first scan.
			if (G.Lit.Num() > 0)
			{
				More.Add(Do(TEXT("stopped: Stop"), []()
				{
					ResumeTime();
					SetLightOn(G.Lit[0]->Light, true);
					StandAt(G.LitPoses[0].Stand, G.LitPoses[0].Look);
					return 1.0f;
				}));
				More.Add(Do(TEXT("stopped: the plate lit, then Stop"), []()
				{
					Check(G.Lit[0]->IsLit(), TEXT("stopped: before the Stop the fixture in view is lit"));
					StopTime();
					for (TObjectIterator<UScanCueWidget> It; It; ++It)
					{
						if (It->GetWorld() == W())
						{
							It->SetRenderOpacity(0.f);
						}
					}
					return 0.2f;
				}));
				AddShot(More, TEXT("Stopped_BeforeScan"));
				More.Add(Do(TEXT("stopped: measure"), []()
				{
					for (TObjectIterator<UScanCueWidget> It; It; ++It)
					{
						if (It->GetWorld() == W())
						{
							It->SetRenderOpacity(1.f);
						}
					}
					const FShot* Sh = G.Shots.Find(TEXT("Stopped_BeforeScan"));
					int32 Max = 0, Over = 0;
					if (Sh)
					{
						for (const FColor& C : Sh->Pixels)
						{
							Max = FMath::Max(Max, Level(C));
							Over += Level(C) > 2 ? 1 : 0;
						}
					}
					const UScanDirectorComponent* D = Director();
					Check(Sh && Max <= 2 && D && D->GetScansThisStop() == 0 && !G.Lit[0]->IsLit(),
						FString::Printf(TEXT("never while Stopped: before the first scan every pixel at most %d levels (2 allowed; %d above; scans %d), the plate hidden"), Max, Over, D ? D->GetScansThisStop() : -1));
					ResumeTime();
					return 1.0f;
				}));
				// Never in a scan: two poses (two fixtures' or one fixture's from two distances), plates shown while Stopped (test
				// only) against without; bodies hidden against shown.
				G.CapPoses.Reset();
				G.CapPoses.Add(G.LitPoses[0]);
				if (G.LitPoses.Num() > 1)
				{
					G.CapPoses.Add(G.LitPoses[1]);
				}
				else
				{
					const FPose Far = FindPose(G.Lit[0]->GetPlateCentre(), G.Lit[0]->GetPlateNormal(), 550.0, 200.0);
					if (Far.bOk)
					{
						G.CapPoses.Add(Far);
					}
				}
				for (int32 Pose = 0; Pose < G.CapPoses.Num(); ++Pose)
				{
					const FString K = FString::Printf(TEXT("Pose%d"), Pose);
					AddCapture(More, K + TEXT("_none"), Pose, false, false);
					AddCapture(More, K + TEXT("_plates"), Pose, true, false);
					AddCapture(More, K + TEXT("_bodies"), Pose, false, true);
					More.Add(Do(K + TEXT(": compare"), [K]()
					{
						Compare(K + TEXT("_none"), K + TEXT("_plates"), true, FString::Printf(TEXT("%s: the scan's depth with the plates shown while Stopped is the depth without them"), *K));
						Compare(K + TEXT("_none"), K + TEXT("_bodies"), false, FString::Printf(TEXT("%s: the depth with the bodies hidden differs where a body stands (20 texels or more): a scan sees the body"), *K));
						return 0.f;
					}));
				}
			}
			else if (!HasFixtureWithLight())
			{
				Note(TEXT("LEFT OUT never while Stopped: no fixture with a light to see lit before the Stop"));
				Note(TEXT("LEFT OUT never in a scan: no fixture with a light to take the two poses from"));
			}
			// The area: a paid group lights its fixtures at once and goes dark at the end of its powered time and at a time jump.
			// An area with no group of lights (areas 1 and 4) has nothing to pay: every check of the group is left out, not failed.
			if (G.bArea && !FindGroup())
			{
				for (const TCHAR* Left : { TEXT("group: the area has a group of lights"), TEXT("group: unpaid, its fixtures dark"), TEXT("group: paid, its fixtures lit at once"),
					TEXT("group: at the end of its powered time its fixtures dark"), TEXT("group: the Stop ends with a time jump (ForceExit Jumped)"),
					TEXT("group: after a time jump the group off and its fixtures dark"), TEXT("group: every frame, each of its plates shown exactly when its light is"),
					TEXT("group: the shots Group_Off and Group_On") })
				{
					Note(FString::Printf(TEXT("LEFT OUT %s: %s has no group of lights"), Left, *MapShort(W())));
				}
			}
			if (G.bArea && FindGroup())
			{
				More.Add(Do(TEXT("group: sample every frame"), []()
				{
					UWorld* World = W();
					for (TActorIterator<ALightGroupDevice> It(World); It; ++It)
					{
						if (!It->ActorHasTag(AAreaInfo::BeaconTag))
						{
							G.Group = *It;
							break;
						}
					}
					ALightGroupDevice* D = G.Group.Get();
					if (!D)
					{
						Check(false, TEXT("group: the area has a group of lights"));
						return 0.f;
					}
					D->PowerOff();
					G.SavedPowered = D->PoweredSeconds;
					D->PoweredSeconds = 3.f;
					G.PostTick = FWorldDelegates::OnWorldPostActorTick.AddLambda([](UWorld* InWorld, ELevelTick, float)
					{
						const ALightGroupDevice* Dv = G.Group.Get();
						if (!Dv || InWorld != W())
						{
							return;
						}
						for (TActorIterator<ALightFixture> It(InWorld); It; ++It)
						{
							if (It->Light && Dv->Lights.Contains(It->Light.Get()))
							{
								const ULightComponent* C = It->Light->GetLightComponent();
								++G.Samples;
								G.Mismatches += (C && C->IsVisible() && !IsStopped()) != It->GetPlate()->IsVisible() ? 1 : 0;
							}
						}
					});
					return 0.5f;
				}));
				AddShot(More, TEXT("Group_Off"));
				More.Add(Do(TEXT("group: paid"), []()
				{
					ALightGroupDevice* D = G.Group.Get();
					int32 Lit = 0, N = 0;
					for (TActorIterator<ALightFixture> It(W()); It; ++It)
					{
						if (It->Light && D->Lights.Contains(It->Light.Get())) { ++N; Lit += It->IsLit() ? 1 : 0; }
					}
					Check(N > 0 && Lit == 0, FString::Printf(TEXT("group: unpaid, its %d fixtures dark (%d lit)"), N, Lit));
					D->PowerOn();
					// Seen from its first fixture.
					for (TActorIterator<ALightFixture> It(W()); It; ++It)
					{
						if (It->Light && D->Lights.Contains(It->Light.Get()))
						{
							const FPose P = FindPose(It->GetPlateCentre(), It->GetPlateNormal(), 400.0, 200.0);
							if (P.bOk) { StandAt(P.Stand, P.Look); }
							break;
						}
					}
					return 0.f;
				}));
				More.Add(Do(TEXT("group: the next frame"), []()
				{
					const ALightGroupDevice* D = G.Group.Get();
					int32 Lit = 0, N = 0;
					for (TActorIterator<ALightFixture> It(W()); It; ++It)
					{
						if (It->Light && D->Lights.Contains(It->Light.Get())) { ++N; Lit += It->IsLit() ? 1 : 0; }
					}
					Check(N > 0 && Lit == N && D->GetLitCount() == D->Lights.Num(), FString::Printf(TEXT("group: paid, its %d fixtures lit at once (%d), its lights %d of %d"), N, Lit, D->GetLitCount(), D->Lights.Num()));
					return 0.5f;
				}));
				AddShot(More, TEXT("Group_On"));
				More.Add(WaitFor(TEXT("group: its powered time ends (3 s for the session)"), []() { return G.Group.IsValid() && !G.Group->IsPowered(); }, 6.f, []()
				{
					int32 Lit = 0;
					for (TActorIterator<ALightFixture> It(W()); It; ++It)
					{
						if (It->Light && G.Group->Lights.Contains(It->Light.Get())) { Lit += It->IsLit() ? 1 : 0; }
					}
					Check(Lit == 0, FString::Printf(TEXT("group: at the end of its powered time its fixtures dark (%d lit)"), Lit));
					G.Group->PowerOn();
					G.SavedBattery = UHomeStateSubsystem::Get(W()) ? UHomeStateSubsystem::Get(W())->GetBatteryFraction() : 1.0;
					G.SavedHome = UHomeStateSubsystem::Get(W()) ? UHomeStateSubsystem::Get(W())->GetHomeSecondsElapsed() : 0.0;
					StopTime();
					return 0.5f;
				}));
				More.Add(Do(TEXT("group: a time jump"), []()
				{
					Check(Director() && Director()->ForceExit(EStopExitReason::Jumped), TEXT("group: the Stop ends with a time jump (ForceExit Jumped)"));
					if (UHomeStateSubsystem* H = UHomeStateSubsystem::Get(W()))
					{
						H->RestoreState(G.SavedBattery, G.SavedHome);
					}
					return 0.f;
				}));
				More.Add(Do(TEXT("group: after the jump"), []()
				{
					int32 Lit = 0;
					for (TActorIterator<ALightFixture> It(W()); It; ++It)
					{
						if (It->Light && G.Group->Lights.Contains(It->Light.Get())) { Lit += It->IsLit() ? 1 : 0; }
					}
					Check(!G.Group->IsPowered() && Lit == 0, FString::Printf(TEXT("group: after a time jump the group off and its fixtures dark (%d lit)"), Lit));
					Check(G.Samples > 100 && G.Mismatches == 0, FString::Printf(TEXT("group: every frame, each of its plates shown exactly when its light is (%d samples, %d not)"), G.Samples, G.Mismatches));
					FWorldDelegates::OnWorldPostActorTick.Remove(G.PostTick);
					G.PostTick.Reset();
					G.Group->PoweredSeconds = G.SavedPowered;
					return 0.f;
				}));
			}
			if (G.bArea)
			{
				// The shots of the dead fixtures: a corridor's under the flashlight and in a scan.
				More.Add(Do(TEXT("dead: a corridor's"), []()
				{
					const AAreaGenerator* A = Gen();
					if (A && A->DressLampBars.Num() > 0)
					{
						const FTransform& T = A->DressLampBars[FMath::Min(1, A->DressLampBars.Num() - 1)];
						const FVector Target = T.GetLocation() - FVector(0, 0, 4.0);
						const FPose P = FindPose(Target, -T.GetUnitAxis(EAxis::X), 450.0, 150.0);
						StandAt(P.bOk ? P.Stand : T.GetLocation() - T.GetUnitAxis(EAxis::X) * 400.0 - FVector(0, 0, 400.0), Target);
						// The flashlight on (the pawn's key).
						if (!IsFlashlightOn())
						{
							TimeStateDebug::PressKey(W(), TimeStateDebug::BoundKey(W(), TEXT("FlashlightAction")));
						}
					}
					return 1.0f;
				}));
				AddShot(More, TEXT("Area_Corridor_Flashlight"));
				More.Add(Do(TEXT("dead: Stop for a scan"), []() { StopTime(); return 2.0f; }));
				AddShot(More, TEXT("Area_Corridor_Scan"));
				More.Add(Do(TEXT("dead: resume"), []()
				{
					ResumeTime();
					if (IsFlashlightOn())
					{
						TimeStateDebug::PressKey(W(), TimeStateDebug::BoundKey(W(), TEXT("FlashlightAction")));
					}
					return 0.5f;
				}));
			}
			if (!G.bArea && MapShort(W()).Contains(TEXT("Home")))
			{
				AddHomeLevels(More);
			}
			G.Steps.Insert(More, G.Next);
			return 0.f;
		}));
		G.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick));
	}

	static FAutoConsoleCommandWithWorldAndArgs GCheckCmd(
		TEXT("tls.LampCheck"),
		TEXT("tls.LampCheck [levels]: (PIE, a hand-built map or an area) Brief 38's fixtures as the player sees them: every light of a light group has its fixture's plate within 60 cm and no lit plate stands without a light; lit means lit (one fixture of each kind from about 3 m: the plate at least 60 levels above the shot with it hidden, none above 240; the light off, and a dead fixture, the two shots one); never while Stopped (a frame before the first scan at most 2 levels with a lit fixture in view); never in a scan (two poses: the depth with the plates shown while Stopped, test only, is the depth without them, and with the bodies hidden it differs); clear of the rest (no face within 1 cm of the plane of a face it overlaps facing the same way, no triangle of another piece in its box, none below 2.2 m over a floor, none in a door's, a hatch's or a panel's travel, no collision, no navigation); in an area also the pitch, under a ceiling, midway between two beams, none past the exit's trigger, a group's plates every frame with its lights (paid, its powered time ended, a time jump), the layout hash and the validation; at home the four views of tls.Views lights against their levels before, within a tenth, the corridor's within 15% (levels: measure and save those, Saved/Brief38/HomeLevels_Before.txt). Shots to Saved/Screenshots/Brief38."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Start));
}

#endif
