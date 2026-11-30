// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Area/AreaTypes.h"
#include "Engine/DeveloperSettings.h"
#include "Entity/EntityForm.h"
#include "LidarScanComponent.h"
#include "Narrative/NarrativeRows.h"
#include "TextChannel/TextDegradation.h"
#include "TheLastShiftSettings.generated.h"

class UDataTable;
class UMaterialInterface;
class UMaterialParameterCollection;
class USoundBase;
class UStaticMesh;
class UWorld;

/**
 * Per-act size of a full time jump (a contact with response Jump or RewindAndJump; a graze is GrazeJumpFraction of it), and
 * the entity's form in the act (Brief 29).
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FActTuning
{
	GENERATED_BODY()

	/** Home time added by a full jump (600 s = ten minutes; 31 557 600 s = one year of 365.25 days). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Act", meta = (ClampMin = "0.0", ClampMax = "1000000000000.0", Units = "s"))
	double JumpHomeSeconds = 0.0;

	/** Home battery fraction lost by a full jump. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Act", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	double JumpBatteryDrop = 0.0;

	/**
	 * Brief 29: the form the entity's figure takes in this act (its mesh and point count: EntityForms). The one owner of the
	 * act's form; a map outside AreaMaps (act 0) takes act 1's.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Act")
	EEntityForm EntityForm = EEntityForm::Procedural;

	/**
	 * Brief 30: the entity's walls a Stop raises in this act, at most (the limits may leave fewer). 0 switches walls off for
	 * the act. The first is strategic, the others random (EntityForms' wall values).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Act", meta = (ClampMin = "0", ClampMax = "4"))
	int32 WallCount = 2;

	/**
	 * Brief 30: points of each wall in a scan. The figure, the full trail, every residue of the area and WallCount walls
	 * together stay under the lidar's cap on injected points in a scan (4096) with 20 to spare; lower this, never the figure's
	 * points, where they do not. Brief 55: 500 in acts 1, 3 and 4, the most that fits (253) in act 2.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Act", meta = (ClampMin = "10", ClampMax = "1000"))
	int32 WallPoints = 250;
};

/** Brief 29: one modelled form of the entity's figure: the mesh its points are sampled from and how many points it has. */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FEntityFormTuning
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity")
	EEntityForm Form = EEntityForm::Procedural;

	/**
	 * The surface the figure's points are sampled from (pivot on the ground, front +X, Z up), never placed in a level and
	 * never rendered: it needs no surface family. Its CPU copy must be kept (bAllowCPUAccess) so that a package can read it.
	 * None, or a mesh that cannot be read: the procedural figure.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity", meta = (AllowedClasses = "/Script/Engine.StaticMesh"))
	TSoftObjectPtr<UStaticMesh> Mesh;

	/**
	 * Points of the figure, spread evenly by area over the mesh's surface. In every area the figure, the trail and the
	 * area's residues together stay under the lidar's cap on injected points in a scan (4096).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity", meta = (ClampMin = "10", ClampMax = "4000"))
	int32 PointCount = 1000;

	/**
	 * Added to the mesh's yaw at the figure's place: only the sampled points turn, about the vertical through the pivot.
	 * The figure's place, its travel and the distances of ContactRadius and GrazeRadius are measured as without it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity", meta = (ClampMin = "-180.0", ClampMax = "180.0", Units = "deg"))
	float YawOffsetDeg = 0.f;

	/** Brief 30: strands of extension that cross a wall's opening (edge to edge, floor to ceiling, side to side). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity|Walls", meta = (ClampMin = "1", ClampMax = "32"))
	int32 WallStrands = 9;

	/** How far a strand bows from its straight line, in the opening's plane, as a share of its length (0 straight, 0.5 a half circle). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity|Walls", meta = (ClampMin = "0.0", ClampMax = "0.5"))
	float WallBow = 0.f;

	/**
	 * A strand's half-width: its points are spread evenly over a band round its line, along its whole length, up to this far
	 * from it on each axis of the opening's plane (so the strand is twice this wide as the player sees it, more on a slant)
	 * and this far either side of that plane, anew for every scan; never out of the opening.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity|Walls", meta = (ClampMin = "0.0", ClampMax = "50.0", Units = "cm"))
	float WallThickness = 8.f;
};

/** Brief 29: the modelled forms of the entity's figure. The one owner of the forms' meshes and point counts. */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FEntityForms
{
	GENERATED_BODY()

	/** Off: every act shows the procedural figure (FEntityFigureShape), with its own point count. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity")
	bool bModelledFigure = true;

	/**
	 * Brief 30: the entity's walls. Off, the entity is as it was before them: no candidate chosen, no point, no collision. On,
	 * a Stop with the entity awake raises up to its act's WallCount walls, chosen at the start of the Stop, gone when it ends.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity|Walls")
	bool bEntityWalls = true;

	/** The random walls are drawn among the candidate passages within this path distance of the player. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity|Walls", meta = (ClampMin = "1.0", ClampMax = "500.0", Units = "m"))
	float WallRangeM = 60.f;

	/** No wall closer than this path distance to the player. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity|Walls", meta = (ClampMin = "0.0", ClampMax = "100.0", Units = "m"))
	float WallMinDistanceM = 8.f;

	/** A passage closer than this to a terminal or a gate's door is never a candidate, so that no device is inside a wall. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity|Walls", meta = (ClampMin = "0.0", ClampMax = "2000.0", Units = "cm"))
	float WallClearOfDevices = 200.f;

	/** Thickness of the volume that blocks the player across a wall's opening while Stopped. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity|Walls", meta = (ClampMin = "5.0", ClampMax = "200.0", Units = "cm"))
	float WallBlockDepth = 30.f;

	/**
	 * Brief 47: the figure's points tremble about their own places, never farther than this, while their scan shows them,
	 * in every area and with every form, once the entity is found (Brief 55: before it, nothing of the entity moves; the
	 * marking is read where its colour is, AEntity::GetSourceSettingsOf). Its trail never moves; its walls only pulse. 0 = off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity|Motion", meta = (ClampMin = "0.0", ClampMax = "50.0", Units = "cm"))
	float FigureTremorRadiusCm = 0.f;

	/** Cycles a second of the figure's tremor. 0 = off. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity|Motion", meta = (ClampMin = "0.0", ClampMax = "30.0"))
	float FigureTremorRate = 0.f;

	/** The figure's points' intensity rises and falls by this share about its own level (0.2: a fifth up and down). 0 = off. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity|Motion", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float FigurePulseShare = 0.f;

	/** Cycles a second of the figure's pulse. 0 = off. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity|Motion", meta = (ClampMin = "0.0", ClampMax = "30.0"))
	float FigurePulseRate = 0.f;

	/**
	 * Brief 55: the walls' points' intensity rises and falls by this share about its own level, once the entity is found (before
	 * it the walls stand still, as the structure does), each point on its own phase (the lidar's pulse). They never tremble.
	 * 0 = off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity|Motion", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float WallPulseShare = 0.f;

	/** Cycles a second of the walls' pulse. 0 = off. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity|Motion", meta = (ClampMin = "0.0", ClampMax = "30.0"))
	float WallPulseRate = 0.f;

	/** One entry for each modelled form (Procedural has no entry). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Entity")
	TArray<FEntityFormTuning> Forms;
};

/**
 * Every colour a scan can show, the game's own, in one place. The scan-ready cue reads its colour from here; the scan's
 * points, the residues, the entity and the interactables (terminals, doors) show the player's choice of the legend's page
 * when there is one and these when there is none: UScanColorChoice answers for them, and everything that shows them asks it.
 * Nothing copies a colour. The values live in Config/DefaultGame.ini; the C++ defaults are only a neutral fallback for a
 * missing ini entry.
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FScanColors
{
	GENERATED_BODY()

	/** Captured points of a scan (the lidar's own colour). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Colors")
	FLinearColor Scan = FLinearColor::White;

	/** The scan-ready ring once a scan can be requested. Never the scan colour. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Colors")
	FLinearColor ReadyCue = FLinearColor::White;

	/** Residue points and the residue's collect ring. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Colors")
	FLinearColor Residue = FLinearColor::White;

	/** Every point of the entity (figure and trail). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Colors")
	FLinearColor Entity = FLinearColor::White;

	/** Surfaces of what the player can use (terminals, closed doors). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Colors")
	FLinearColor Interactable = FLinearColor::White;
};

/**
 * How scan points behind geometry are shown, in one place. The scan director pushes these values to the lidar; nothing
 * copies them. The values live in Config/DefaultGame.ini; the C++ defaults are only a fallback for a missing ini entry
 * (points behind geometry hidden).
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FScanOcclusion
{
	GENERATED_BODY()

	/** Points behind geometry are drawn at this factor of their own intensity; 0 hides them, 1 shows them like the points in front (as if the geometry were not there). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Occlusion", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float OccludedIntensity = 0.f;

	/** Link time: after each scan starts, every alive point is at full intensity for this long, hidden or not. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Occlusion", meta = (ClampMin = "0.0", ClampMax = "10.0", Units = "s"))
	float LinkSeconds = 1.5f;

	/** Occlusion fade time: after the link time, hidden points go down to OccludedIntensity over this long. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Occlusion", meta = (ClampMin = "0.0", ClampMax = "10.0", Units = "s"))
	float FadeSeconds = 0.75f;
};

/**
 * Neighbour lines between scan points, in one place (Brief 13). The scan director pushes these values to the lidar; nothing
 * copies them. Points show through geometry; lines show only on surfaces in the line of sight, and they are what tells a
 * wall from what is behind it. The lines grow over ScanOcclusion.LinkSeconds. The values live in Config/DefaultGame.ini;
 * the C++ defaults are only a fallback for a missing ini entry (lines off).
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FScanLinks
{
	GENERATED_BODY()

	/**
	 * Each point is linked to at most this many of its nearest points of the same scan and channel (Mode Nearest); 0 = no
	 * lines, in either mode (in the Grid mode any value above 0 only says that lines are on).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Links", meta = (ClampMin = "0", ClampMax = "8"))
	int32 Neighbours = 0;

	/** Longest link between two points, in the Nearest mode. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Links", meta = (ClampMin = "1.0", ClampMax = "1000.0", Units = "cm"))
	float MaxDistanceCm = 50.f;

	/**
	 * How the links are found (Brief 23): Nearest, mutual nearest neighbours (Brief 13); Grid, each point to the next point
	 * to its right and below it on the capture's grid. The director pushes the mode and the maximum distance of that mode.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Links")
	ELidarLinkMode Mode = ELidarLinkMode::Nearest;

	/**
	 * Longest link between two points, in the Grid mode. A floor seen at a grazing angle has links between two rows of the
	 * grid much longer than those along a row, so the grid mode may need more than MaxDistanceCm to keep them.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Links", meta = (ClampMin = "1.0", ClampMax = "1000.0", Units = "cm"))
	float GridMaxDistanceCm = 80.f;

	/** The longest link of the active mode: the one the director pushes. */
	float ActiveMaxDistanceCm() const { return Mode == ELidarLinkMode::Grid ? GridMaxDistanceCm : MaxDistanceCm; }

	/** Width of a line on screen, in pixels, at any depth. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Links", meta = (ClampMin = "0.5", ClampMax = "8.0"))
	float PixelWidth = 1.5f;

	/** Brightness of a line as a factor of its points'. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Links", meta = (ClampMin = "0.0", ClampMax = "4.0"))
	float Intensity = 0.5f;

	/** Largest angle between the surface normals of two linked points (no link across a corner or a depth step); 180 = no limit. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Links", meta = (ClampMin = "0.0", ClampMax = "180.0", Units = "deg"))
	float MaxNormalAngle = 180.f;

	/** Most links one scan keeps. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Links", meta = (ClampMin = "0", ClampMax = "262144"))
	int32 MaxLinksPerScan = 65536;

	/** Lift of a line's ends off their surface, as a fraction of a capture texel's width at the point's depth from the scan; 0 = none. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Links", meta = (ClampMin = "0.0", ClampMax = "2.0"))
	float LiftTexels = 0.f;

	/** Most a line's end is lifted. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Links", meta = (ClampMin = "0.0", ClampMax = "100.0", Units = "cm"))
	float LiftMaxCm = 30.f;
};

/**
 * Scan memory by density, in one place (Brief 25). The scan director pushes these values to the lidar; nothing copies them.
 * When a scan captures a surface that older scans already cover, the older points of that surface are removed where the
 * new scan is dense enough there, so a surface never holds much more than one scan's points; what the new scan does not
 * capture stays. The values live in Config/DefaultGame.ini; the C++ defaults are only a fallback for a missing ini entry
 * (memory off).
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FScanMemory
{
	GENERATED_BODY()

	/**
	 * The new scan replaces the older points of a surface where its sample spacing on that surface is at most Ratio times
	 * theirs. 0 = off (scans covering the same surface add up); 2 = a scan from about the same distance or nearer replaces
	 * them, one from much farther leaves them; a very large value (100000) = the newest scan replaces whatever it captures.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Memory", meta = (ClampMin = "0.0", ClampMax = "100000.0"))
	float Ratio = 0.f;

	/** How far an older point may lie from the surface the new scan captured and still be on it (on top of its own sampling error). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Memory", meta = (ClampMin = "0.0", ClampMax = "50.0", Units = "cm"))
	float ToleranceCm = 4.f;
};

/**
 * The scan's wave, in one place (Brief 53): a scan's points appear in one front that leaves the scan's origin and runs to
 * the scanner's limit (the lidar's MaxRange, its own value on the pawn) in Seconds: a point at distance d is drawn
 * d / Range x Seconds after its scan, whatever its distance (the lidar's reveal by distance, pushed by the scan director
 * as RevealSpeed = Range / Seconds and RevealMaxSeconds = Seconds, so the min of its rule never bites inside the range).
 * Display only: what the game decides at a scan (the entity's sighting, the residues, the sound, the cooldown, the beat) is
 * decided at its instant. The scan director pushes it before every scan; nothing copies it. 0 switches the wave off. The
 * value lives in Config/DefaultGame.ini; the C++ default is only a fallback for a missing ini entry (the wave off).
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FScanReveal
{
	GENERATED_BODY()

	/** The time in which the front reaches the scanner's limit (it sets the front's speed); 0 = the wave off. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scan Reveal", meta = (ClampMin = "0.0", ClampMax = "10.0", Units = "s"))
	float Seconds = 0.f;

	bool IsOn() const { return Seconds > 0.f; }
};

/**
 * Every colour of the suit's text, in one place: the home AI's messages, the twin AI's messages, the translation of the
 * logs at a terminal, and the voices of the full-screen text scenes (prologue, endings). Barcode bars take the colour of
 * their voice. None of them is a scan colour. The values live in Config/DefaultGame.ini; the C++ defaults are only a
 * fallback for a missing ini entry.
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FSuitTextColors
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Text Colors")
	FLinearColor HomeAI = FLinearColor(0.93f, 0.82f, 0.55f, 0.95f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Text Colors")
	FLinearColor TwinAI = FLinearColor(1.f, 0.6f, 0.12f, 0.95f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Text Colors")
	FLinearColor LogTranslation = FLinearColor(0.85f, 0.88f, 0.8f, 0.95f);

	/** The engineer's reply in an ending (a text scene), on SceneBackground. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Text Colors")
	FLinearColor Engineer = FLinearColor(0.92f, 0.92f, 0.9f, 1.f);

	/** The voices of the simulated world in a text scene: dark text on a white background. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Text Colors")
	FLinearColor ParadiseText = FLinearColor(0.12f, 0.12f, 0.12f, 1.f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Text Colors")
	FLinearColor ParadiseBackground = FLinearColor(1.f, 1.f, 1.f, 1.f);

	/**
	 * The engineer speaking inside the paradise in a text scene (the EngineerParadise voice): a dark tone of home's tint on
	 * ParadiseBackground, so that it reads as another speaker than the paradise.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Text Colors")
	FLinearColor EngineerParadise = FLinearColor(0.05f, 0.22f, 0.38f, 1.f);

	/** Background of the home AI's and the engineer's lines in a text scene. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Text Colors")
	FLinearColor SceneBackground = FLinearColor(0.f, 0.f, 0.f, 1.f);
};

/**
 * The degradation of the home AI's text by the battery, in one place: the battery thresholds of the five levels and the
 * typing speeds. The text channel, the travel screen's line and the text scenes read them from here; nothing copies them.
 * The values live in Config/DefaultGame.ini.
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FTextDegradationTuning
{
	GENERATED_BODY()

	/** Below this battery fraction a message loses its articles. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Text Degradation", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float NoArticlesBelow = 0.70f;

	/** Below this battery fraction a message is lowercase and abbreviated. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Text Degradation", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float AbbreviatedBelow = 0.40f;

	/** Below this battery fraction only fragments of a message are left. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Text Degradation", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ScatteredBelow = 0.10f;

	/** Below this battery fraction a message is discarded (Silent). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Text Degradation", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SilentBelow = 0.03f;

	/** Typing speed of the home AI's messages at a full battery. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Text Degradation", meta = (ClampMin = "1.0", ClampMax = "500.0"))
	float CharsPerSecondFull = 40.f;

	/** Typing speed at an empty battery; in between it follows the battery fraction linearly. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Text Degradation", meta = (ClampMin = "1.0", ClampMax = "500.0"))
	float CharsPerSecondEmpty = 8.f;
};

/** Where a log terminal shows its entries. */
UENUM(BlueprintType)
enum class ELogDisplay : uint8
{
	/** On the terminal's surface in the world. */
	Surface,
	/** In a panel of the suit on screen, while the player is at the terminal. */
	Panel
};

/** A real step of building an area behind the travel screen, in the order they happen. */
UENUM(BlueprintType)
enum class EAreaLoadStep : uint8
{
	/** The route and everything the player interacts with are planned and placed (during the map load). */
	RoutePlanned,
	/** The PCG graphs have built the geometry and it matches the plan. */
	GeometryBuilt,
	/** The navmesh is built; validation and the player's release follow in the same frame. */
	NavigationReady
};

/**
 * Where the travel screen's progress bar stands after each step of an area build (0..1). The map's arrival is StdCore's
 * own step (TransitionMapLoadedProgress in [/Script/StdCore.StdProjectSettings]); the bar is full when the area releases
 * the player. Weights follow the measured time of each step; they move nothing on their own.
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FTravelProgressFractions
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Travel", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float RoutePlanned = 0.3f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Travel", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float GeometryBuilt = 0.45f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Travel", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float NavigationReady = 0.9f;

	float GetFraction(EAreaLoadStep Step) const
	{
		switch (Step)
		{
		case EAreaLoadStep::RoutePlanned: return RoutePlanned;
		case EAreaLoadStep::GeometryBuilt: return GeometryBuilt;
		case EAreaLoadStep::NavigationReady: return NavigationReady;
		}
		return 0.f;
	}
};

/**
 * The twin structure's hologram in the prologue's monitor room: a cloud of points on an octahedron, in the scan colour,
 * that turns and whose points drift along its faces; the route drawn inside it, in the entity's colour, from the home
 * AI's first line of the briefing over RouteDrawSeconds; the beams that rise to it from its base's rods. The values live
 * in Config/DefaultGame.ini.
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FHologramTuning
{
	GENERATED_BODY()

	/** Distance between two opposite vertices of the octahedron. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram", meta = (ClampMin = "50.0", ClampMax = "1000.0", Units = "cm"))
	float Size = 400.f;

	/** Points of the cloud, on the octahedron's edges and faces. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram", meta = (ClampMin = "50", ClampMax = "10000"))
	int32 Points = 1500;

	/** Side of each point (a small unlit cube). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram", meta = (ClampMin = "0.5", ClampMax = "20.0", Units = "cm"))
	float PointSize = 3.f;

	/** Of the points, the share laid along the twelve edges (the rest fill the eight faces). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float EdgeShare = 0.35f;

	/** One turn around the vertical axis, at a constant speed. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Motion", meta = (ClampMin = "5.0", ClampMax = "600.0", Units = "s"))
	float TurnSeconds = 40.f;

	/** How far a point drifts along its face, each way, before it comes back (less where the face's edge is nearer: it never leaves the face). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Motion", meta = (ClampMin = "0.0", ClampMax = "20.0", Units = "cm"))
	float DriftDistance = 4.f;

	/** The time a point takes to drift out and back. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Motion", meta = (ClampMin = "0.5", ClampMax = "30.0", Units = "s"))
	float DriftSeconds = 4.f;

	/** Each point's period differs from DriftSeconds by up to this share, and its phase is its own: out of step with its neighbours. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Motion", meta = (ClampMin = "0.0", ClampMax = "0.9"))
	float DriftPeriodSpread = 0.3f;

	/**
	 * The route's four nodes, one for each area, in the octahedron's frame (which turns) as fractions of its half-diagonal:
	 * node 1 near a face (the hull), node 2 between it and node 3, node 3 at the centre (the core), node 4 back toward the
	 * surface. Each is kept inside the octahedron (|x| + |y| + |z| at most 0.95).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Route", meta = (ClampMin = "-1.0", ClampMax = "1.0"))
	FVector RouteNode1 = FVector(0.40, 0.30, 0.15);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Route", meta = (ClampMin = "-1.0", ClampMax = "1.0"))
	FVector RouteNode2 = FVector(0.15, 0.25, -0.05);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Route", meta = (ClampMin = "-1.0", ClampMax = "1.0"))
	FVector RouteNode3 = FVector(0.0, 0.0, 0.0);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Route", meta = (ClampMin = "-1.0", ClampMax = "1.0"))
	FVector RouteNode4 = FVector(-0.30, -0.10, 0.40);

	/** Side of a route node (a small unlit cube). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Route", meta = (ClampMin = "2.0", ClampMax = "40.0", Units = "cm"))
	float RouteNodeSize = 10.f;

	/** Width of a route line (a stretched unlit cube). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Route", meta = (ClampMin = "0.5", ClampMax = "20.0", Units = "cm"))
	float RouteLineWidth = 2.5f;

	/**
	 * Brief 63: the time the route takes to draw, from nothing to whole, linearly on the run's clock (the hologram's turn's
	 * clock: still behind the pause menu, going on while Stopped and with the player out of the room), from the instant the
	 * home AI's first row of the briefing starts to be typed. It reads nothing of the briefing's typing after that start.
	 * 8.5 s: the time the route spent moving before, the briefing's rows and engineer lines typed at home's battery.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Route", meta = (ClampMin = "0.5", ClampMax = "120.0", Units = "s"))
	float RouteDrawSeconds = 8.5f;

	/** The vertical rods of the hologram's base the beams rise from (SM_HologramBase: 8), evenly round its pivot. 0: no beam. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Beams", meta = (ClampMin = "0", ClampMax = "32"))
	int32 BeamRods = 8;

	/** Distance of the rods' axes from the base's pivot. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Beams", meta = (ClampMin = "0.0", ClampMax = "500.0", Units = "cm"))
	float BeamRodRadius = 182.f;

	/** Height of the rods' tips above the base's pivot. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Beams", meta = (ClampMin = "0.0", ClampMax = "300.0", Units = "cm"))
	float BeamRodTop = 45.f;

	/** Angle of the first rod round the pivot, from the base's forward axis. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Beams", meta = (ClampMin = "-180.0", ClampMax = "180.0", Units = "deg"))
	float BeamRodAngle = 0.f;

	/**
	 * A beam's length, as a share of the way from its rod's tip to the hologram's far side along the beam's axis (the
	 * farthest the turning hologram, BeamMargin included, reaches along it): 1 runs through the hologram to its far side.
	 * Its spread does not depend on it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Beams", meta = (ClampMin = "0.1", ClampMax = "1.0"))
	float BeamLength = 1.f;

	/**
	 * The margin round the hologram of the cone that holds it: the smallest cone, from the rod's tip with its axis on the
	 * hologram's centre, that holds the whole turning hologram grown by this margin (BeamSpreadShare 1 is that cone).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Beams", meta = (ClampMin = "0.0", ClampMax = "100.0", Units = "cm"))
	float BeamMargin = 10.f;

	/**
	 * A beam's spread (the half-angle of its cone) as a share of the angle of the cone that holds the whole hologram: 1
	 * holds it all; less narrows the beam's end, and the hologram's outer parts fall outside it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Beams", meta = (ClampMin = "0.2", ClampMax = "1.0"))
	float BeamSpreadShare = 0.75f;

	/** A beam's level at its rod's tip: the share of the hologram's colour it adds there (faint). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Beams", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float BeamLevel = 0.05f;

	/**
	 * How the level falls along the beam: at a share u of its length (0 at the tip, 1 at its end) it is the tip's level
	 * times (1 - u)^BeamFadePower, smoothly to nothing at the end. Higher keeps the light near the rods and off the hologram.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Beams", meta = (ClampMin = "1.0", ClampMax = "8.0"))
	float BeamFadePower = 3.f;

	/** How much the level flickers, up and down, as a share of it. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Beams", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float BeamFlicker = 0.15f;

	/** The flicker's base rate (each beam mixes it with two faster ones, in its own phases). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hologram|Beams", meta = (ClampMin = "0.1", ClampMax = "30.0", Units = "Hz"))
	float BeamFlickerHz = 6.f;
};

/**
 * The indicator lights on the servers of the monitor room's racks in Prologue_Home (Brief 27): small lights on each
 * server's front, each blinking on its own rhythm (a period drawn in [PeriodMinSeconds, PeriodMaxSeconds] and a phase of
 * its own), on for OnShare of its period. Most show home's tint (SurfaceLook.Home.Tint, read from there), SecondShare of
 * them SecondColor; their level is Level times the colour. They are not lamps: they light nothing. Normal time only
 * (hidden while Stopped), never captured by a scan, still behind the pause menu: the hologram's rules. Emissive, the one
 * exception to "nothing emissive", allowed because they are hidden while Stopped.
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FRackLightsTuning
{
	GENERATED_BODY()

	/** Lights on each server's front. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RackLights", meta = (ClampMin = "0", ClampMax = "6"))
	int32 PerServer = 3;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RackLights", meta = (ClampMin = "0.1", ClampMax = "30.0", Units = "s"))
	float PeriodMinSeconds = 0.7f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RackLights", meta = (ClampMin = "0.1", ClampMax = "30.0", Units = "s"))
	float PeriodMaxSeconds = 2.6f;

	/** Share of its period a light is on. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RackLights", meta = (ClampMin = "0.05", ClampMax = "0.95"))
	float OnShare = 0.5f;

	/** Emissive level: the colour times this. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RackLights", meta = (ClampMin = "0.0", ClampMax = "50.0"))
	float Level = 2.f;

	/** The colour of the few lights that are not in home's tint. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RackLights")
	FLinearColor SecondColor = FLinearColor(1.f, 0.55f, 0.1f, 1.f);

	/** Share of the lights in SecondColor. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RackLights", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SecondShare = 0.2f;

	/** Size of one light (a cube), cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RackLights", meta = (ClampMin = "0.2", ClampMax = "5.0", Units = "cm"))
	float SizeCm = 1.2f;
};

/**
 * Brief 36B: the battery's look in its hall, read by AChamberBattery alone (and through it by the hall's monitors). The
 * glow (the light strips of the column's tiers and spines, MI_BatteryGlow) shows home's tint (SurfaceLook.Home.Tint, read
 * from there) lightened toward white by GlowTintShare. Its level and the speed of the brighter pulses that run along every
 * strip (upward on the spines) follow the run's battery, linearly from the Empty values at 0 (near empty: dim and slow,
 * never dark and never still) to the Full ones at 1. The rings between the tiers turn at RingDegreesPerSecond, each the
 * other way from the one below it. The glow and the lit monitors are light, not surfaces: Normal time only (hidden while
 * Stopped), never captured by a scan, lighting nothing, still behind the pause menu (the rack lights' rule).
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FBatteryLook
{
	GENERATED_BODY()

	/** The glow's colour: home's tint lightened toward white by this share. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "BatteryLook", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float GlowTintShare = 0.35f;

	/** The glow's emissive level at an empty battery (above 0: never dark). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "BatteryLook", meta = (ClampMin = "0.01", ClampMax = "50.0"))
	float GlowLevelEmpty = 0.6f;

	/** The glow's emissive level at a full battery. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "BatteryLook", meta = (ClampMin = "0.01", ClampMax = "50.0"))
	float GlowLevelFull = 3.f;

	/** Metres a second the pulses travel at an empty battery (above 0: never still). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "BatteryLook", meta = (ClampMin = "0.01", ClampMax = "50.0"))
	float PulseSpeedEmpty = 0.3f;

	/** Metres a second the pulses travel at a full battery. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "BatteryLook", meta = (ClampMin = "0.01", ClampMax = "50.0"))
	float PulseSpeedFull = 2.5f;

	/** Length of one pulse along its strip, metres. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "BatteryLook", meta = (ClampMin = "0.05", ClampMax = "10.0", Units = "m"))
	float PulseLengthM = 0.6f;

	/** Distance between two pulses along a strip, metres (at least the pulse's length). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "BatteryLook", meta = (ClampMin = "0.1", ClampMax = "20.0", Units = "m"))
	float PulseSpacingM = 3.5f;

	/** Degrees a second each ring turns in Normal time. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "BatteryLook", meta = (ClampMin = "0.0", ClampMax = "90.0"))
	float RingDegreesPerSecond = 3.f;

	/** The lit monitors' level: the glow's colour times this. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "BatteryLook", meta = (ClampMin = "0.0", ClampMax = "50.0"))
	float ScreenLevel = 1.2f;
};

/**
 * The main menu's moving background (the one owner of its values): the structure, an octahedron of points along its
 * twelve edges, turning in the void at the centre of the picture, and a field of particles round it, still between two
 * pulses. Every PulseSeconds (the first FirstPulseSeconds after the menu shows) a pulse leaves the structure: its points
 * brighten to StructurePeakLevel and settle back over StructureGlowSeconds, and a wave, never drawn, grows from the centre
 * at WaveSpeed; as it reaches a particle the particle brightens to ParticlePeakLevel (back to ParticleRestLevel over
 * ParticleGlowSeconds) and takes one step of StepShare toward the centre over StepSeconds, quick at first, then
 * settling. A particle whose next step would take it into the structure (its distance under 1) fades out where it stands
 * over FadeSeconds while it comes back at the field's outer edge fading in over the same time. Lengths are in the
 * structure's radius (its vertices at 1), the field reaches FieldRadius; the picture's scale is StructureScreenShare of the
 * picture's height. Levels multiply home's tint (SurfaceLook.Home.Tint, read from there). The picture depends on these
 * values and on the time since the menu showed only (URunMainMenuWidget's UMenuBackdropWidget). With bMenuBackdrop off
 * the main menu is as it was before the background existed.
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FMenuBackdropTuning
{
	GENERATED_BODY()

	/** The background behind the main menu and the screens opened from it; off: the menu as before. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop")
	bool bMenuBackdrop = true;

	/** Seconds from a pulse to the next. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "1.0", ClampMax = "60.0", Units = "s"))
	float PulseSeconds = 5.f;

	/** Seconds from the menu showing to the first pulse. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "0.0", ClampMax = "60.0", Units = "s"))
	float FirstPulseSeconds = 1.f;

	/**
	 * How fast the wave grows, in structure radii a second. Raised, if needed, so that it crosses the field within half a
	 * pulse (each particle answers each pulse before the next).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "0.1", ClampMax = "200.0"))
	float WaveSpeed = 3.6f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "0", ClampMax = "4000"))
	int32 ParticleCount = 340;

	/** The field's outer edge, in structure radii. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "1.5", ClampMax = "40.0"))
	float FieldRadius = 6.2f;

	/** A particle's step toward the centre at each pulse, in structure radii. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "0.01", ClampMax = "5.0"))
	float StepShare = 0.38f;

	/** Seconds a step takes (at most 0.45 of a pulse). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "0.01", ClampMax = "27.0", Units = "s"))
	float StepSeconds = 0.9f;

	/** The structure's turn about its own upright axis, constant. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "-360.0", ClampMax = "360.0"))
	float SpinDegreesPerSecond = 9.f;

	/** The structure's upright axis leaned toward the viewer by this, then turned in the picture's plane by RollDegrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "-90.0", ClampMax = "90.0"))
	float TiltDegrees = 24.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "-180.0", ClampMax = "180.0"))
	float RollDegrees = 12.f;

	/** The structure's radius on screen, as a share of the picture's height. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "0.01", ClampMax = "0.5"))
	float StructureScreenShare = 0.085f;

	/** Points along each of the twelve edges, its two vertices included. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "2", ClampMax = "200"))
	int32 PointsPerEdge = 15;

	/** A point's side, in pixels of a 1080 pixel high picture (scaled with the picture). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "1.0", ClampMax = "20.0"))
	float PointSize = 3.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ParticleRestLevel = 0.14f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ParticlePeakLevel = 0.9f;

	/** Seconds from a particle's peak back to its rest (at most 0.45 of a pulse). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "0.01", ClampMax = "27.0", Units = "s"))
	float ParticleGlowSeconds = 1.6f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float StructureRestLevel = 0.42f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float StructurePeakLevel = 0.7f;

	/** Seconds from the structure's brightening at a pulse back to its rest (at most 0.45 of a pulse). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "0.01", ClampMax = "27.0", Units = "s"))
	float StructureGlowSeconds = 1.2f;

	/** Seconds a particle that reaches the structure takes to fade out, and its successor at the edge to fade in. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "0.01", ClampMax = "27.0", Units = "s"))
	float FadeSeconds = 0.8f;

	/** The field's draw: the same seed, the same field. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MenuBackdrop", meta = (ClampMin = "0", ClampMax = "1000000"))
	int32 Seed = 42;
};

/**
 * The flashlight (Brief 21): the pawn's spot light, the one owner of its values. Normal time only (it is off while
 * Stopped). With bInverseSquaredFalloff (the physical falloff) Intensity is in lumens; without it Intensity is the
 * engine's unitless brightness, and the light falls only as (1 - (d / AttenuationRadius)^2)^FalloffExponent, flat near
 * the player. The values live in Config/DefaultGame.ini; tls.Look.Flashlight changes them for a session.
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FFlashlightTuning
{
	GENERATED_BODY()

	/** Lumens with the inverse squared falloff; the unitless brightness without it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flashlight", meta = (ClampMin = "0.0", ClampMax = "1000000.0"))
	float Intensity = 20.f;

	/** The physical falloff (1 / d^2). Off: the flatter falloff of FalloffExponent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flashlight")
	bool bInverseSquaredFalloff = false;

	/** Without the inverse squared falloff: how fast the light falls toward AttenuationRadius (higher = flatter near, steeper far). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flashlight", meta = (ClampMin = "0.5", ClampMax = "16.0"))
	float FalloffExponent = 2.f;

	/** Beyond this the flashlight lights nothing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flashlight", meta = (ClampMin = "100.0", ClampMax = "20000.0", Units = "cm"))
	float AttenuationRadius = 2500.f;

	/** Full-strength cone (half angle). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flashlight", meta = (ClampMin = "0.0", ClampMax = "80.0", Units = "deg"))
	float InnerConeAngle = 14.f;

	/** Outer cone (half angle): the light fades to nothing between the two. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flashlight", meta = (ClampMin = "1.0", ClampMax = "80.0", Units = "deg"))
	float OuterConeAngle = 26.f;
};

/**
 * One structure's look (Brief 21): the values the surface materials read in the maps of that structure, Normal time only
 * (nothing of it is emissive, so nothing shows while Stopped, and a scan captures only depth and stencil). The four
 * families (floors and decks, wall and ceiling panels, structure, objects) keep their own tone, metal and roughness in
 * their material instance; these values move all of them together. The values live in Config/DefaultGame.ini and are
 * pushed into MPC_Surface by USurfaceLookSubsystem when a map begins; nothing copies them.
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FSurfaceVariant
{
	GENERATED_BODY()

	/** The structure's accent paint: the curbs of walkways and halls, the frames of doors and gates, the terminals' bodies. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface Look")
	FLinearColor Tint = FLinearColor(0.4f, 0.85f, 1.f, 1.f);

	/** How much of Tint the accent paint keeps (1 = fresh, lower = faded toward the grey under it). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface Look", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float AccentStrength = 1.f;

	/** How bright the accent paint is, as a factor of the panels' tone (the paint is a surface, not a light). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface Look", meta = (ClampMin = "0.0", ClampMax = "8.0"))
	float AccentLevel = 1.f;

	/** The hue of the unpainted surfaces: a grey that leans warm or cold (its level is normalised away). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface Look")
	FLinearColor BaseTint = FLinearColor(1.f, 1.f, 1.f, 1.f);

	/** Lightness of every family together (1 = the families' own tones). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface Look", meta = (ClampMin = "0.1", ClampMax = "4.0"))
	float Tone = 1.f;

	/** Wear: the share of paint scuffed to bare metal and of floor polished by feet (0 = new). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface Look", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Wear = 0.3f;

	/** Dirt: grime in patches, in the joints and low on the walls (0 = clean). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface Look", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Dirt = 0.3f;

	/** How far one panel's tone may stand from the next one's, as a share of the tone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface Look", meta = (ClampMin = "0.0", ClampMax = "0.5"))
	float PanelVariation = 0.1f;
};

/** The look of the two structures (Brief 21): home and the twin structure, and which maps show home's. */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FSurfaceLook
{
	GENERATED_BODY()

	/** Home: cleaner, lighter, warmer; its tint is the hue of the scan's points, stored here as values of its own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface Look")
	FSurfaceVariant Home;

	/** The structure to explore: darker, colder, more worn, its accents faded; its tint is yellow. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface Look")
	FSurfaceVariant Twin;

	/** Maps that show home's variant; every other map shows the twin's. The ship shows home's everywhere (its material). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface Look")
	TArray<TSoftObjectPtr<UWorld>> HomeMaps;

	/** The material of a door or hatch panel that has no modelled PanelMesh (the engine's cube): a moving object's. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface Look", meta = (AllowedClasses = "/Script/Engine.MaterialInterface"))
	TSoftObjectPtr<UMaterialInterface> PanelFallbackMaterial;

	/** The parameter collection the surface materials read (MPC_Surface): the one owner of the reference. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface Look", meta = (AllowedClasses = "/Script/Engine.MaterialParameterCollection"))
	TSoftObjectPtr<UMaterialParameterCollection> Parameters;
};

/** The sounds of the game (Brief 24): one slot each in UTheLastShiftSettings::Audio for the effects, and the menu's music. */
UENUM(BlueprintType)
enum class EGameSound : uint8
{
	/** Every scan, when it starts (the automatic first one of a Stop included). */
	Scan,
	/** Once when a scan's cooldown ends while Stopped. */
	ScanReady,
	/** Every Stop. */
	TimeStop,
	/** An exit from stopped time with no jump: a voluntary Resume, a contact that rewinds without a jump. */
	TimeResume,
	/** An exit from stopped time with a jump: a contact that jumps, a Resume that is a graze. */
	Slip,
	/** A message starts to be typed from its first character, on the text channel or in a text scene. */
	Line,
	/** A terminal accepts what the player does at it (a payment, a free activation, reading a log again). From the terminal. */
	Terminal,
	/**
	 * Brief 45: a door or hatch that moves over time (a timed motion; since Brief 46 every door, gate and panel): one sound
	 * made to loop, from the motion's start to its end; the hatches play it at the hatches' pitch. From the mover.
	 */
	Motion,
	/** A residue's hold completes and it is collected. */
	Energy,
	/** A text scene goes from a line on the paradise's white to a line on black, once in a scene. */
	Interruption,
	/** Brief 36B: the battery's hall's hum, one loop from the battery while the hall shows (one of the game's two ambiences). */
	ChamberHum,
	/**
	 * Brief 54: one step of the engineer, every StepStrideCm the pawn travels on the ground; the suit's, muffled while
	 * Stopped (StepStoppedVolume, StepStoppedLowPassHz).
	 */
	Step,
	/**
	 * Brief 54: a creak of the twin structure, now and then while the pawn stands in an open segment of an area, in Normal
	 * time only; one of the three Creaks, from a place away from the player.
	 */
	Creak,
	/**
	 * Brief 62: the paradise's ambience, a lake shore at sunset: one loop under the prologue's scene from the instant it first
	 * shows the paradise's white, faded in over ParadiseAmbienceFadeInSeconds; cut at the interruption's static, faded out
	 * with the scene when it ends before it. The suit's: the same wherever the player stands.
	 */
	ParadiseAmbience,
	/** Brief 63: the player's own key switches the flashlight on (ATestLidarCharacter::OnFlashlightSwitched); the suit's. */
	FlashlightOn,
	/** Brief 63: the player's own key switches the flashlight off; the suit's. */
	FlashlightOff,
	/** The main menu's looping track. */
	MenuMusic,
	Count UMETA(Hidden)
};

inline const TCHAR* LexToString(EGameSound Sound)
{
	switch (Sound)
	{
	case EGameSound::Scan: return TEXT("Scan");
	case EGameSound::ScanReady: return TEXT("ScanReady");
	case EGameSound::TimeStop: return TEXT("TimeStop");
	case EGameSound::TimeResume: return TEXT("TimeResume");
	case EGameSound::Slip: return TEXT("Slip");
	case EGameSound::Line: return TEXT("Line");
	case EGameSound::Terminal: return TEXT("Terminal");
	case EGameSound::Motion: return TEXT("Motion");
	case EGameSound::Energy: return TEXT("Energy");
	case EGameSound::Interruption: return TEXT("Interruption");
	case EGameSound::ChamberHum: return TEXT("ChamberHum");
	case EGameSound::Step: return TEXT("Step");
	case EGameSound::Creak: return TEXT("Creak");
	case EGameSound::ParadiseAmbience: return TEXT("ParadiseAmbience");
	case EGameSound::FlashlightOn: return TEXT("FlashlightOn");
	case EGameSound::FlashlightOff: return TEXT("FlashlightOff");
	case EGameSound::MenuMusic: return TEXT("MenuMusic");
	default: return TEXT("Unknown");
	}
}

/** One sound of the game: its asset and its volume. An empty Sound plays nothing, and that is not an error. */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FGameSoundSlot
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (AllowedClasses = "/Script/Engine.SoundBase"))
	TSoftObjectPtr<USoundBase> Sound;

	/** Volume multiplier of this sound, under StdCore's volume settings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "4.0"))
	float Volume = 1.f;

	float GetVolume() const { return FMath::Clamp(Volume, 0.f, 4.f); }
};

/**
 * The game's sounds and music (Brief 24): the one owner of every sound reference, every volume, the hatches' pitch, the
 * distance over which the world's sounds fade and the music's fades. UGameAudioSubsystem is the one place that plays
 * them. The values live in Config/DefaultGame.ini; tls.Audio.Set changes them for a session.
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FGameAudio
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot Scan;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot ScanReady;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot TimeStop;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot TimeResume;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot Slip;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot Line;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot Terminal;

	/**
	 * Brief 45: the sound of a timed motion (every door, gate and sliding panel opening or closing, home's entry door
	 * closing behind the player, the hangars' hatches, the ship's hatch): a file of its own made to loop (steady, periodic over its length), played once, looping, for as long as the
	 * motion lasts, faded in over MotionFadeInSeconds and out over MotionFadeOutSeconds; never asked for again while it lasts.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot Motion;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot Energy;

	/** The interruption's noise at a text scene's cut: a file made to loop (Brief 45), held and faded with the static. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot Interruption;

	/**
	 * Brief 62: the paradise's ambience (a lake shore at sunset: small water, a light breeze, far crickets), a file of its own
	 * made to loop, stereo: played once, looping, under the prologue's scene from the instant it first shows the paradise's
	 * white, in the same sound class as the interruption's noise (StdCore's SFX), so that the cut from one to the other keeps
	 * its balance at any volume setting of the player's.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot ParadiseAmbience;

	/**
	 * Brief 63: the flashlight's two short sounds, the suit's (not spatialised, StdCore's SFX class): FlashlightOn when the
	 * player's own key switches it on, FlashlightOff when it switches it off, once each time. Never when the game changes
	 * it (a Stop putting it out, a Resume giving it back, a map that begins with it on) and never while it stays on.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot FlashlightOn;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot FlashlightOff;

	/**
	 * Brief 36B: the battery's hall's hum, one of the game's two ambiences (the other: the open spaces' creaks, Brief 54): one
	 * looping sound from the battery, in Normal time
	 * only, its volume and pitch following the run's battery (the Hum values below) and each aftermath of the choice.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot ChamberHum;

	/**
	 * Brief 54: the engineer's step, one short sound for every StepStrideCm the pawn travels on the ground (the pawn
	 * announces its travel, the audio counts the stride); the suit's: the same wherever the player stands.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	FGameSoundSlot Step;

	/**
	 * Brief 54: the creaks of the twin structure's open spaces: each creak draws one of them. Single sounds with their own
	 * attack and decay, not loops. One volume for all of them: CreakVolume.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (AllowedClasses = "/Script/Engine.SoundBase"))
	TArray<TSoftObjectPtr<USoundBase>> Creaks;

	/**
	 * The main menu's track; its sound wave loops. It has no volume here: its level is the file's own, and the Music volume
	 * of StdCore's settings acts on it (StdCore's music subsystem plays it).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (AllowedClasses = "/Script/Engine.SoundBase"))
	TSoftObjectPtr<USoundBase> MenuMusic;

	/** Pitch factor of the motion's sound for the hatches (the two hangars' hatches, the ship's hatch, sliding panels). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.1", ClampMax = "2.0"))
	float HatchPitch = 0.6f;

	/** Brief 45: a timed motion's sound fades in over this when the motion starts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "2.0", Units = "s"))
	float MotionFadeInSeconds = 0.05f;

	/**
	 * A door or hatch that moves over time sounds for as long as it moves: its one looping sound fades out over this when
	 * the motion ends or reverses.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "2.0", Units = "s"))
	float MotionFadeOutSeconds = 0.15f;

	/** The world's sounds (doors, hatches, terminals) fade linearly from their source to nothing at this distance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "100.0", ClampMax = "20000.0", Units = "cm"))
	float WorldFalloffCm = 3000.f;

	/** The menu's music fades in over this when the menu shows. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "10.0", Units = "s"))
	float MusicFadeInSeconds = 1.f;

	/** The menu's music fades out over this when the player leaves the menu. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "10.0", Units = "s"))
	float MusicFadeOutSeconds = 2.f;

	/**
	 * Brief 62: the paradise's ambience fades in over this from the instant the prologue's scene first shows the paradise's
	 * white (the scene's first line waits for it: this, then UTheLastShiftSettings::PrologueFirstLineWaitSeconds).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "10.0", Units = "s"))
	float ParadiseAmbienceFadeInSeconds = 1.5f;

	/** Brief 62: the paradise's ambience stops over this at the interruption's static (the shortest fade that adds no click). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "1.0", Units = "s"))
	float ParadiseAmbienceCutSeconds = 0.03f;

	/** Brief 62: the paradise's ambience stops over this with its scene, when the scene ends (skipped, closed) before the interruption. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "5.0", Units = "s"))
	float ParadiseAmbienceFadeOutSeconds = 0.3f;

	/** Brief 36B: the hum is at its full level within this distance of the battery (the terminal stands inside it). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "10000.0", Units = "cm"))
	float ChamberHumFullRadiusCm = 600.f;

	/** Brief 36B: beyond ChamberHumFullRadiusCm the hum falls linearly to nothing over this distance (low in the lock). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "100.0", ClampMax = "20000.0", Units = "cm"))
	float ChamberHumFalloffCm = 2500.f;

	/** Brief 36B: the hum fades out over this at a Stop and back in over it at the return to Normal time. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.01", ClampMax = "5.0", Units = "s"))
	float ChamberHumFadeSeconds = 0.15f;

	/** Brief 36B: the hum's volume (times its slot's) at an empty battery (above 0: never silent before the choice) and at a full one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.01", ClampMax = "4.0"))
	float HumVolumeEmpty = 0.3f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.01", ClampMax = "4.0"))
	float HumVolumeFull = 1.f;

	/** Brief 36B: the hum's pitch at an empty battery (low) and at a full one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.4", ClampMax = "2.0"))
	float HumPitchEmpty = 0.7f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.4", ClampMax = "2.0"))
	float HumPitchFull = 1.f;

	/** Brief 54: one step every this much the pawn travels on the ground. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "10.0", ClampMax = "500.0", Units = "cm"))
	float StepStrideCm = 160.f;

	/** Brief 54: each step's pitch is drawn within 1 +- this, so that the steps do not sound stamped. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "0.5"))
	float StepPitchSpread = 0.06f;

	/** Brief 54: each step's volume is its slot's times a share drawn within 1 +- this. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "0.9"))
	float StepVolumeSpread = 0.1f;

	/** Brief 54: while time is stopped a step plays at this share of its volume ... */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float StepStoppedVolume = 0.5f;

	/** Brief 54: ... and through a low-pass filter at this frequency (muffled). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "20.0", ClampMax = "20000.0", Units = "Hz"))
	float StepStoppedLowPassHz = 700.f;

	/** Brief 54: the creaks' one volume (low: they are background). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "4.0"))
	float CreakVolume = 0.35f;

	/** Brief 54: the wait between two creaks' starts is drawn between these, on the run's clock in Normal time (it stands still while Stopped and behind the pause menu). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.1", ClampMax = "600.0", Units = "s"))
	float CreakMinSeconds = 7.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.1", ClampMax = "600.0", Units = "s"))
	float CreakMaxSeconds = 20.f;

	/** Brief 54: a creak comes from a point between these distances from the pawn, in any direction, above or below as well. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "200.0", Units = "m"))
	float CreakNearM = 12.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "300.0", Units = "m"))
	float CreakFarM = 35.f;

	/** Brief 54: each creak's pitch is drawn within 1 +- this. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "0.5"))
	float CreakPitchSpread = 0.15f;

	/**
	 * Brief 54: a creak fades from its place as the doors' sounds do (linearly) to nothing at this distance: farther than
	 * WorldFalloffCm, so that a creak from CreakFarM is still heard.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio", meta = (ClampMin = "100.0", ClampMax = "30000.0", Units = "cm"))
	float CreakFalloffCm = 6000.f;

	/** The slot of an effect; null for MenuMusic (and Count), which has no volume. */
	const FGameSoundSlot* FindEffect(EGameSound Sound) const;
	FGameSoundSlot* FindEffect(EGameSound Sound);

	/** The sound reference of Sound: its effect slot's, or MenuMusic. */
	const TSoftObjectPtr<USoundBase>& GetSound(EGameSound Sound) const;
	TSoftObjectPtr<USoundBase>& GetSound(EGameSound Sound);

	/** The volume an effect plays at (its slot's, clamped); 1 for the music, whose level is the file's own. */
	float GetVolume(EGameSound Sound) const;

	float GetHatchPitch() const { return FMath::Clamp(HatchPitch, 0.1f, 2.f); }
	float GetMotionFadeInSeconds() const { return FMath::Clamp(MotionFadeInSeconds, 0.f, 2.f); }
	float GetMotionFadeOutSeconds() const { return FMath::Clamp(MotionFadeOutSeconds, 0.f, 2.f); }
	float GetWorldFalloffCm() const { return FMath::Clamp(WorldFalloffCm, 100.f, 20000.f); }
	float GetMusicFadeInSeconds() const { return FMath::Clamp(MusicFadeInSeconds, 0.f, 10.f); }
	float GetMusicFadeOutSeconds() const { return FMath::Clamp(MusicFadeOutSeconds, 0.f, 10.f); }
	float GetParadiseAmbienceFadeInSeconds() const { return FMath::Clamp(ParadiseAmbienceFadeInSeconds, 0.f, 10.f); }
	float GetParadiseAmbienceCutSeconds() const { return FMath::Clamp(ParadiseAmbienceCutSeconds, 0.f, 1.f); }
	float GetParadiseAmbienceFadeOutSeconds() const { return FMath::Clamp(ParadiseAmbienceFadeOutSeconds, 0.f, 5.f); }
	float GetChamberHumFullRadiusCm() const { return FMath::Clamp(ChamberHumFullRadiusCm, 0.f, 10000.f); }
	float GetChamberHumFalloffCm() const { return FMath::Clamp(ChamberHumFalloffCm, 100.f, 20000.f); }
	float GetChamberHumFadeSeconds() const { return FMath::Clamp(ChamberHumFadeSeconds, 0.01f, 5.f); }

	/** Brief 36B: the hum's volume share and pitch at a battery fraction (the Hum values, clamped, linear in between). */
	float GetHumVolumeAt(float Battery) const { return FMath::Lerp(FMath::Clamp(HumVolumeEmpty, 0.01f, 4.f), FMath::Clamp(HumVolumeFull, 0.01f, 4.f), FMath::Clamp(Battery, 0.f, 1.f)); }
	float GetHumPitchAt(float Battery) const { return FMath::Lerp(FMath::Clamp(HumPitchEmpty, 0.4f, 2.f), FMath::Clamp(HumPitchFull, 0.4f, 2.f), FMath::Clamp(Battery, 0.f, 1.f)); }
	float GetHumVolumeFull() const { return FMath::Clamp(HumVolumeFull, 0.01f, 4.f); }
	float GetHumPitchFull() const { return FMath::Clamp(HumPitchFull, 0.4f, 2.f); }

	float GetStepStrideCm() const { return FMath::Clamp(StepStrideCm, 10.f, 500.f); }
	float GetStepPitchSpread() const { return FMath::Clamp(StepPitchSpread, 0.f, 0.5f); }
	float GetStepVolumeSpread() const { return FMath::Clamp(StepVolumeSpread, 0.f, 0.9f); }
	float GetStepStoppedVolume() const { return FMath::Clamp(StepStoppedVolume, 0.f, 1.f); }
	float GetStepStoppedLowPassHz() const { return FMath::Clamp(StepStoppedLowPassHz, 20.f, 20000.f); }
	float GetCreakVolume() const { return FMath::Clamp(CreakVolume, 0.f, 4.f); }
	float GetCreakMinSeconds() const { return FMath::Clamp(CreakMinSeconds, 0.1f, 600.f); }
	float GetCreakMaxSeconds() const { return FMath::Max(FMath::Clamp(CreakMaxSeconds, 0.1f, 600.f), GetCreakMinSeconds()); }
	float GetCreakNearCm() const { return FMath::Clamp(CreakNearM, 0.f, 200.f) * 100.f; }
	float GetCreakFarCm() const { return FMath::Max(FMath::Clamp(CreakFarM, 0.f, 300.f) * 100.f, GetCreakNearCm()); }
	float GetCreakPitchSpread() const { return FMath::Clamp(CreakPitchSpread, 0.f, 0.5f); }
	float GetCreakFalloffCm() const { return FMath::Clamp(CreakFalloffCm, 100.f, 30000.f); }
};

/**
 * Project settings of the game (Project Settings > Game > The Last Shift), stored as text in Config/DefaultGame.ini.
 * Sole owner of the run's map order, of every area's recipe and seed, of the per-act jump tuning, of the scan colours, of
 * the suit's text colours and log and twin AI typing, of the home AI's text degradation (thresholds and typing speeds),
 * of the text scenes' typing and ending condition, and of which narrative tables the game reads: the area generator, the run subsystem, the home state subsystem and the home AI
 * read them from here and copy nothing.
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "The Last Shift"))
class THELASTSHIFT_API UTheLastShiftSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	static const UTheLastShiftSettings* Get() { return GetDefault<UTheLastShiftSettings>(); }

	virtual FName GetCategoryName() const override { return TEXT("Game"); }

	/** The four area maps, in the order they are travelled. A map's act is its position in this list (1-4). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Run")
	TArray<TSoftObjectPtr<UWorld>> AreaMaps;

	/** One recipe per act, same order as AreaMaps. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Run")
	TArray<FAreaRecipe> AreaRecipes;

	/** One seed per act, same order as AreaMaps. Used in the game only if tls.AreaValidate passes for it. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Run", meta = (ClampMin = "0", ClampMax = "999999"))
	TArray<int32> AreaSeeds;

	/** Recipe of any area map outside AreaMaps (AreaTest). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Test")
	FAreaRecipe TestRecipe;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Test", meta = (ClampMin = "0", ClampMax = "999999"))
	int32 TestSeed = 1;

	/** One entry per act, same order as AreaMaps: what a full time jump costs in that act. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Home")
	TArray<FActTuning> ActTuning;

	/** Jump tuning of any map outside AreaMaps (TestLidar, AreaTest). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Test")
	FActTuning TestActTuning;

	/** Brief 29: the modelled forms of the entity's figure (each act picks its own in ActTuning). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Entity")
	FEntityForms EntityForms;

	/** A graze (a voluntary Resume with the figure within the entity's GrazeRadius) jumps by this fraction of the act's values. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Home", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float GrazeJumpFraction = 0.25f;

	/** Every colour a scan can show: the one owner of those colours (see FScanColors). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Readability")
	FScanColors ScanColors;

	/**
	 * Custom depth stencil value of the meshes shown as interactables (terminals, closed doors) and the lidar colour
	 * channel the scan director gives ScanColors.Interactable. The one owner of that number.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Readability", meta = (ClampMin = "1", ClampMax = "4"))
	int32 InteractableScanChannel = 1;

	/** Scan points behind geometry: occluded intensity, link time, fade time. The one owner of those values. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Readability")
	FScanOcclusion ScanOcclusion;

	/** Neighbour lines between scan points: neighbours, distance, width, intensity, angle limit, cap. The one owner of those values. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Readability")
	FScanLinks ScanLinks;

	/** Scan memory by density: the ratio and the tolerance. The one owner of those values. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Readability")
	FScanMemory ScanMemory;

	/** The scan's wave: the front's speed and the latest a point appears. The one owner of those values. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Readability")
	FScanReveal ScanReveal;

	/**
	 * Brief 58: the row of the message table (its key, never its words) after which, in area 1, the suit shows the Stop
	 * key (the Stop hint): once that row is typed out on the channel; dropped (Silent) or refused, when it would have been
	 * said; with no row of that key, once area 1's AreaStart rows are done, or at once when there are none. None: the
	 * hint shows once the AreaStart rows are done.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Suit")
	FName StopHintRow = TEXT("A1_AreaStart_2");

	/**
	 * Brief 58: while the text channel has something still to say (a message typed or held on it, or waiting in its queue,
	 * of any of its voices), no area exit lets the player through: an invisible wall in front of the exit's box stops the
	 * pawn. Off: no wall, as before.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Suit")
	bool bExitHold = true;

	/** Brief 58: when the pawn walks into an exit's wall, the frame line of the channel's box blinks for this long. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Suit", meta = (ClampMin = "0.1", ClampMax = "10.0", Units = "s"))
	float ExitHoldBlinkSeconds = 2.f;

	/** Brief 58: the blinks a second (each one its bright half, then its own colour). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Suit", meta = (ClampMin = "0.5", ClampMax = "15.0"))
	float ExitHoldBlinksPerSecond = 3.f;

	/** Brief 58: the frame line's colour in the bright half of a blink: clearly brighter than StdCore's frame colour. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Suit")
	FLinearColor ExitHoldBlinkColor = FLinearColor(0.85f, 0.87f, 0.9f, 1.f);

	float GetExitHoldBlinkSeconds() const { return FMath::Clamp(ExitHoldBlinkSeconds, 0.1f, 10.f); }
	float GetExitHoldBlinksPerSecond() const { return FMath::Clamp(ExitHoldBlinksPerSecond, 0.5f, 15.f); }

	/**
	 * Brief 60: a door of the prologue's maps that opens by itself once a group's lines are said (the arrival's exit door,
	 * the way home's door) answers a player whose front comes this close to its shut panel while the channel still speaks:
	 * the channel's frame blinks and the Skip line hint shows (FHeldDoorWatch). A door opened from a terminal (home's
	 * hangar door) answers at the terminal's own reach, where its prompt would show.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Suit", meta = (ClampMin = "10.0", ClampMax = "1000.0", Units = "cm"))
	float HeldDoorReachCm = 150.f;

	float GetHeldDoorReachCm() const { return FMath::Clamp(HeldDoorReachCm, 10.f, 1000.f); }

	/**
	 * The modelled body of the power terminals (SM_TerminalBody: 40 x 60 x 120 cm, pivot at its base centre, front +X, a
	 * collision box of that size). The one owner of the reference: every terminal with bModelledBody shows it.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Readability", meta = (AllowedClasses = "/Script/Engine.StaticMesh"))
	TSoftObjectPtr<UStaticMesh> TerminalBodyMesh;

	/**
	 * Brief 26: the twin AI's terminal's own body (SM_TwinTerminal: about 300 x 300 cm, pivot at the centre of its base,
	 * front +X, its back set into the wall), shown instead of TerminalBodyMesh by the twin AI's terminal with
	 * bModelledBody. The one owner of the reference.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Readability", meta = (AllowedClasses = "/Script/Engine.StaticMesh"))
	TSoftObjectPtr<UStaticMesh> TwinTerminalBodyMesh;

	/**
	 * Brief 27: the surface of every screen that shows nothing (MI_Surface_Screen: black, opaque, not emissive), shown by
	 * the plate laid over each screen's face (the power terminals' slanted panel, the log console's screen, the twin AI's
	 * terminal's desk, the monitor room's monitors). The one owner of the reference; its folder is always cooked.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Readability", meta = (AllowedClasses = "/Script/Engine.MaterialInterface"))
	TSoftObjectPtr<UMaterialInterface> ScreenMaterial;

	/**
	 * Brief 38: the level of the light fixtures' lit plates (M_LampGlow: unlit, emissive, the light's colour times this): a
	 * lit face, no pixel of it above 240 levels from 3 m. Read by ALightFixture alone, every frame (a change shows at once).
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Readability", meta = (ClampMin = "0.0", ClampMax = "20.0"))
	float LampGlowLevel = 1.f;

	/**
	 * The legend's floor: the least brightness (the V of the colour as shown, 0 to 1) the player can give a scan colour on
	 * the legend's page, so that no colour of a scan can be made black. Hue and saturation are free. Read by
	 * UScanColorChoice, the one owner of the colours a scan shows, for the page's brightness slider and for every chosen
	 * colour it gives.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Readability", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float LegendMinBrightness = 0.35f;

	/** Brief 26: the first payment at the twin AI's terminal, which wakes it and plays part 1. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Energy", meta = (ClampMin = "0", ClampMax = "99"))
	int32 TwinAIWakeCost = 2;

	/** Brief 26: every later payment at the twin AI's terminal (one part each). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Energy", meta = (ClampMin = "0", ClampMax = "99"))
	int32 TwinAIPartCost = 1;

	/** The travel screen stays black at least this long, even when the next area is ready sooner. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Travel", meta = (ClampMin = "0.0", ClampMax = "30.0", Units = "s"))
	float TravelHoldSeconds = 4.f;

	/** The travel screen's progress bar after each step of an area build (reported by the run subsystem). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Travel")
	FTravelProgressFractions TravelProgress;

	/**
	 * The home AI's messages (FAIMessageRow), imported from Narrative/DT_AIMessages.csv. Also the travel screen's label:
	 * the AreaEntry row of the destination act (none: no label).
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Narrative", meta = (AllowedClasses = "/Script/Engine.DataTable"))
	TSoftObjectPtr<UDataTable> AIMessagesTable;

	/** The ending texts (FEndingRow: Inject, Open, Loss), imported from Narrative/DT_Endings.csv. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Narrative", meta = (AllowedClasses = "/Script/Engine.DataTable"))
	TSoftObjectPtr<UDataTable> EndingsTable;

	/** The other humanity's logs (FLogRow), imported from Narrative/DT_Logs.csv. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Narrative", meta = (AllowedClasses = "/Script/Engine.DataTable"))
	TSoftObjectPtr<UDataTable> LogsTable;

	/** The twin AI's messages (FTwinAIRow), imported from Narrative/DT_TwinAI.csv. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Narrative", meta = (AllowedClasses = "/Script/Engine.DataTable"))
	TSoftObjectPtr<UDataTable> TwinAITable;

	/**
	 * The engineer's lines on the text channel (FEngineerLineRow), each before a row of AIMessagesTable or PrologueTable,
	 * imported from Narrative/DT_EngineerLines.csv.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Narrative", meta = (AllowedClasses = "/Script/Engine.DataTable"))
	TSoftObjectPtr<UDataTable> EngineerLinesTable;

	/** Where log terminals show their entries: on their surface, or in a suit panel on screen. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Twin Writing")
	ELogDisplay LogDisplay = ELogDisplay::Surface;

	/** Speed at which the suit types the translation of a log entry over its barcodes. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Twin Writing", meta = (ClampMin = "1.0", ClampMax = "500.0"))
	float LogCharsPerSecond = 40.f;

	/** Fixed typing speed of the twin AI's messages (never slowed by the home battery). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Twin Writing", meta = (ClampMin = "1.0", ClampMax = "500.0"))
	float TwinCharsPerSecond = 40.f;

	/** In a twin AI message the translation follows this many characters behind the barcodes, and catches up at the end. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Twin Writing", meta = (ClampMin = "0", ClampMax = "200"))
	int32 TranslationLagChars = 10;

	/** Every colour of the suit's text: the one owner of those colours (see FSuitTextColors). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Twin Writing")
	FSuitTextColors TextColors;

	/** The battery thresholds of the five levels of the home AI's text and its typing speeds: their one owner. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Text Channel")
	FTextDegradationTuning TextDegradation;

	/** The lines of the full-screen text scenes (FSceneRow: the prologue, the home AI's last message), imported from Narrative/DT_Scenes.csv. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Narrative", meta = (AllowedClasses = "/Script/Engine.DataTable"))
	TSoftObjectPtr<UDataTable> ScenesTable;

	/** Typing speed of every line of a text scene, whatever its voice. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Scenes", meta = (ClampMin = "1.0", ClampMax = "500.0"))
	float SceneCharsPerSecond = 40.f;

	/**
	 * Brief 27: the static at a text scene's cut, at the first change from a line on the paradise's white to a line on
	 * black (where the interruption's noise plays): the background is noise for StaticSeconds, then fades to the line's
	 * black over StaticFadeSeconds.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Scenes", meta = (ClampMin = "0.0", ClampMax = "30.0", Units = "s"))
	float StaticSeconds = 2.f;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Scenes", meta = (ClampMin = "0.0", ClampMax = "30.0", Units = "s"))
	float StaticFadeSeconds = 0.5f;

	/**
	 * Brief 62: the prologue's scene opens on the paradise's white alone: its first line (on the white) starts this long after
	 * the paradise's ambience has faded in (Audio.ParadiseAmbienceFadeInSeconds after the white appears), on the scene's own
	 * clock. Only the prologue's scene and only its first line wait.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Scenes", meta = (ClampMin = "0.0", ClampMax = "10.0", Units = "s"))
	float PrologueFirstLineWaitSeconds = 1.5f;

	/**
	 * The ending "Open the structure" is offered only when the suit's archive holds at least this many parts of the twin
	 * AI. 0 = every part of the twin AI's table.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Scenes", meta = (ClampMin = "0", ClampMax = "99"))
	int32 OpenEndingTwinParts = 0;

	// --- The prologue's maps ---

	/**
	 * On: "New game" goes from the text scene to PrologueHomeMap, then PrologueArrivalMap, then area 1. Off (or a map
	 * unset): from the text scene straight to area 1.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue")
	bool bPrologueMaps = true;

	/**
	 * The home: print room, one corridor to the hangar, the monitor room with the hologram off the corridor's side, the
	 * hangar entered from its side, and the ship. Outside the run (act 0).
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue")
	TSoftObjectPtr<UWorld> PrologueHomeMap;

	/** The arrival hangar of the twin structure, its hatch and the door to area 1. Outside the run (act 0). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue")
	TSoftObjectPtr<UWorld> PrologueArrivalMap;

	/** The home AI's lines in the prologue's maps and on the flight (FPrologueRow), imported from Narrative/DT_Prologue.csv. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Narrative", meta = (AllowedClasses = "/Script/Engine.DataTable"))
	TSoftObjectPtr<UDataTable> PrologueTable;

	/**
	 * Brief 31A: the home AI's lines on the way home (FPrologueRow, groups Return, Landing, Passage, Chamber: EpilogueGroups),
	 * imported from Narrative/DT_Epilogue.csv.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Narrative", meta = (AllowedClasses = "/Script/Engine.DataTable"))
	TSoftObjectPtr<UDataTable> EpilogueTable;

	/**
	 * Brief 31A: the way home. On: area 4's exit travels to PrologueHomeMap in its return state (the flight back), whose
	 * corridor opens the ending; the return is a fifth entry of the run after the four areas'. Off: area 4's exit opens the
	 * ending as before, PrologueHomeMap is only ever in its departure state, and no return entry is taken, offered or restored.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue")
	bool bReturnHome = true;

	/**
	 * The battery's chamber. On (with the way home on and ChamberMap set): the exit of the way home's corridor travels to
	 * ChamberMap behind the travel screen (the first Passage row of the epilogue table as its label), where the ending is
	 * chosen in the dialog of its one terminal. Off: the corridor's exit opens the ending's list, as with the way home alone.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue")
	bool bChoiceChamber = true;

	/** The battery's chamber: one closed room of home's pieces, outside the run (no act, no snapshot of its own). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue")
	TSoftObjectPtr<UWorld> ChamberMap;

	/**
	 * Seconds of the run's clock a button of the chamber's choice dialog is held (the mouse button kept down on it, or the
	 * confirm key while it is focused) before its ending is chosen. Read only by the dialog's buttons.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue", meta = (ClampMin = "0.2", ClampMax = "10.0", Units = "s"))
	float ChoiceHoldSeconds = 3.f;

	/** Brief 36B: the reach of the chamber's terminal (AChoiceTerminal), from its centre on the floor: from 2 m in front of it. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue", meta = (ClampMin = "50.0", ClampMax = "1000.0", Units = "cm"))
	float ChoiceTerminalReachCm = 230.f;

	/** Brief 36B: the lock's panel opens by itself this long (run's clock, Normal time) after the travel screen is gone. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue", meta = (ClampMin = "0.0", ClampMax = "30.0", Units = "s"))
	float LockOpenDelaySeconds = 1.f;

	/** Brief 36B: the lock's panel slides open over this, then stays open. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue", meta = (ClampMin = "0.2", ClampMax = "30.0", Units = "s"))
	float LockOpenSeconds = 2.f;

	/**
	 * Brief 36B: after a choice is held through, the hall answers for this long (run's clock, Normal time): Inject, the
	 * battery is fed; Open, the structure lets go. Everything it does reaches its end state at the end of this time.
	 * Nothing answers the player during it. Then the hall holds still for AftermathHoldSeconds before the ending opens.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue", meta = (ClampMin = "0.0", ClampMax = "30.0", Units = "s"))
	float ChoiceAftermathSeconds = 6.f;

	/**
	 * After the aftermath the hall holds still for this long (run's clock, Normal time) as the aftermath left it, charged or
	 * dark and silent; nothing answers the player. Then the ending opens.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue", meta = (ClampMin = "0.0", ClampMax = "30.0", Units = "s"))
	float AftermathHoldSeconds = 3.f;

	/** Brief 36B: Inject drives the glow and the hum past their full values by this share at the aftermath's end. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue", meta = (ClampMin = "0.0", ClampMax = "4.0"))
	float AftermathSurge = 0.5f;

	/**
	 * Brief 53: after Open the hall's lights fall steadily from their level to nothing, across the aftermath and into the
	 * hold, and are out this long before the ending's text opens (ChoiceAftermathSeconds + AftermathHoldSeconds minus this
	 * after the choice; a Stop holds the fall's clock).
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue", meta = (ClampMin = "0.0", ClampMax = "30.0", Units = "s"))
	float AftermathLightsOutLeadSeconds = 0.5f;

	/**
	 * Brief 53: after Open the racks' small lights go out one after another over this last stretch of the monitors' going
	 * black, the last of them with the last monitor; then none is shown until the ending.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue", meta = (ClampMin = "0.0", ClampMax = "30.0", Units = "s"))
	float AftermathRackLightsOutSeconds = 1.f;

	/** Brief 36B: the battery's look in its hall; the one owner of its values. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue")
	FBatteryLook BatteryLook;

	/** BatteryLook, every value clamped (the Full values at least the Empty ones, the spacing at least the pulse). */
	FBatteryLook GetBatteryLook() const;

	/** The main menu's moving background: the one owner of its values. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Menu")
	FMenuBackdropTuning MenuBackdrop;

	/** MenuBackdrop, every value clamped; the wave crossing the field within half a pulse, the step, the glows and the fade each within 0.45 of a pulse. */
	FMenuBackdropTuning GetMenuBackdropTuning() const;

	float GetChoiceTerminalReachCm() const { return FMath::Clamp(ChoiceTerminalReachCm, 50.f, 1000.f); }
	float GetLockOpenDelaySeconds() const { return FMath::Clamp(LockOpenDelaySeconds, 0.f, 30.f); }
	float GetLockOpenSeconds() const { return FMath::Clamp(LockOpenSeconds, 0.2f, 30.f); }
	float GetChoiceAftermathSeconds() const { return FMath::Clamp(ChoiceAftermathSeconds, 0.f, 30.f); }
	float GetAftermathHoldSeconds() const { return FMath::Clamp(AftermathHoldSeconds, 0.f, 30.f); }
	float GetAftermathSurge() const { return FMath::Clamp(AftermathSurge, 0.f, 4.f); }
	float GetAftermathLightsOutLeadSeconds() const { return FMath::Clamp(AftermathLightsOutLeadSeconds, 0.f, 30.f); }
	float GetAftermathRackLightsOutSeconds() const { return FMath::Clamp(AftermathRackLightsOutSeconds, 0.f, 30.f); }

	/** Normal-time seconds the arrival hangar's hatch takes to close once the player has left the ship. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue", meta = (ClampMin = "0.5", ClampMax = "30.0", Units = "s"))
	float HatchCloseSeconds = 4.f;

	/**
	 * Normal-time seconds between the home AI's Door lines in the arrival hangar (or, with none, its Hatch lines, or, with
	 * neither, the hatch closing) and the exit door opening. Stands still while Stopped and behind the pause menu.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue", meta = (ClampMin = "0.0", ClampMax = "30.0", Units = "s"))
	float ExitDoorDelaySeconds = 2.f;

	/**
	 * Brief 46: the run's seconds a door (ADoorDevice: the areas' gates, the hand-built maps' doors) takes to rise open or
	 * to come down shut, the whole travel; a motion from in between takes the share of it its travel left. Still while
	 * Stopped and behind the pause menu. A door's powered time counts from the start of its opening.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Doors", meta = (ClampMin = "0.1", ClampMax = "10.0", Units = "s"))
	float DoorMoveSeconds = 0.8f;

	/** DoorMoveSeconds, clamped. */
	float GetDoorMoveSeconds() const { return FMath::Clamp(DoorMoveSeconds, 0.1f, 10.f); }

	/** Normal-time seconds the home hangar's entry door takes to close behind the player once wholly inside the hangar. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue", meta = (ClampMin = "0.5", ClampMax = "30.0", Units = "s"))
	float HomeDoorCloseSeconds = 2.f;

	/** Normal-time seconds the home hangar's hatch takes to open once the entry door is closed. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue", meta = (ClampMin = "0.5", ClampMax = "30.0", Units = "s"))
	float HomeHatchOpenSeconds = 4.f;

	/** Normal-time seconds the home ship's hatch takes to open once the hangar's hatch is open. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue", meta = (ClampMin = "0.5", ClampMax = "30.0", Units = "s"))
	float ShipHatchOpenSeconds = 3.f;

	/** In PrologueHomeMap the flashlight works (true) or is off with its input ignored (false). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue")
	bool bFlashlightAtHome = false;

	/** In PrologueArrivalMap the flashlight works as in the areas; this is whether it is on when the map starts. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue")
	bool bFlashlightOnAtArrival = false;

	/** The twin structure's hologram in the monitor room. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue")
	FHologramTuning Hologram;

	/** Brief 27: the indicator lights of the monitor room's racks; the one owner of their values. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Prologue")
	FRackLightsTuning RackLights;

	/** RackLights, every value clamped (the longest period at least the shortest). */
	FRackLightsTuning GetRackLightsTuning() const;

	/** The look of home and of the twin structure (Brief 21): the one owner of every value of the two variants. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Surface Look")
	FSurfaceLook SurfaceLook;

	/** True when the map named PackageName shows home's variant (SurfaceLook.HomeMaps; PIE prefix ignored). */
	bool IsHomeLookMap(const FString& PackageName) const;

	/** SurfaceLook's Home (bHome) or Twin variant, every value clamped. */
	FSurfaceVariant GetSurfaceVariant(bool bHome) const;

	/** The flashlight's values (Brief 21): the one owner; the pawn applies them at BeginPlay. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Flashlight")
	FFlashlightTuning Flashlight;

	/** Flashlight, every value clamped (the outer cone at least the inner one). */
	FFlashlightTuning GetFlashlightTuning() const;

	/** The game's sounds and music (Brief 24): the one owner of every sound reference and its volume. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Audio")
	FGameAudio Audio;

	/** bPrologueMaps, with both prologue maps set. */
	bool ArePrologueMapsOn() const { return bPrologueMaps && !PrologueHomeMap.IsNull() && !PrologueArrivalMap.IsNull(); }

	/** bReturnHome, with the home map set. */
	bool IsReturnHomeOn() const { return bReturnHome && !PrologueHomeMap.IsNull(); }

	/** bChoiceChamber, with the way home on and the chamber's map set. */
	bool IsChoiceChamberOn() const { return bChoiceChamber && IsReturnHomeOn() && !ChamberMap.IsNull(); }

	/** True for the battery's chamber's map (ChamberMap; PIE prefix ignored). */
	bool IsChamberMap(const FString& PackageName) const;

	/** ChoiceHoldSeconds, clamped. */
	float GetChoiceHoldSeconds() const { return FMath::Clamp(ChoiceHoldSeconds, 0.2f, 10.f); }

	/** 1 for the prologue's home map, 2 for its arrival map (PIE prefix ignored), 0 for any other map. */
	int32 GetPrologueStageOfMap(const FString& PackageName) const;

	/** HatchCloseSeconds, clamped. */
	float GetHatchCloseSeconds() const { return FMath::Clamp(HatchCloseSeconds, 0.5f, 30.f); }

	/** ExitDoorDelaySeconds, clamped. */
	float GetExitDoorDelaySeconds() const { return FMath::Clamp(ExitDoorDelaySeconds, 0.f, 30.f); }

	/** HomeDoorCloseSeconds, clamped. */
	float GetHomeDoorCloseSeconds() const { return FMath::Clamp(HomeDoorCloseSeconds, 0.5f, 30.f); }

	/** HomeHatchOpenSeconds, clamped. */
	float GetHomeHatchOpenSeconds() const { return FMath::Clamp(HomeHatchOpenSeconds, 0.5f, 30.f); }

	/** ShipHatchOpenSeconds, clamped. */
	float GetShipHatchOpenSeconds() const { return FMath::Clamp(ShipHatchOpenSeconds, 0.5f, 30.f); }

	/**
	 * The flashlight of a map, by its prologue stage (GetPrologueStageOfMap): returns whether it works there, and sets
	 * bInOutOnAtStart to whether it starts on. The prologue's maps decide both here (bFlashlightAtHome,
	 * bFlashlightOnAtArrival); every other map (stage 0) keeps the pawn's own default, passed in.
	 */
	bool GetMapFlashlight(int32 PrologueStage, bool& bInOutOnAtStart) const;

	/** Hologram, every value clamped. */
	FHologramTuning GetHologramTuning() const;

	/** PrologueTable, loaded (null when unset or missing). */
	UDataTable* LoadPrologueTable() const;

	/** EpilogueTable, loaded (null when unset or missing). */
	UDataTable* LoadEpilogueTable() const;

	/** The table a group of home AI lines lives in: EpilogueTable for the epilogue's groups (EpilogueGroups), else PrologueTable. */
	UDataTable* LoadGroupTable(FName Group) const;

	/** Level of the home AI's text at a battery fraction, with the thresholds of TextDegradation (clamped). */
	ETextDegradation GetTextLevel(double BatteryFraction) const;

	/** Typing speed of the home AI's text at a battery fraction (TextDegradation's speeds, clamped, linear in between). */
	float GetTextCharsPerSecond(double BatteryFraction) const;

	/** SceneCharsPerSecond, clamped. */
	float GetSceneCharsPerSecond() const { return FMath::Clamp(SceneCharsPerSecond, 1.f, 500.f); }

	/** StaticSeconds and StaticFadeSeconds, clamped. */
	float GetStaticSeconds() const { return FMath::Clamp(StaticSeconds, 0.f, 30.f); }
	float GetStaticFadeSeconds() const { return FMath::Clamp(StaticFadeSeconds, 0.f, 30.f); }

	/** Brief 62: PrologueFirstLineWaitSeconds, clamped. */
	float GetPrologueFirstLineWaitSeconds() const { return FMath::Clamp(PrologueFirstLineWaitSeconds, 0.f, 10.f); }

	/** Twin AI parts the archive must hold for "Open the structure": OpenEndingTwinParts, or every part of the twin table for 0. */
	int32 GetOpenEndingTwinParts() const;

	/** Text and background colour of a scene line spoken by Voice (from TextColors). */
	void GetSceneVoiceColors(ESceneVoice Voice, FLinearColor& OutText, FLinearColor& OutBackground) const;

	/** ScenesTable, loaded (null when unset or missing). */
	UDataTable* LoadScenesTable() const;

	/** LogsTable, loaded (null when unset or missing). */
	UDataTable* LoadLogsTable() const;

	/** TwinAITable, loaded (null when unset or missing). */
	UDataTable* LoadTwinAITable() const;

	/** EngineerLinesTable, loaded (null when unset or missing). */
	UDataTable* LoadEngineerLinesTable() const;

	/** TextColors of the project settings. */
	static const FSuitTextColors& GetTextColors() { return Get()->TextColors; }

	/** LogCharsPerSecond, clamped. */
	float GetLogCharsPerSecond() const { return FMath::Clamp(LogCharsPerSecond, 1.f, 500.f); }

	/** TwinCharsPerSecond, clamped. */
	float GetTwinCharsPerSecond() const { return FMath::Clamp(TwinCharsPerSecond, 1.f, 500.f); }

	/** TranslationLagChars, clamped. */
	int32 GetTranslationLagChars() const { return FMath::Clamp(TranslationLagChars, 0, 200); }

	/** AIMessagesTable, loaded (null when unset or missing). */
	UDataTable* LoadAIMessagesTable() const;

	/** EndingsTable, loaded (null when unset or missing). */
	UDataTable* LoadEndingsTable() const;

	/** Text of the ending row RowName (Inject, Open, Loss), in full; empty when there is none. */
	FText GetEndingText(FName RowName) const;

	/** Act of the map named PackageName (1-based position in AreaMaps, PIE prefix ignored); 0 when it is not an area map. */
	int32 GetActOfMap(const FString& PackageName) const;

	/** Recipe of Act (1-4), or the test recipe for 0; null when the act has none. */
	const FAreaRecipe* FindRecipe(int32 Act) const;

	/** Seed of Act (1-4), or the test seed for 0; -1 when the act has none. */
	int32 GetSeed(int32 Act) const;

	/** Jump tuning of Act (1-4), or the test tuning for 0, with every value clamped; false when the act has none. */
	bool GetActTuning(int32 Act, FActTuning& OutTuning) const;

	/** The entity's form in Act (ActTuning's EntityForm); act 0 (a map outside AreaMaps) and an act with no entry take act 1's. */
	EEntityForm GetEntityFormOfAct(int32 Act) const;

	/** The entry of a modelled form in EntityForms, or null (Procedural, or a form with no entry). */
	const FEntityFormTuning* FindEntityForm(EEntityForm Form) const;

	/** GrazeJumpFraction, clamped to [0, 1]. */
	float GetGrazeJumpFraction() const { return FMath::Clamp(GrazeJumpFraction, 0.f, 1.f); }

	/** ScanColors of the project settings. */
	static const FScanColors& GetScanColors() { return Get()->ScanColors; }

	/** ScanOcclusion of the project settings (clamped where it is pushed, by the lidar). */
	static const FScanOcclusion& GetScanOcclusion() { return Get()->ScanOcclusion; }

	/** ScanLinks of the project settings (clamped where it is pushed, by the lidar). */
	static const FScanLinks& GetScanLinks() { return Get()->ScanLinks; }

	/** ScanMemory of the project settings (clamped where it is pushed, by the lidar). */
	static const FScanMemory& GetScanMemory() { return Get()->ScanMemory; }

	/** ScanReveal of the project settings (clamped where it is pushed, by the lidar). */
	static const FScanReveal& GetScanReveal() { return Get()->ScanReveal; }

	/** InteractableScanChannel of the project settings, clamped to [1, 4]. */
	static int32 GetInteractableScanChannel() { return FMath::Clamp(Get()->InteractableScanChannel, 1, 4); }

	/** The terminals' modelled body (loaded on first use), or null when none is set. */
	static UStaticMesh* GetTerminalBodyMesh() { return Get()->TerminalBodyMesh.LoadSynchronous(); }

	/** The twin AI's terminal's body (loaded on first use), or null when none is set. */
	static UStaticMesh* GetTwinTerminalBodyMesh() { return Get()->TwinTerminalBodyMesh.LoadSynchronous(); }

	/** The screens' surface (loaded on first use), or null when none is set. */
	static UMaterialInterface* GetScreenMaterial() { return Get()->ScreenMaterial.LoadSynchronous(); }

	/** LampGlowLevel, clamped. */
	static float GetLampGlowLevel() { return FMath::Clamp(Get()->LampGlowLevel, 0.f, 20.f); }

	/** LegendMinBrightness, clamped to [0, 1]. */
	static float GetLegendMinBrightness() { return FMath::Clamp(Get()->LegendMinBrightness, 0.f, 1.f); }

	/** TwinAIWakeCost and TwinAIPartCost, clamped. */
	static int32 GetTwinAIWakeCost() { return FMath::Clamp(Get()->TwinAIWakeCost, 0, 99); }
	static int32 GetTwinAIPartCost() { return FMath::Clamp(Get()->TwinAIPartCost, 0, 99); }

	/** The map a run starts in: the first entry of AreaMaps (null when the list is empty). */
	TSoftObjectPtr<UWorld> GetFirstAreaMap() const { return AreaMaps.Num() > 0 ? AreaMaps[0] : TSoftObjectPtr<UWorld>(); }
};
