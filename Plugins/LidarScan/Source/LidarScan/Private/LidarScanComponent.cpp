// Copyright 2026 <OWNER>. All rights reserved. See Plugins/LidarScan/LICENSE.

#include "LidarScanComponent.h"

#include "LidarScanLinks.h"
#include "LidarScanModule.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraDataInterfaceArrayFunctionLibrary.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "SceneView.h"
#include "Tasks/Task.h"
#include "TextureResource.h"
#include "TimerManager.h"
#include "UnrealClient.h"

#include <atomic>

#include UE_INLINE_GENERATED_CPP_BY_NAME(LidarScanComponent)

/**
 * Contract with the point system (NS_LidarPoints). Each scan slot is one system instance.
 *
 * Spawn (once per activation): burst of PointCount particles. Particle i takes texel (i % CaptureWidth, i / CaptureWidth),
 * offsets its UV by a hash of (i, JitterSeed) in [-SampleJitter, SampleJitter] texels per axis, reads depth at that
 * UV and is placed at
 *   CaptureOrigin + (CaptureForward + u' * TanHalfFov.x * CaptureRight + v' * TanHalfFov.y * CaptureUp) * (Depth - SurfaceBias)
 * with u', v' in [-1, 1] from the same jittered UV. SceneDepth is planar view depth, so the forward component of the
 * ray is exactly 1. That position is stored as Particles.LidarSurfacePosition (and copied to Particles.Position).
 * Samples with depth <= 1, >= MaxRange or < MinSampleDepth are killed. With NearThinningDistance > 0 the others are
 * kept only if
 *   rand3(i, JitterSeed, 1, 0).x < min(1, (Depth / NearThinningDistance)^2)
 * (a hash of the particle index and the per-scan seed: the same scan keeps the same samples on every frame, and the
 * stream differs from the jitter's). On a surface seen head-on the capture puts 1 / Depth^2 samples per unit area, so
 * the near field ends up with roughly the world spacing of a surface at NearThinningDistance. The raw depth is kept
 * per particle.
 *
 * Channels: the particle also reads G of the same texel (the jitter stays inside it and the texture is sampled nearest,
 * so it is the texel the depth came from, never filtered) and stores Particles.LidarChannel = G rounded to the nearest
 * integer if that is in [1, NumChannels], else 0 (the default channel). With channels off the target is R32f, G reads
 * 0 and every particle is in the default channel. With channels on the target is RGBA32f, filled by the capture's
 * post-process material ChannelCaptureMaterial (it replaces the tonemapper, so it is the last pass and writes the target
 * directly; the engine applies post-process materials only to a capture with a view state, so the channel capture keeps
 * one and marks every scan a camera cut): R = SceneDepth, the same planar depth as the depth-only capture, and G = CustomStencil where the custom
 * depth surface is the surface the sample hit (CustomDepth <= SceneDepth + max(1 cm, 0.1% of SceneDepth)), else 0.
 *
 * Spawn also reconstructs a surface normal, Particles.LidarNormal, from the depth gradient. The particle's own texel
 * (the jitter stays inside it, so nearest filtering reads that texel) and its four neighbours (+-1 texel per axis,
 * read at texel centres) are unprojected through their texel-centre rays; per axis the one-sided difference whose
 * depth is closer to the centre's is kept (a neighbour off the target edge, or with depth <= 1 or >= MaxRange, is
 * never kept). If even the kept neighbour differs from the centre depth by more than 0.25 x the centre depth, the
 * sample sits on a depth discontinuity (a one-texel-wide feature) and its normal is the capture ray. On a plane the
 * per-texel depth step only reaches 0.25 x depth at grazing angles under about 2 degrees (at a 256 capture over
 * about 100 degrees): a floor seen from eye height (1.6 m) farther than about 45 m, so with a long MaxRange the far
 * floor takes the capture ray as its normal. N =normalize(cross(Tangent X, Tangent Y)), then flipped if needed so that dot(N, CaptureOrigin - S) >= 0,
 * with S = LidarSurfacePosition: the normal points to the side of the surface the capture saw (the fallback capture
 * ray is flipped the same way). The angle term below only uses |dot|; the surface offset uses the sign.
 * A particle with LidarNormal = 0 (injected points, which have no normal) gets an angle term of 1.
 * e = 0.02 floors both cosines (same floor on both, so the term is exactly 1 from the scan's own pose): it only
 * guards the division and the pow; at that angle the clamp below already decides the result.
 *
 * Update (every frame): draw position, colour and size from the live parameters,
 *   Position = S + N * SurfaceOffset                                  if |N|^2 > 0.25,
 *   Position = S + normalize(ViewOrigin - S) * min(ViewOffsetMaxCm, 0.5 * |ViewOrigin - S|)   otherwise,
 *   rgb   = BaseColor.rgb * clamp(DepthTerm * AngleTerm, DensityBoostMin, DensityBoostMax),
 *   DepthTerm = clamp(pow(Spacing / PointPixelSize, DensityCompensation), DensityBoostMin, 1),
 *   Spacing = SampleDepth * 2 * TanHalfFov.x / CaptureWidth * Thin / (ViewPixelScale * zs)   (pixels),
 *   Thin = max(1, NearThinningDistance / max(Depth, 1)),
 *   BaseColor = ChannelColorK if LidarChannel = K in [1, NumChannels], PointColor otherwise (ChannelColor1..4, pushed
 *           live: rgb = Channels[K-1].Color.rgb * PointIntensity * Channels[K-1].IntensityMultiplier, a unused),
 *   AngleTerm = pow(max(saturate(|dot(N, Vview)|), e) / max(saturate(|dot(N, Vcapture)|), e), AngleCompensation),
 *   Vview = normalize(S - ViewOrigin), Vcapture = normalize(S - CaptureOrigin), e = 0.02,
 *   alpha = PointColor.a * lerp(1, AlphaFloor, Age / FadeDuration),
 *   size  = PointPixelSize * ViewPixelScale * z,
 *   z = max(dot(Position - ViewOrigin, ViewForward), 1), zs = max(dot(S - ViewOrigin, ViewForward), 1),
 *   SampleDepth = max(Depth - SurfaceBias, 1)
 * where ViewOrigin and ViewForward are the current camera, read on the GPU through a Camera Query data interface,
 * and ViewPixelScale = 2 / (Projection[1][1] * ViewHeightPixels) = 2 tan(VerticalFOV / 2) / ViewHeightPixels is
 * pushed by this component every frame. Sprites face the camera plane, so a sprite of world size s at planar view
 * depth z covers exactly s / (z * ViewPixelScale) pixels anywhere on screen: every point is PointPixelSize pixels.
 * The offset is a real displacement of the particle (no renderer camera offset), so the size needs no correction.
 * Both cosines of AngleTerm are absolute values, so a point seen from behind its own surface (through it, when points
 * behind geometry are shown) gets the same term as from the same angle in front. Size, compensation and offsets are
 * computed by the emitters, so every renderer and every point material of the system shows the same values.
 * It lifts sprites off their own surface so grazing views do not clip them; being a fixed world distance it never
 * carries a point through geometry thicker than the offset, whatever the viewing distance.
 * Spacing is the on-screen distance between neighbouring samples of the scan: a capture texel is SampleDepth * 2 *
 * TanHalfFov.x / CaptureWidth wide at the sample's depth (square texels), the near thinning keeps 1 / Thin^2 of the
 * samples there (so their spacing is Thin texels), and a length w at planar view depth zs covers w / (ViewPixelScale * zs)
 * pixels. While the scan's points are separate dots (Spacing >= PointPixelSize) DepthTerm is 1 and every point keeps
 * its level at any distance; once they merge, DepthTerm follows their on-screen density (at DensityCompensation 2), so
 * the merged surface stays at about the level of one dot. Each instance holds one scan, so a scan is dimmed by its own
 * spacing only. DepthTerm never brightens. Spacing does not include the surface angle: AngleTerm carries it.
 * Compensation reads S, not the drawn position: SampleDepth is the depth of S along CaptureForward (raw depth minus
 * the bias it was placed with), so from the scan's own pose (zs = SampleDepth) Spacing is 2 * TanHalfFov.x / CaptureWidth
 * * Thin / ViewPixelScale, the width of a capture texel in viewport pixels times Thin (for example about 9.8 pixels for a
 * 180 capture matching the FOV of a 1529-pixel-wide viewport, 12.3 at a depth of 2 m with NearThinningDistance 2.5 m),
 * and DepthTerm is 1 there whenever that is at least PointPixelSize.
 * PointColor.rgb already carries PointIntensity; the additive material multiplies rgb by alpha. The alpha of every
 * captured point, channel or not, is PointColor.a * fade: a channel changes the colour and intensity only.
 * ClearScans fades a scan out by scaling PointColor.a on that instance, so the system needs no extra parameter.
 *
 * Occlusion display. Each emitter has two sprite renderers with the same bindings. The first is the one described
 * above: material M_LidarPoint, so a point behind real geometry is hidden; it never changes with OccludedIntensity.
 * M_LidarPoint has no hardware depth test: it makes the test itself, on the same two values the second material reads,
 * and draws Base only where the fragment's device Z (Parameters.SvPosition.z) >= the scene's device Z at the same pixel
 * (LookupDeviceZ of the pixel; reversed Z: the test a depth-tested translucent material makes, equal depth included),
 * else nothing. A hardware test and a comparison in the shader could disagree by a rounding step where the two depths
 * tie (a sprite cut by its own surface), and a pixel was then drawn by neither renderer; with both tests in the
 * shaders on the same values, every pixel of a sprite falls to exactly one side. The second
 * draws with User.PointMaterial (MaterialUserParamBinding; M_LidarPointOccluded when unset) and is enabled by the user
 * bool User.OcclusionDisplay (RendererEnabledBinding), false by default: disabled, it generates and draws nothing, so
 * with OccludedIntensity = 0 (the component never sets either parameter) the points, the materials and the cost are
 * those of a component without occlusion display. With OccludedIntensity > 0 every slot gets User.OcclusionDisplay =
 * true and User.PointMaterial = one dynamic instance of OccludedPointMaterial (M_LidarPointOccluded) shared by all slots;
 * both go back to false / unset when OccludedIntensity returns to 0. That material is unlit, additive, two-sided, used
 * with Niagara sprites and has no depth test; with Base = the M_LidarPoint emissive (Particles.Color.rgb *
 * Particles.Color.a * disc), Zp the sprite's pixel depth (sprites face the camera plane: the particle's planar view
 * depth) and Zs(uv) the scene depth (opaque geometry), with F = OccludedFactor and W = F * BehindWeight, it adds
 *   0                                      if W <= 0,
 * at F = 1 (OccludedIntensity 1, or any pulse during its link time):
 *   Base * BehindWeight                    if the fragment's device Z < the scene's device Z at the same pixel,
 *   0                                      otherwise,
 * the exact complement of the first renderer's test (it keeps device Z >= scene device Z, on the same two values), so
 * the two renderers together draw every sprite pixel of a BehindWeight-1 point exactly once, never by neither and never
 * by both, whatever covers it: as if the points had no depth test, with no margin and no edge band; and between 0 and 1
 * (F < 1):
 *   0                                      if Zp <= Zs(pixel) * 1.001 + 2 cm   (in front, or sunk into its own surface:
 *                                                                               left to the first renderer),
 *   Base * W                               if Zp >  Zmax + max(5 cm, 0.01 * Zp)          (behind geometry),
 *   0                                      otherwise,
 *   Zmax = max of Zs at the pixel and at +-3 and +-8 pixels along each screen axis,
 * so the pixels of points in view are exactly those of the first renderer (it never removes light), a point sitting on
 * a surface in view (whose surface reaches farther than the point within 8 pixels) is never treated as hidden, and
 * behind a wall every neighbour sees the wall. Below 1, points within 8 pixels of an occluder's edge, and points behind
 * geometry by less than max(5 cm, 1% of depth) (a wall thinner than that margin), are drawn by neither renderer: they
 * stay hidden. OccludedFactor
 * is a scalar parameter of the instance, pushed by the component every frame of the pulse: 1 for LinkSeconds after the
 * newest scan started (every alive scan uses the one instance, so the older scans pulse with the new one), then
 * linearly to OccludedIntensity over OcclusionFadeSeconds, on world time (the clock of the scans' age fade: it stands
 * still while the game is paused). BehindWeight is Particles.DynamicMaterialParameter.x: the Points emitter writes no
 * dynamic parameter, so the material reads its default 1; the Injected emitter writes (InjectedBehindWeight[i], 1, 1, 1)
 * at spawn, 1 for sources with FLidarSourceSettings::bShowBehindGeometry and 0 otherwise, so other injected points stay
 * hidden behind geometry at every moment of the pulse. A channel only changes Base, so a hidden point keeps its
 * channel's colour.
 *
 * Neighbour lines (LinkNeighbours > 0, in either LinkMode). At 0 nothing below runs, whatever LinkMode: no write, no
 * readback, no search, no line particle. What
 * remains is the Lines emitter of each instance, with no particle, and the shared 1 x 1 placeholder target
 * (PlaceholderSampleTarget) bound to User.SampleTarget with User.ExportSamples false, because the system's render target
 * interface needs a bound target; with 16 scans alive these cost about 0.05 ms of GPU time.
 * User parameters: User.ExportSamples (bool), User.SampleTarget (texture render target), User.SampleTargetDI (render
 * target 2D interface bound to User.SampleTarget, inheriting its size and format), User.LinkSpawnCount and User.LinkCount
 * (int), User.LinkStarts and User.LinkEnds (position arrays), User.LinkStartNormals and User.LinkEndNormals (colour arrays),
 * User.LinkGrowth, User.LinePixelWidth and User.LineIntensity (float).
 *
 * The sample target, one layout shared by the spawn's write step and the search (LidarScanLinks): RGBA32f, 2W x H for a
 * W x H capture. The last module of the Points emitter's spawn, LidarExportSample (a scratch pad whose Custom HLSL node
 * sits on the parameter map's path), writes for spawn index i, x = i % W, y = i / W, when User.ExportSamples is true:
 *   texel (x, y)     = (LidarSurfacePosition.xyz, DataInstance.Alive ? LidarChannel : -1),
 *   texel (W + x, y) = (LidarNormal.xyz, 0).
 * Every particle of the burst writes, alive or not, so every texel of the capture is written on every scan. The component
 * creates the target per slot at run time (transient, not an asset), clears it to (0, 0, 0, -2) before each scan, binds the
 * placeholder target to slots that have none, and sets User.ExportSamples false while lines are off. One frame after the
 * scan's spawn has been issued (OnScanCompleted, then one frame) it queues one asynchronous GPU readback of the target:
 * the search reads the points the system spawned and never rebuilds them. A scan whose readback was not yet queued when a
 * newer scan started, or whose live samples (W >= 0) differ from its captured particles, gets no links (rejected). A
 * result for a scan that is gone (slot reused, cleared, component destroyed) is dropped and touches nothing. A finished
 * search waits LinkResultDelaySeconds (diagnostics, 0 in normal use) before it is handed to its scan, so that tests can make a
 * result arrive after its scan is gone.
 *
 * The search (worker thread), in the LinkMode the scan was taken with (FLidarLinkStats::Mode); only the search differs
 * between the two modes, the lines below are the same.
 * Nearest: for each live sample, its LinkNeighbours nearest live samples of the same channel among the samples within 3
 * texels in the capture (wider near the capture, where the thinning keeps few), within LinkMaxDistance and with normals at
 * most LinkMaxNormalAngle apart; a link joins two samples when each is among the other's nearest (mutual nearest
 * neighbours), so no point has more than LinkNeighbours links.
 * Grid: for each live sample at texel (x, y), the first live sample at (x + s, y), s = 1..R, and the first at (x, y + s),
 * s = 1..R, with R = 1 where the sample's depth is at least NearThinningDistance (a missing neighbour is a hole: an edge,
 * a sample out of range) and R = min(64, 1 + ceil(3 (Thin^2 - 1))) nearer, Thin = NearThinningDistance / depth (the
 * thinning keeps one sample in Thin^2 there); the link is kept when that sample is of the same channel, within
 * LinkMaxDistance and with normals at most LinkMaxNormalAngle apart; a live sample that fails ends the look (a link never
 * passes over a live sample), and the per-sample jitter stays inside its texel, so it never changes who is next. At most 4
 * links a point. Where the near thinning leaves gaps, a right link and a link below can cross on screen over a texel that
 * has no sample.
 * In both modes each link once, from its lower texel, in texel order (the grid's right link before the one below), and
 * MaxLinksPerScan keeps the first ones: the links dropped are those of the last rows of the capture (the bottom of the
 * view, FLidarLinkStats::FirstDroppedTexel).
 *
 * Lines emitter (third emitter of the same instance: ghost cap, ClearScans and eviction reach it as the others). Spawn:
 * one burst (loop count 1) of User.LinkSpawnCount = min(MaxLinksPerScan, ceil(LinkNeighbours * W * H / 2)) particles
 * (Grid: min(MaxLinksPerScan, 2 * W * H))
 * with the points; particle i stores Particles.LidarLinkIndex = i. Update: while User.LinkCount is -1 (the search runs)
 * every particle has size 0; once the links arrive, particles with LidarLinkIndex >= LinkCount die. Each reads A, B, NA, NB
 * (LinkStarts, LinkEnds, LinkStartNormals with the channel in a, LinkEndNormals) at its index:
 *   LineA = A + NA.rgb * (SurfaceOffset + LiftA), LineB = B + NB.rgb * (SurfaceOffset + LiftB), with
 *   Lift = min(LineLiftMaxCm, LineLiftTexels * 2 * TanHalfFov.x / CaptureWidth * max(dot(P - CaptureOrigin, CaptureForward), 0))
 *   for the end's surface position P (User.LineLiftTexels, User.LineLiftMaxCm; at 0 the ends are where the points are drawn),
 *   Position = (LineA + LineB) / 2, SpriteAlignment = normalize(LineB - LineA),
 *   SpriteSize = (LinePixelWidth * ViewPixelScale * max(dot(Position - ViewOrigin, ViewForward), 1), |LineB - LineA|),
 *   Color.rgb = BaseColor(channel) * LineIntensity * clamp(LineTerm * AngleTerm, DensityBoostMin, DensityBoostMax), with
 *     LineTerm = min(1, Spacing / LinePixelWidth), Spacing and AngleTerm as for the points, taken at the midpoint M of A and
 *     B (SampleDepth = Depth = max(dot(M - CaptureOrigin, CaptureForward), 1), zs = max(dot(M - ViewOrigin, ViewForward), 1))
 *     with the normal normalize(NA + NB) (AngleTerm 1 if that is short): a line keeps its level until the lines of its
 *     scan crowd closer than its own width,
 *   Color.a = PointColor.a * lerp(1, AlphaFloor, Age / FadeDuration) (the points' alpha: fade and ClearScans fade-out),
 *   DynamicMaterialParameter.x = User.LinkGrowth.
 * The sprite renderer uses CustomAlignment and FaceCamera: the quad contains the segment and turns about it toward the
 * camera, so along the line its depth is the segment's. M_LidarLine is unlit, additive, two-sided and depth tested, with no
 * second renderer: lines never show through geometry, whatever OccludedIntensity. Its emissive is Color.rgb * Color.a
 * where UV.y <= g / 2 or UV.y >= 1 - g / 2, g = DynamicMaterialParameter.x (all of it at g >= 0.999): a line grows from
 * both of its points toward its middle. User.LinkGrowth = (world time since the scan) / LinkSeconds, clamped to [0, 1]: the
 * pulse's clock, so it stands still behind the pause menu, and older scans stay at 1. With the reveal on (below) a line is
 * not drawn before both of its points are, and grows from then: g = saturate((Age - Tline) / LinkSecondsOfScan) in place of
 * User.LinkGrowth.
 *
 * Reveal (RevealSpeed > 0 and RevealMaxSeconds > 0; off by default). Display only, in the update of each emitter, on the
 * clock the scan's display already has: Particles.Age, the age of the particle since the scan's burst spawned it (the clock
 * of the age fade; world time, so it stands still while the game is paused). Three per-scan user parameters, set in Scan()
 * with the capture's values and never pushed per frame: User.RevealSpeed (cm/s) and User.RevealMaxSeconds, both 0 when the
 * reveal is off, and User.LinkSecondsOfScan (LinkSeconds at the scan, read only while the reveal is on). With
 *   On = User.RevealSpeed > 0 && User.RevealMaxSeconds > 0,
 *   T(d) = min(d / max(User.RevealSpeed, 0.001), User.RevealMaxSeconds),
 * a particle is drawn with SpriteSize 0 (no pixel, in both renderers) while On && Particles.Age < Tp, where
 *   Tp = T(length(Particles.LidarSurfacePosition - User.CaptureOrigin))     (Points: the captured sample; Injected: P,
 *                                                                            the point's own place, before its tremor),
 *   Tline = T(max(length(LidarLinkA - CaptureOrigin), length(LidarLinkB - CaptureOrigin)))     (Lines: both ends);
 * the factor is exactly 1 otherwise, so with the reveal off (or once a particle's time has come) its size, and every pixel,
 * are those of a system without it. Lines: DynamicMaterialParameter.x = On ? (User.LinkSecondsOfScan > 0 ? saturate((Age -
 * Tline) / LinkSecondsOfScan) : 1) : User.LinkGrowth. Nothing else reads the reveal: the spawn (capture, thinning, kills,
 * channels, the sample export), the memory test, the age fade and the transient fades (Particles.Age, ScanRealAge,
 * SupersededAge), the counts and the links are unchanged. ULidarScanComponent::GetRevealSeconds is T on the CPU and
 * GetScanPointAge the clock (the slot's system age since ActivateScanPoints re-ran its burst), for tests.
 *
 * Scan memory (MemoryRatio > 0). When a scan's points are activated (ActivateScanPoints, the frame they appear in), every
 * other alive scan that is older and not fading out gets the new scan's capture: User.MemoryDepthTextureDI (texture interface
 * bound to the new slot's depth target, R = planar depth), User.MemoryOrigin (position), User.MemoryForward, MemoryRight,
 * MemoryUp (vectors), User.MemoryTanHalfFov, User.MemoryCaptureWidth, User.MemoryCaptureHeight, User.MemoryMaxRange,
 * User.MemoryMinSampleDepth, User.MemoryNearThinningDistance (the new scan's values), User.MemoryTolerance, User.MemoryRatio
 * and User.MemoryTest = true. The newest scan, and every slot while the memory is off, has User.MemoryRatio = 0 and
 * User.MemoryTest = false (their defaults); with the memory off from the start the component sets none of these on any slot,
 * so the points, lines and counts are those of a component without it. The test runs in the update of the Points emitter (on
 * each point, S = LidarSurfacePosition, N = LidarNormal) and of the Lines emitter (on each end, S = LinkA or LinkB, N =
 * LinkNA.rgb or LinkNB.rgb: the same values the point was spawned with, read back), every frame, against the newest scan's
 * capture; once removed a particle is dead, so each older scan keeps only what no newer scan captured densely enough. The
 * Injected emitter is not tested. With O, F, T, W the instance's own capture (CaptureOrigin, CaptureForward, TanHalfFov.x,
 * CaptureWidth), b = SurfaceBias, J = SampleJitter, NTD = NearThinningDistance, and C the newer capture (O', F', R', U', T',
 * W', H', MaxRange', MinSampleDepth', NTD' from the Memory* parameters, Z'(x, y) its depth texel), a point is removed when
 *   MemoryRatio > 0 and |N|^2 >= 0.25,
 *   d0 = max(dot(S - O, F), 0.001), Raw = d0 + b, S' = O + (S - O) * Raw / d0  (the sample before its bias),
 *   V = S' - O', d = dot(V, F'), u = dot(V, R') / (d T'.x), v = dot(V, U') / (d T'.y)  (d floored at 0.001):
 *   max(MinSampleDepth', 1) < d < MaxRange' and |u| <= 1 and |v| <= 1                      (coverage, nearest depth),
 *   texel (x, y) = clamp(floor(((u + 1) / 2 W', (1 - v) / 2 H')), 0, (W' - 1, H' - 1)), Zc = Z'(x, y), 1 < Zc < MaxRange',
 *   Pc = O' + Ray'(x, y) Zc with Ray'(x, y) = F' + (2 (x + 0.5) / W' - 1) T'.x R' + (1 - 2 (y + 0.5) / H') T'.y U',
 *   N' = the captured surface's normal at (x, y): per axis, of the neighbour texels (x +- 1, or y +- 1) that are inside the
 *        target and have 1 < Z' < MaxRange', the one whose one-sided tangent (T+ = P(+1) - Pc, T- = Pc - P(-1)) lies flattest
 *        on the point's own surface, |dot(T, n)| / |T| the smaller (+1 on a tie; at a corner, the neighbour on the point's
 *        side of it), gives that axis's tangent; if an axis has none, or the chosen |Z' - Zc| > 0.25 max(Zc, 1), or
 *        |cross|^2 <= 1e-8, N' = normalize(O' - Pc), else N' = normalize(cross(TX, TY)) turned toward O' (texel y + 1 is
 *        down: its ray is Ray' - 2 T'.y / H' U'),
 *   dot(n, N') >= 0.5 with n = normalize(N)                                     (the same surface faces the same way),
 *   Dist <= MemoryTolerance + sqrt(2) J w sqrt(max(0, 1 - dot(n, F)^2)), w = Raw 2 T / W   (on that surface: the tolerance
 *        plus the sample's own error, its jittered ray across up to J texels at its texel's depth), with Dist the smallest of
 *        |dot(S' - Pc, N')| and |dot(S' - Pk, n)| for Pk = O' + Ray'(k) Z'(k), k the centre texel and its four neighbours
 *        inside the target with 1 < Z'(k) < MaxRange' (within a texel the captured sample may lie on the next face of the
 *        same surface, a step or an edge, while the point lies on the other),
 *   s' <= MemoryRatio s, the spacings on the surface in world units at the point:
 *        s  = w Thin / max(|dot(n, normalize(S' - O))|, 0.02),  Thin  = NTD > 0 ? max(1, NTD / max(Raw, 1)) : 1,
 *        s' = d 2 T'.x / W' Thin' / max(|dot(n, normalize(V))|, 0.02), Thin' = NTD' > 0 ? max(1, NTD' / max(d, 1)) : 1.
 * A removed point gets DataInstance.Alive = false. A line particle dies when User.LinkCount >= 0 and either of its ends passes
 * the same test, so a line goes with either of its points (its ends are the points' own values, in either link mode); a
 * line of a scan whose links have not arrived yet (LinkCount -1) is never tested. The depth reads are five SampleTexture
 * modules per point or line end (nearest filter, texel centres) that write the depth into Particles.Color before the colour
 * module rewrites it, copied into Transient values. ULidarScanComponent::MemoryRemovesPoint is the same rule on the CPU, for
 * tests.
 *
 * Slots and the ghost cap: one instance holds exactly one scan. At most MaxAliveScans instances exist; when a scan
 * needs a slot and none is idle, the oldest scan's slot is reused and that scan is evicted: the component completes
 * the instance (DeactivateImmediate, which kills every particle of both emitters) and re-activates it for the new
 * scan in the same frame, so the evicted scan is gone by the frame the new one spawns. The system must not rely on a
 * reset (Activate(true)) to clear particles: a Niagara reset restarts the emitters but keeps live particles. Every
 * per-scan value (Capture*, TanHalfFov, ScanRealAge, the Injected arrays) therefore always describes the only scan
 * in the instance. Neither emitter needs anything for this: removal is the same rule for both.
 * All MaxAliveScans slots are created at BeginPlay and each is activated once with PointCount = InjectedPointCount = 0
 * for a short warm-up, then released: the instance and its texture binding exist before the first scan uses the slot.
 * The system must therefore spawn nothing when both counts are 0.
 *
 * Injected points (not produced by the depth capture) are never in a channel: their colour is their source's.
 * Sources are gathered by priority, higher first, ties in registration order; once MaxInjectedPointsPerScan points
 * are taken the rest are dropped (counted in FLidarInjectionStats::OverCap, one warning per scan that drops any).
 *
 * Injected points (not produced by the depth capture) write LidarSurfacePosition and Position, and LidarNormal = 0:
 * they get the toward-viewer offset capped by ViewOffsetMaxCm and an angle term of 1. MinSampleDepth and the near
 * thinning are capture-sampling rules and do not apply to them.
 *
 * Injected emitter (second emitter of the same system, so it shares the instance: ghost cap, ClearScans, eviction).
 * Spawn (once per activation): burst of InjectedPointCount particles; particle i reads InjectedPositions[i] (P),
 * InjectedColors[i], InjectedParams[i] = (FadeWeight, OcclusionTolerance), InjectedTransient[i] = (Hold, Vanish),
 * InjectedBehindWeight[i] (stored as Particles.LidarBehindWeight; Particles.DynamicMaterialParameter = (it, 1, 1, 1),
 * see Occlusion display above) and InjectedMotion[i] = M = (TremorRadius w, TremorRate, PulseShare w, PulseRate) (a colour
 * array, stored as Particles.LidarInjectedMotion), w the point's FLidarInjectedPoint::MotionWeight, each half 0 when its
 * rate is 0; Particles.LidarMotionSeed = s = float(i), the point's own phase.
 * With d = dot(P - CaptureOrigin,
 * CaptureForward), u' = dot(P - CaptureOrigin, CaptureRight) / (d * TanHalfFov.x), v' = dot(P - CaptureOrigin,
 * CaptureUp) / (d * TanHalfFov.y), the point reads the depth texel at UV = ((u' + 1) / 2, (1 - v') / 2) (same
 * texel-to-ray convention as the captured emitter, nearest texel) and is killed if OcclusionTolerance >= 0,
 * 1 < Depth < MaxRange and Depth < d - OcclusionTolerance: the capture saw a surface in front of it. Points with
 * OcclusionTolerance < 0 skip the test. (Points outside the coverage of an occluding source are already removed on the
 * CPU, so u', v' are in [-1, 1] whenever the test runs.) The particle stores LidarSurfacePosition = Position = P,
 * LidarNormal = 0 and a raw depth of d + SurfaceBias, so SampleDepth = d and the update's depth term is 1 from the
 * scan's own pose, as for captured points.
 * Update: as above, except
 *   rgb   = InjectedColors[i].rgb * InjectedIntensity * DepthTerm, with Thin = 1 (the near thinning is a capture-sampling
 *           rule): the spacing of a capture sample at the point's depth, whatever the source's own point density, and an
 *           AngleTerm of 1 (no normal),
 *   alpha = InjectedColors[i].a * FadeOutAlpha * lerp(1, lerp(1, AlphaFloor, Age / FadeDuration), FadeWeight)
 *           * TransientAlpha,
 *   TransientAlpha = saturate(1 - (ScanRealAge - Hold) / max(Vanish, 0.001))  if Hold >= 0     (Transient),
 *   TransientAlpha = saturate(1 - SupersededAge / max(Vanish, 0.001))         if Hold < -1.5   (UntilNextScan),
 *   TransientAlpha = 1                                                        otherwise (Hold = -1),
 * and a particle with Hold < -1.5 is killed (DataInstance.Alive = false) once SupersededAge >= max(Vanish, 0.001).
 * Motion (display only, the injected points' tremor and pulse; FLidarSourceSettings, all 0 by default), with
 * t = User.InjectedMotionSeconds (world time since the scan, it stands still while the game is paused; pushed every frame
 * only to a slot whose scan has moving points, FLidarScanSlot::bInjectedMotion: a scan that asks for no motion pushes nothing
 * more per frame; User.InjectedMotion is uploaded once, with the scan's points, for every scan, so a reused slot never keeps
 * the motion of its previous scan):
 *   Position += M.r / sqrt(3) * sin(2 pi (M.g t (1, 1.1312, 0.8731) + frac(s (0.7548777, 0.5698403, 0.4124546)))),
 *               added in the same update module that sets Position, before the sprite size and both renderers, so both
 *               point renderers draw the same moved place: never farther than M.r from the point's own place, smooth,
 *               each axis on its own phase, mean place the point's own,
 *   rgb   *= 1 + M.b * sin(2 pi (M.a t + frac(0.618034 s)))      (mean: the point's own level; alpha unchanged).
 * With M = 0 both terms are exactly 0 and 1: the pixels and counts of a system without them. Nothing the spawn decides
 * reads them (the occlusion kill tests LidarSurfacePosition, the point's own place), and captured points have none.
 * FadeWeight 0 skips the age fade but not the ClearScans fade-out. ELidarFadeMode maps to
 * ScanFade = (FadeWeight 1, Hold -1), None = (0, -1), Transient = (0, HoldSeconds) with Vanish = VanishSeconds,
 * UntilNextScan = (0, -2) with Vanish = VanishSeconds.
 * ScanRealAge is the real time since the scan, pushed live, so a transient point is timed from its own scan only.
 * SupersededAge is the real time since a later scan of the same component started, pushed live; it is -1 while the
 * instance holds the newest scan (TransientAlpha 1, never killed). Captured points read neither value.
 * InjectedIntensity is PointIntensity and FadeOutAlpha the ClearScans multiplier, both pushed live.
 */
namespace LidarScanParams
{
	static const FName DepthTexture(TEXT("User.DepthTextureDI"));
	static const FName PointCount(TEXT("User.PointCount"));
	static const FName CaptureWidth(TEXT("User.CaptureWidth"));
	static const FName CaptureHeight(TEXT("User.CaptureHeight"));
	static const FName CaptureOrigin(TEXT("User.CaptureOrigin"));
	static const FName CaptureForward(TEXT("User.CaptureForward"));
	static const FName CaptureRight(TEXT("User.CaptureRight"));
	static const FName CaptureUp(TEXT("User.CaptureUp"));
	static const FName TanHalfFov(TEXT("User.TanHalfFov"));
	static const FName MaxRange(TEXT("User.MaxRange"));
	static const FName SurfaceBias(TEXT("User.SurfaceBias"));
	static const FName PointPixelSize(TEXT("User.PointPixelSize"));
	static const FName ViewPixelScale(TEXT("User.ViewPixelScale"));
	static const FName SurfaceOffset(TEXT("User.SurfaceOffset"));
	static const FName ViewOffsetMaxCm(TEXT("User.ViewOffsetMaxCm"));
	static const FName NearThinningDistance(TEXT("User.NearThinningDistance"));
	static const FName MinSampleDepth(TEXT("User.MinSampleDepth"));
	static const FName PointColor(TEXT("User.PointColor"));
	static const FName FadeDuration(TEXT("User.FadeDuration"));
	static const FName AlphaFloor(TEXT("User.AlphaFloor"));
	static const FName SampleJitter(TEXT("User.SampleJitter"));
	static const FName JitterSeed(TEXT("User.JitterSeed"));
	static const FName DensityCompensation(TEXT("User.DensityCompensation"));
	static const FName AngleCompensation(TEXT("User.AngleCompensation"));
	static const FName DensityBoostMin(TEXT("User.DensityBoostMin"));
	static const FName DensityBoostMax(TEXT("User.DensityBoostMax"));

	static const FName InjectedPointCount(TEXT("User.InjectedPointCount"));
	static const FName InjectedPositions(TEXT("User.InjectedPositions"));
	static const FName InjectedColors(TEXT("User.InjectedColors"));
	static const FName InjectedParams(TEXT("User.InjectedParams"));
	static const FName InjectedTransient(TEXT("User.InjectedTransient"));
	static const FName ScanRealAge(TEXT("User.ScanRealAge"));
	static const FName SupersededAge(TEXT("User.SupersededAge"));
	static const FName InjectedIntensity(TEXT("User.InjectedIntensity"));
	static const FName FadeOutAlpha(TEXT("User.FadeOutAlpha"));
	static const FName InjectedBehindWeight(TEXT("User.InjectedBehindWeight"));
	static const FName InjectedMotion(TEXT("User.InjectedMotion"));
	static const FName InjectedMotionSeconds(TEXT("User.InjectedMotionSeconds"));
	static const FName RevealSpeed(TEXT("User.RevealSpeed"));
	static const FName RevealMaxSeconds(TEXT("User.RevealMaxSeconds"));
	static const FName LinkSecondsOfScan(TEXT("User.LinkSecondsOfScan"));
	static const FName PointMaterial(TEXT("User.PointMaterial"));
	static const FName OcclusionDisplay(TEXT("User.OcclusionDisplay"));

	static const FName LinkSpawnCount(TEXT("User.LinkSpawnCount"));
	static const FName LinkCount(TEXT("User.LinkCount"));
	static const FName LinkStarts(TEXT("User.LinkStarts"));
	static const FName LinkEnds(TEXT("User.LinkEnds"));
	static const FName LinkStartNormals(TEXT("User.LinkStartNormals"));
	static const FName LinkEndNormals(TEXT("User.LinkEndNormals"));
	static const FName LinkGrowth(TEXT("User.LinkGrowth"));
	static const FName LinePixelWidth(TEXT("User.LinePixelWidth"));
	static const FName LineIntensity(TEXT("User.LineIntensity"));
	static const FName LineLiftTexels(TEXT("User.LineLiftTexels"));
	static const FName LineLiftMaxCm(TEXT("User.LineLiftMaxCm"));
	static const FName ExportSamples(TEXT("User.ExportSamples"));
	static const FName SampleTarget(TEXT("User.SampleTarget"));

	/** Scan memory: the newer capture an older scan's points and lines are tested against (see the contract above). */
	static const FName MemoryTest(TEXT("User.MemoryTest"));
	static const FName MemoryRatio(TEXT("User.MemoryRatio"));
	static const FName MemoryTolerance(TEXT("User.MemoryTolerance"));
	static const FName MemoryDepthTexture(TEXT("User.MemoryDepthTextureDI"));
	static const FName MemoryOrigin(TEXT("User.MemoryOrigin"));
	static const FName MemoryForward(TEXT("User.MemoryForward"));
	static const FName MemoryRight(TEXT("User.MemoryRight"));
	static const FName MemoryUp(TEXT("User.MemoryUp"));
	static const FName MemoryTanHalfFov(TEXT("User.MemoryTanHalfFov"));
	static const FName MemoryCaptureWidth(TEXT("User.MemoryCaptureWidth"));
	static const FName MemoryCaptureHeight(TEXT("User.MemoryCaptureHeight"));
	static const FName MemoryMaxRange(TEXT("User.MemoryMaxRange"));
	static const FName MemoryMinSampleDepth(TEXT("User.MemoryMinSampleDepth"));
	static const FName MemoryNearThinningDistance(TEXT("User.MemoryNearThinningDistance"));

	/** Scalar parameter of OccludedPointMaterial that carries the pulse factor. */
	static const FName OccludedFactorParameter(TEXT("OccludedFactor"));

	/** Colour of channels 1 to 4 (ULidarScanComponent::NumChannels). */
	static const FName ChannelColors[] = {
		FName(TEXT("User.ChannelColor1")), FName(TEXT("User.ChannelColor2")),
		FName(TEXT("User.ChannelColor3")), FName(TEXT("User.ChannelColor4")) };
	static_assert(UE_ARRAY_COUNT(ChannelColors) == ULidarScanComponent::NumChannels, "One user parameter per channel.");

	/** Emitter names in the point system, used only by GetScanSlotStats. */
	static const FName CapturedEmitterName(TEXT("Points"));
	static const FName InjectedEmitterName(TEXT("Injected"));
	static const FName LinesEmitterName(TEXT("Lines"));
}

/** One scan's neighbour search: the GPU readback of the samples its spawn wrote, then the search on a worker thread. */
struct FLidarLinkJob
{
	enum EState : int32 { WaitingSpawn, Copying, Copied, Searching, Done, Failed };

	int32 ScanIndex = INDEX_NONE;
	double StartRealTime = 0.0;
	double CopiedRealTime = -1.0;
	double DoneRealTime = -1.0;
	FLidarScanContext Context;
	FTextureRenderTargetResource* TargetResource = nullptr;
	/** Frame from which the sample copy may be queued (0 until the scan's spawn has been issued). */
	uint64 CopyAfterFrame = 0;
	FLidarLinkSearchInput Input;
	FLidarLinkSearchOutput Output;
	TUniquePtr<FRHIGPUTextureReadback> Readback;
	std::atomic<int32> State{ WaitingSpawn };
	std::atomic<bool> bPollInFlight{ false };
};

namespace LidarScanReveal
{
	/** Mirrors of the UPROPERTY clamps of RevealSpeed (cm/s) and RevealMaxSeconds: Blueprint and C++ writes bypass them. */
	static constexpr float MaxSpeed = 1000000.f;
	static constexpr float MaxSeconds = 10.f;
}

namespace LidarScanLinkTiming
{
	/** A readback not ready after this long is given up (its scan gets no lines). */
	static constexpr double ReadbackTimeoutSeconds = 3.0;

	/** How long the read-back live samples may wait for the GPU's particle count to match before the scan is rejected. */
	static constexpr double CountMatchSeconds = 0.5;

	/** Growth of a scan's lines Age seconds after it started. */
	static float Growth(double Age, float LinkSeconds)
	{
		const double Link = FMath::Clamp(LinkSeconds, 0.f, 10.f);
		return Link <= 0.0 ? 1.f : static_cast<float>(FMath::Clamp(Age / Link, 0.0, 1.0));
	}
}

bool FLidarScanContext::IsInCoverage(const FVector& WorldPosition, double& OutDepth) const
{
	const FVector Offset = WorldPosition - CaptureOrigin;
	OutDepth = FVector::DotProduct(Offset, CaptureForward);
	if (OutDepth <= 0.0 || OutDepth >= MaxRange)
	{
		return false;
	}
	return FMath::Abs(FVector::DotProduct(Offset, CaptureRight)) <= OutDepth * TanHalfFOV.X
		&& FMath::Abs(FVector::DotProduct(Offset, CaptureUp)) <= OutDepth * TanHalfFOV.Y;
}

ULidarScanComponent::ULidarScanComponent()
{
	// Ticks only while scans are alive: keeps the view pixel scale current and runs ClearScans fade-outs.
	// Post update work: the player camera has been updated for this frame.
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PointSystem = TSoftObjectPtr<UNiagaraSystem>(FSoftObjectPath(TEXT("/LidarScan/NS_LidarPoints.NS_LidarPoints")));
	ChannelCaptureMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/LidarScan/M_LidarDepthStencil.M_LidarDepthStencil")));
	OccludedPointMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/LidarScan/M_LidarPointOccluded.M_LidarPointOccluded")));
	Channels.SetNum(NumChannels);
}

namespace LidarScanCapture
{
	/** Show flags of the depth-only capture: drop everything that cannot change the depth buffer, never our own points. */
	static void SetDepthOnlyFlags(FEngineShowFlags& Flags)
	{
		Flags.SetParticles(false);
		Flags.SetTranslucency(false);
		Flags.SetDecals(false);
		Flags.SetFog(false);
		Flags.SetVolumetricFog(false);
		Flags.SetAtmosphere(false);
		Flags.SetDynamicShadows(false);
		Flags.SetAmbientOcclusion(false);
		Flags.SetScreenSpaceReflections(false);
		Flags.SetPostProcessing(false);
		Flags.SetBloom(false);
		Flags.SetMotionBlur(false);
		Flags.SetEyeAdaptation(false);
		Flags.SetAntiAliasing(false);
		Flags.SetTemporalAA(false);
	}

	/**
	 * Show flags of the channel capture: the depth-only flags, unlit, and post-processing on only so that the channel
	 * material (which replaces the tonemapper) runs; every other post-process pass that can be turned off is off.
	 */
	static void SetChannelFlags(FEngineShowFlags& Flags)
	{
		SetDepthOnlyFlags(Flags);
		Flags.SetLighting(false);
		Flags.SetPostProcessing(true);
		Flags.SetDepthOfField(false);
		Flags.SetLocalExposure(false);
		Flags.SetVignette(false);
		Flags.SetToneCurve(false);
	}

	/** r.CustomDepth = 3: custom depth with stencil writes. */
	static bool IsCustomStencilEnabled()
	{
		static const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.CustomDepth"));
		return CVar && CVar->GetInt() == 3;
	}
}

void ULidarScanComponent::BeginPlay()
{
	Super::BeginPlay();
	if (EnsureInitialized())
	{
		PrepareSlots();
	}
}

namespace LidarScanWarmUp
{
	/** Real seconds a new slot stays activated with nothing to spawn before it is released. */
	static constexpr double Seconds = 0.25;
}

void ULidarScanComponent::PrepareSlots()
{
	// A point system instance created in the frame of its scan binds the depth texture too late for its one-shot spawn
	// burst when frames are short (seen in packaged builds at several hundred frames per second): the burst samples an
	// unbound texture and every captured point dies, while injected points (which do not need the texture to spawn)
	// still show. Activating each slot once with nothing to spawn creates its instance and binds its texture ahead of
	// time; later activations reuse that instance, which is already bound.
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetRealTimeSeconds() : 0.0;
	bool bWarming = false;
	while (Slots.Num() < FMath::Clamp(MaxAliveScans, 1, MaxAliveScansLimit))
	{
		const int32 Index = CreateSlot();
		if (!Slots.IsValidIndex(Index))
		{
			break;
		}
		FLidarScanSlot& Slot = Slots[Index];
		Slot.Points->SetVariableInt(LidarScanParams::PointCount, 0);
		Slot.Points->SetVariableInt(LidarScanParams::InjectedPointCount, 0);
		Slot.Points->SetVariableInt(LidarScanParams::LinkSpawnCount, 0);
		Slot.Points->SetVariableInt(LidarScanParams::LinkCount, 0);
		Slot.Points->Activate(true);
		Slot.WarmUntilRealTime = Now + LidarScanWarmUp::Seconds;
		bWarming = true;
	}
	if (bWarming)
	{
		SetComponentTickEnabled(true);
	}
}

int32 ULidarScanComponent::CreateSlot()
{
	AActor* Owner = GetOwner();
	if (!Owner || !LoadedPointSystem)
	{
		return INDEX_NONE;
	}

	UNiagaraComponent* Points = NewObject<UNiagaraComponent>(Owner, NAME_None, RF_Transient);
	Points->SetAutoActivate(false);
	Points->SetAutoDestroy(false);
	Points->SetAsset(LoadedPointSystem);
	Points->RegisterComponent();
	// The point system's sample target interface needs a bound target even when lines are off: a shared 1 x 1 one.
	Points->SetVariableTextureRenderTarget(LidarScanParams::SampleTarget, GetPlaceholderSampleTarget());
	Points->SetVariableBool(LidarScanParams::ExportSamples, false);

	const int32 Index = Slots.AddDefaulted();
	Slots[Index].Points = Points;
	bool bCreated = false;
	EnsureDepthTarget(Slots[Index], ResolveChannels(), bCreated);
	return Index;
}

void ULidarScanComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	for (FLidarScanSlot& Slot : Slots)
	{
		DestroySlot(Slot);
	}
	Slots.Reset();
	// Render commands and worker tasks hold their own references; whatever finishes later is dropped with them.
	LinkJobs.Reset();
	SetComponentTickEnabled(false);

	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearAllTimersForObject(this);
	}

	if (DepthCapture)
	{
		DepthCapture->DestroyComponent();
		DepthCapture = nullptr;
	}

	Super::EndPlay(EndPlayReason);
}

#if WITH_EDITOR
void ULidarScanComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// Lets the Details panel tune alive scans during PIE without recompiling.
	if (const UWorld* World = GetWorld(); World && World->IsGameWorld())
	{
		ApplyLiveSettings();
	}
}
#endif

bool ULidarScanComponent::EnsureInitialized()
{
	if (!LoadedPointSystem)
	{
		LoadedPointSystem = PointSystem.LoadSynchronous();
		if (!LoadedPointSystem)
		{
			if (!bReportedMissingPointSystem)
			{
				bReportedMissingPointSystem = true;
				UE_LOG(LogLidarScan, Error, TEXT("%s: PointSystem '%s' could not be loaded, scans disabled."),
					*GetPathName(), *PointSystem.ToString());
			}
			return false;
		}
	}

	if (!DepthCapture)
	{
		AActor* Owner = GetOwner();
		if (!Owner)
		{
			return false;
		}

		DepthCapture = NewObject<USceneCaptureComponent2D>(Owner, NAME_None, RF_Transient);
		DepthCapture->CaptureSource = ESceneCaptureSource::SCS_SceneDepth;
		DepthCapture->bCaptureEveryFrame = false;
		DepthCapture->bCaptureOnMovement = false;
		DepthCapture->bAlwaysPersistRenderingState = false;

		// Depth only: drop everything that cannot change the depth buffer, and never capture our own points.
		LidarScanCapture::SetDepthOnlyFlags(DepthCapture->ShowFlags);
		bCaptureHasChannels = false;

		if (bHideOwnerInCapture)
		{
			DepthCapture->HiddenActors.Add(Owner);
		}

		DepthCapture->SetupAttachment(this);
		DepthCapture->RegisterComponent();
	}

	return true;
}

bool ULidarScanComponent::AreChannelsActive() const
{
	return bUseChannels && LidarScanCapture::IsCustomStencilEnabled() && (LoadedChannelMaterial || ChannelCaptureMaterial.Get());
}

bool ULidarScanComponent::ResolveChannels()
{
	if (!bUseChannels)
	{
		return false;
	}
	if (!LoadedChannelMaterial)
	{
		LoadedChannelMaterial = ChannelCaptureMaterial.LoadSynchronous();
		if (LoadedChannelMaterial)
		{
			// Shaders may be missing right after load (the editor compiles on demand; cooked builds ship them): compile
			// them now, once, rather than draw the capture with a fallback material.
			LoadedChannelMaterial->EnsureIsComplete();
		}
	}
	const bool bStencil = LidarScanCapture::IsCustomStencilEnabled();
	if (!bStencil || !LoadedChannelMaterial)
	{
		if (!bReportedChannelsUnavailable)
		{
			bReportedChannelsUnavailable = true;
			UE_LOG(LogLidarScan, Warning, TEXT("%s: channels are on but %s; scanning without channels."), *GetPathName(),
				!bStencil ? TEXT("the project has no custom depth with stencil (set r.CustomDepth=3)")
				: *FString::Printf(TEXT("ChannelCaptureMaterial '%s' could not be loaded"), *ChannelCaptureMaterial.ToString()));
		}
		return false;
	}
	// With missing shaders the engine would draw the capture with a fallback material and the scan would have no depth
	// at all: scan without channels until they exist.
	if (!LoadedChannelMaterial->IsComplete())
	{
		UE_LOG(LogLidarScan, Log, TEXT("%s: the channel material's shaders are not ready yet; this scan has no channels."), *GetName());
		return false;
	}
	return true;
}

void ULidarScanComponent::ConfigureCapture(bool bChannels)
{
	if (!DepthCapture || bChannels == bCaptureHasChannels)
	{
		return;
	}
	bCaptureHasChannels = bChannels;
	FPostProcessSettings& Settings = DepthCapture->PostProcessSettings;
	Settings.WeightedBlendables.Array.Reset();
	if (bChannels)
	{
		DepthCapture->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
		LidarScanCapture::SetChannelFlags(DepthCapture->ShowFlags);
		Settings.WeightedBlendables.Array.Add(FWeightedBlendable(1.f, LoadedChannelMaterial));
		DepthCapture->PostProcessBlendWeight = 1.f;
		// The engine applies a post-process material only to a view with a view state; every channel scan is a camera
		// cut (see Scan), so the state never carries occlusion or history from one scan pose to the next.
		DepthCapture->bAlwaysPersistRenderingState = true;
	}
	else
	{
		// Exactly the capture a component without channels makes (its view state is released at the next capture).
		DepthCapture->bAlwaysPersistRenderingState = false;
		DepthCapture->CaptureSource = ESceneCaptureSource::SCS_SceneDepth;
		DepthCapture->ShowFlags = GetDefault<USceneCaptureComponent2D>()->ShowFlags;
		LidarScanCapture::SetDepthOnlyFlags(DepthCapture->ShowFlags);
	}
}

void ULidarScanComponent::SetChannel(int32 Channel, FLinearColor Color, float IntensityMultiplier)
{
	if (Channel < 1 || Channel > NumChannels)
	{
		return;
	}
	if (Channels.Num() != NumChannels)
	{
		Channels.SetNum(NumChannels);
	}
	Channels[Channel - 1].Color = Color;
	Channels[Channel - 1].IntensityMultiplier = FMath::Clamp(IntensityMultiplier, 0.f, 16.f);
	for (const FLidarScanSlot& Slot : Slots)
	{
		if (Slot.IsActive())
		{
			PushLiveParameters(Slot);
		}
	}
}

FLidarChannel ULidarScanComponent::GetChannel(int32 Channel) const
{
	return Channel >= 1 && Channel <= NumChannels && Channels.IsValidIndex(Channel - 1) ? Channels[Channel - 1] : FLidarChannel();
}

void ULidarScanComponent::Scan()
{
	if (!EnsureInitialized())
	{
		return;
	}

	TrimSlots();
	// Normally a no-op: the slots were prepared at BeginPlay. Tops the pool up after MaxAliveScans was raised.
	PrepareSlots();

	const int32 SlotIndex = AcquireSlot();
	if (!Slots.IsValidIndex(SlotIndex))
	{
		return;
	}

	FLidarScanSlot& Slot = Slots[SlotIndex];
	// A warming slot is already activated with nothing to spawn: the activation below re-runs it for this scan.
	Slot.WarmUntilRealTime = -1.0;
	if (Slot.IsActive())
	{
		// Reusing the slot of a live scan: that scan is evicted. Re-activating with a reset alone would keep its
		// particles (a Niagara system reset restarts the emitters but keeps live particles), so the slot would keep
		// every scan it ever held. Completing the instance kills the particles of both emitters now; the new scan's
		// spawn below re-activates it.
		ReleaseSlot(Slot);
	}

	const bool bChannels = ResolveChannels();
	ConfigureCapture(bChannels);
	bool bNewTarget = false;
	UTextureRenderTarget2D* Target = EnsureDepthTarget(Slot, bChannels, bNewTarget);
	UNiagaraComponent* Points = Slot.Points;
	if (!Target || !Points)
	{
		return;
	}

	const float Range = FMath::Clamp(MaxRange, 100.f, 30000.f);
	const float HorizontalFOV = ResolveHorizontalFOV();
	DepthCapture->FOVAngle = HorizontalFOV;
	DepthCapture->MaxViewDistanceOverride = Range;
	DepthCapture->TextureTarget = Target;
	if (bCaptureHasChannels)
	{
		DepthCapture->bCameraCutThisFrame = true;
	}
	DepthCapture->CaptureScene();

	// Basis of the view that was just rendered: X forward, Y screen right, Z screen up.
	const FTransform CaptureTransform = DepthCapture->GetComponentTransform();
	const FVector Origin = CaptureTransform.GetLocation();
	const double TanX = FMath::Tan(FMath::DegreesToRadians(HorizontalFOV * 0.5));
	const double TanY = TanX * static_cast<double>(Target->SizeY) / static_cast<double>(Target->SizeX);

	// Points are simulated in world space; the component only anchors the fixed bounds.
	Points->SetWorldLocationAndRotation(Origin, FRotator::ZeroRotator);
	Points->SetSystemFixedBounds(FBox(FVector(-Range), FVector(Range)));

	Points->SetVariableInt(LidarScanParams::PointCount, Target->SizeX * Target->SizeY);
	Points->SetVariableInt(LidarScanParams::CaptureWidth, Target->SizeX);
	Points->SetVariableInt(LidarScanParams::CaptureHeight, Target->SizeY);
	Points->SetVariablePosition(LidarScanParams::CaptureOrigin, Origin);
	Points->SetVariableVec3(LidarScanParams::CaptureForward, CaptureTransform.GetUnitAxis(EAxis::X));
	Points->SetVariableVec3(LidarScanParams::CaptureRight, CaptureTransform.GetUnitAxis(EAxis::Y));
	Points->SetVariableVec3(LidarScanParams::CaptureUp, CaptureTransform.GetUnitAxis(EAxis::Z));
	Points->SetVariableVec2(LidarScanParams::TanHalfFov, FVector2D(TanX, TanY));
	Points->SetVariableFloat(LidarScanParams::MaxRange, Range);
	Points->SetVariableFloat(LidarScanParams::SurfaceBias, SurfaceBias);
	Points->SetVariableFloat(LidarScanParams::SampleJitter, FMath::Clamp(SampleJitter, 0.f, 1.f));
	Points->SetVariableFloat(LidarScanParams::NearThinningDistance, FMath::Clamp(NearThinningDistance, 0.f, 1000.f));
	Points->SetVariableFloat(LidarScanParams::MinSampleDepth, FMath::Clamp(MinSampleDepth, 0.f, 200.f));

	// Deterministic per scan index: the same scan never changes while alive, consecutive scans fill each other's gaps.
	const int32 ScanIndex = ScanCount++;
	Points->SetVariableInt(LidarScanParams::JitterSeed, static_cast<int32>(HashCombineFast(GetTypeHash(ScanIndex), 0x9E3779B9u) & 0x7FFFFFFF));

	UWorld* World = GetWorld();
	Slot.Context.CaptureOrigin = Origin;
	Slot.Context.CaptureForward = CaptureTransform.GetUnitAxis(EAxis::X);
	Slot.Context.CaptureRight = CaptureTransform.GetUnitAxis(EAxis::Y);
	Slot.Context.CaptureUp = CaptureTransform.GetUnitAxis(EAxis::Z);
	Slot.Context.TanHalfFOV = FVector2D(TanX, TanY);
	Slot.Context.MaxRange = Range;
	Slot.Context.ScanIndex = ScanIndex;
	Slot.Context.Timestamp = World ? static_cast<float>(World->GetTimeSeconds()) : 0.f;
	Slot.StartRealTime = World ? World->GetRealTimeSeconds() : 0.0;
	Slot.StartWorldTime = World ? World->GetTimeSeconds() : 0.0;
	Slot.SupersededRealTime = -1.0;
	Slot.PointsWorldTime = -1.0;

	// Reveal: per scan, never per frame (the update reads the particles' own age). Both 0 when off.
	const bool bReveal = IsRevealOn();
	Points->SetVariableFloat(LidarScanParams::RevealSpeed, bReveal ? FMath::Clamp(RevealSpeed, 0.f, LidarScanReveal::MaxSpeed) : 0.f);
	Points->SetVariableFloat(LidarScanParams::RevealMaxSeconds, bReveal ? FMath::Clamp(RevealMaxSeconds, 0.f, LidarScanReveal::MaxSeconds) : 0.f);
	Points->SetVariableFloat(LidarScanParams::LinkSecondsOfScan, FMath::Clamp(LinkSeconds, 0.f, 10.f));

	// The values the scan memory reads of this capture, as pushed to the slot's system above.
	Slot.MemoryCapture.Context = Slot.Context;
	Slot.MemoryCapture.Width = Target->SizeX;
	Slot.MemoryCapture.Height = Target->SizeY;
	Slot.MemoryCapture.MinSampleDepth = FMath::Clamp(MinSampleDepth, 0.f, 200.f);
	Slot.MemoryCapture.NearThinningDistance = FMath::Clamp(NearThinningDistance, 0.f, 1000.f);
	Slot.MemoryCapture.SurfaceBias = SurfaceBias;
	Slot.MemoryCapture.SampleJitter = FMath::Clamp(SampleJitter, 0.f, 1.f);

	// Lines: the emitter spawns, with the points, as many line particles as the scan can have links (Nearest: each point
	// has at most LinkNeighbours, each link two points; Grid: each point starts at most two, right and below); they stay
	// invisible until the search hands the links over (LinkCount -1), then those above LinkCount die. Off: nothing
	// spawns, nothing is read back or searched, in either mode.
	const int32 Neighbours = FMath::Clamp(LinkNeighbours, 0, 8);
	if (Neighbours > 0)
	{
		const int64 Bound = LinkMode == ELidarLinkMode::Grid ? 2 * static_cast<int64>(Target->SizeX) * Target->SizeY
			: (static_cast<int64>(Neighbours) * Target->SizeX * Target->SizeY + 1) / 2;
		Points->SetVariableInt(LidarScanParams::LinkSpawnCount, static_cast<int32>(FMath::Min<int64>(Bound, FMath::Clamp(MaxLinksPerScan, 0, 262144))));
		Points->SetVariableInt(LidarScanParams::LinkCount, -1);
		// A sample target created now is bound like a new depth target: the spawn waits one frame for it.
		bNewTarget |= StartLinkSearch(Slot);
	}
	else
	{
		Points->SetVariableInt(LidarScanParams::LinkSpawnCount, 0);
		Points->SetVariableInt(LidarScanParams::LinkCount, 0);
		Points->SetVariableBool(LidarScanParams::ExportSamples, false);
		Points->SetVariableTextureRenderTarget(LidarScanParams::SampleTarget, Slot.SampleTarget ? Slot.SampleTarget.Get() : GetPlaceholderSampleTarget());
	}
	Slot.PushedLinkGrowth = -1.f;

	// Every other scan is no longer the newest: points that last until the next scan start vanishing now.
	for (FLidarScanSlot& Other : Slots)
	{
		if (&Other != &Slot && Other.IsActive() && Other.SupersededRealTime < 0.0)
		{
			Other.SupersededRealTime = Slot.StartRealTime;
			PushLiveParameters(Other);
		}
	}

	// Sources are gathered right after the capture, so their points describe the same instant as the depth samples.
	InjectPoints(Slot, Target);

	// A recycled slot may still be fading out from a previous ClearScans.
	Slot.FadeOutDuration = 0.f;
	Slot.FadeOutElapsed = 0.f;
	ViewPixelScale = ResolveViewPixelScale();
	PushLiveParameters(Slot);

	// The pulse: every alive scan shares the occluded material instance, so all of them restart it with this scan.
	PulseStartTime = World ? World->GetTimeSeconds() : 0.0;
	RefreshOcclusion();

	Slot.ScanIndex = ScanIndex;
	SetComponentTickEnabled(true);

	// A depth target created by this call is bound to the point system's texture interface on the render thread
	// only when the system next ticks; spawning in that same tick can sample the unbound texture and kill every
	// point (seen on the first scan of a slot). The capture is already issued, so spawn one frame later instead.
	if (bNewTarget && World)
	{
		Points->DeactivateImmediate();
		World->GetTimerManager().SetTimerForNextTick(
			FTimerDelegate::CreateUObject(this, &ULidarScanComponent::ActivateScanPoints, ScanIndex));
	}
	else
	{
		ActivateScanPoints(ScanIndex);
	}

	OnScanStarted.Broadcast(ScanIndex, Slot.Context.Timestamp);
}

void ULidarScanComponent::InjectPoints(FLidarScanSlot& Slot, UTextureRenderTarget2D* Target)
{
	Slot.bInjectedMotion = false;
	const FLidarScanContext& Context = Slot.Context;
	FLidarInjectionStats Stats;
	Stats.ScanIndex = Context.ScanIndex;

	InjectedPositions.Reset();
	InjectedColors.Reset();
	InjectedParams.Reset();
	InjectedTransient.Reset();
	InjectedBehindWeight.Reset();
	InjectedMotion.Reset();

	const int32 Cap = FMath::Clamp(MaxInjectedPointsPerScan, 0, 65536);
	bool bAnyOccluding = false;

	// A source may (un)register sources while gathering: iterate over a copy, highest priority first, ties in
	// registration order, so that the cap cuts the lowest priorities.
	PointSources.RemoveAll([](const FLidarPointSourceEntry& Entry) { return !Entry.Source.IsValid(); });
	TArray<FLidarPointSourceEntry> Sources = PointSources;
	Sources.StableSort([](const FLidarPointSourceEntry& A, const FLidarPointSourceEntry& B)
	{
		return A.Priority != B.Priority ? A.Priority > B.Priority : A.Order < B.Order;
	});

	TArray<FLidarInjectedPoint> Gathered;
	for (const FLidarPointSourceEntry& Entry : Sources)
	{
		UObject* Source = Entry.Source.Get();
		if (!Source || !Source->GetClass()->ImplementsInterface(ULidarPointSource::StaticClass()))
		{
			continue;
		}
		++Stats.Sources;

		const FLidarSourceSettings Settings = ILidarPointSource::Execute_GetLidarSourceSettings(Source);
		Gathered.Reset();
		ILidarPointSource::Execute_GatherLidarPoints(Source, Context, Gathered);
		Stats.Gathered += Gathered.Num();

		const float Multiplier = FMath::Clamp(Settings.IntensityMultiplier, 0.f, 16.f);
		const FVector2D Params(Settings.FadeMode == ELidarFadeMode::ScanFade ? 1.0 : 0.0,
			Settings.bOccludeByCapture ? FMath::Clamp(Settings.OcclusionTolerance, 0.f, 200.f) : -1.0);
		// (Hold, Vanish): Hold >= 0 Transient, -2 UntilNextScan, -1 neither (see the contract above).
		const float Vanish = FMath::Clamp(Settings.VanishSeconds, 0.f, 30.f);
		const FVector2D Transient = Settings.FadeMode == ELidarFadeMode::Transient
			? FVector2D(FMath::Clamp(Settings.HoldSeconds, 0.f, 30.f), Vanish)
			: Settings.FadeMode == ELidarFadeMode::UntilNextScan ? FVector2D(-2.0, Vanish) : FVector2D(-1.0, 0.0);
		const float BehindWeight = Settings.bShowBehindGeometry ? 1.f : 0.f;
		// Display only (see the contract above): a half with a rate of 0 is off, so a still point is never left displaced.
		const float TremorRate = FMath::Clamp(Settings.TremorRate, 0.f, 30.f);
		const float TremorRadius = TremorRate > 0.f ? FMath::Clamp(Settings.TremorRadius, 0.f, 50.f) : 0.f;
		const float PulseRate = FMath::Clamp(Settings.PulseRate, 0.f, 30.f);
		const float PulseShare = PulseRate > 0.f ? FMath::Clamp(Settings.PulseShare, 0.f, 1.f) : 0.f;

		for (const FLidarInjectedPoint& Point : Gathered)
		{
			double Depth = 0.0;
			if (Settings.bOccludeByCapture && !Context.IsInCoverage(Point.WorldPosition, Depth))
			{
				++Stats.OutsideCoverage;
				continue;
			}
			if (InjectedPositions.Num() >= Cap)
			{
				++Stats.OverCap;
				continue;
			}

			FLinearColor Color = Settings.Color * (Multiplier * FMath::Clamp(Point.Intensity, 0.f, 16.f));
			Color.A = Settings.Color.A;
			InjectedPositions.Add(Point.WorldPosition);
			InjectedColors.Add(Color);
			InjectedParams.Add(Params);
			InjectedTransient.Add(Transient);
			InjectedBehindWeight.Add(BehindWeight);
			const float Weight = FMath::Clamp(Point.MotionWeight, 0.f, 1.f);
			InjectedMotion.Add(FLinearColor(TremorRadius * Weight, TremorRate, PulseShare * Weight, PulseRate));
			Slot.bInjectedMotion |= Weight > 0.f && (TremorRadius > 0.f || PulseShare > 0.f);
			bAnyOccluding |= Settings.bOccludeByCapture;
		}
	}
	Stats.Uploaded = InjectedPositions.Num();

	if (UNiagaraComponent* Points = Slot.Points)
	{
		UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayPosition(Points, LidarScanParams::InjectedPositions, InjectedPositions);
		UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayColor(Points, LidarScanParams::InjectedColors, InjectedColors);
		UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayVector2D(Points, LidarScanParams::InjectedParams, InjectedParams);
		UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayVector2D(Points, LidarScanParams::InjectedTransient, InjectedTransient);
		UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayFloat(Points, LidarScanParams::InjectedBehindWeight, InjectedBehindWeight);
		UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayColor(Points, LidarScanParams::InjectedMotion, InjectedMotion);
		Points->SetVariableInt(LidarScanParams::InjectedPointCount, Stats.Uploaded);
	}

	if (bVerifyInjectedOcclusion && bAnyOccluding && Target)
	{
		Stats.BehindCapturedDepth = CountBehindCapturedDepth(Target, Context);
	}

	LastInjectionStats = Stats;
	if (Stats.OverCap > 0)
	{
		UE_LOG(LogLidarScan, Warning, TEXT("%s: scan %d dropped %d injected points over the cap of %d per scan (lowest priorities cut)."),
			*GetName(), Stats.ScanIndex, Stats.OverCap, Cap);
	}
	if (Stats.Gathered > 0)
	{
		UE_LOG(LogLidarScan, Log, TEXT("%s: scan %d injected points: %d sources, %d gathered, %d outside coverage, %d over cap, %d uploaded, %d behind captured depth%s."),
			*GetName(), Stats.ScanIndex, Stats.Sources, Stats.Gathered, Stats.OutsideCoverage, Stats.OverCap, Stats.Uploaded,
			Stats.BehindCapturedDepth, Stats.BehindCapturedDepth < 0 ? TEXT(" (not verified)") : TEXT(""));
	}
}

int32 ULidarScanComponent::CountBehindCapturedDepth(UTextureRenderTarget2D* Target, const FLidarScanContext& Context) const
{
	FTextureRenderTargetResource* Resource = Target ? Target->GameThread_GetRenderTargetResource() : nullptr;
	TArray<FLinearColor> Pixels;
	if (!Resource || !Resource->ReadLinearColorPixels(Pixels))
	{
		return -1;
	}

	const int32 Width = Target->SizeX;
	const int32 Height = Target->SizeY;
	if (Width <= 0 || Height <= 0 || Pixels.Num() < Width * Height)
	{
		return -1;
	}

	// Same rule as the GPU spawn of the injected emitter (see the contract at the top of this file).
	int32 Behind = 0;
	for (int32 Index = 0; Index < InjectedPositions.Num(); ++Index)
	{
		const double Tolerance = InjectedParams[Index].Y;
		if (Tolerance < 0.0)
		{
			continue;
		}
		const FVector Offset = InjectedPositions[Index] - Context.CaptureOrigin;
		const double PointDepth = FVector::DotProduct(Offset, Context.CaptureForward);
		if (PointDepth <= 0.0)
		{
			continue;
		}
		const double U = FVector::DotProduct(Offset, Context.CaptureRight) / (PointDepth * Context.TanHalfFOV.X);
		const double V = FVector::DotProduct(Offset, Context.CaptureUp) / (PointDepth * Context.TanHalfFOV.Y);
		const int32 X = FMath::Clamp(FMath::FloorToInt32((U + 1.0) * 0.5 * Width), 0, Width - 1);
		const int32 Y = FMath::Clamp(FMath::FloorToInt32((1.0 - V) * 0.5 * Height), 0, Height - 1);
		const double Captured = Pixels[Y * Width + X].R;
		if (Captured > 1.0 && Captured < Context.MaxRange && Captured < PointDepth - Tolerance)
		{
			++Behind;
		}
	}
	return Behind;
}

void ULidarScanComponent::RegisterPointSource(TScriptInterface<ILidarPointSource> Source, int32 Priority)
{
	UObject* Object = Source.GetObject();
	if (!Object || !Object->GetClass()->ImplementsInterface(ULidarPointSource::StaticClass()))
	{
		return;
	}
	PointSources.RemoveAll([](const FLidarPointSourceEntry& Existing) { return !Existing.Source.IsValid(); });
	for (FLidarPointSourceEntry& Existing : PointSources)
	{
		if (Existing.Source.Get() == Object)
		{
			Existing.Priority = Priority;
			return;
		}
	}
	FLidarPointSourceEntry& Entry = PointSources.AddDefaulted_GetRef();
	Entry.Source = Object;
	Entry.Priority = Priority;
	Entry.Order = NextSourceOrder++;
}

void ULidarScanComponent::UnregisterPointSource(TScriptInterface<ILidarPointSource> Source)
{
	const UObject* Object = Source.GetObject();
	PointSources.RemoveAll([Object](const FLidarPointSourceEntry& Existing) { return !Existing.Source.IsValid() || Existing.Source.Get() == Object; });
}

int32 ULidarScanComponent::GetPointSourceCount() const
{
	int32 Count = 0;
	for (const FLidarPointSourceEntry& Entry : PointSources)
	{
		Count += Entry.Source.IsValid() ? 1 : 0;
	}
	return Count;
}

int32 ULidarScanComponent::GetPointSourcePriority(TScriptInterface<ILidarPointSource> Source) const
{
	const UObject* Object = Source.GetObject();
	for (const FLidarPointSourceEntry& Entry : PointSources)
	{
		if (Object && Entry.Source.Get() == Object)
		{
			return Entry.Priority;
		}
	}
	return 0;
}

TArray<FLidarScanContext> ULidarScanComponent::GetAliveScans() const
{
	TArray<FLidarScanContext> Result;
	for (const FLidarScanSlot& Slot : Slots)
	{
		if (Slot.IsActive() && !Slot.IsFadingOut())
		{
			Result.Add(Slot.Context);
		}
	}
	Result.Sort([](const FLidarScanContext& A, const FLidarScanContext& B) { return A.ScanIndex < B.ScanIndex; });
	return Result;
}

TArray<FLidarScanSlotStats> ULidarScanComponent::GetScanSlotStats() const
{
	TArray<FLidarScanSlotStats> Result;
	Result.Reserve(Slots.Num());
	for (const FLidarScanSlot& Slot : Slots)
	{
		FLidarScanSlotStats& Stats = Result.AddDefaulted_GetRef();
		Stats.ScanIndex = Slot.ScanIndex;
		Stats.bFadingOut = Slot.IsFadingOut();

		const UNiagaraComponent* Points = Slot.Points;
		const FNiagaraSystemInstanceControllerConstPtr Controller = Points ? Points->GetSystemInstanceController() : nullptr;
		const FNiagaraSystemInstance* Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
		if (!Instance)
		{
			continue;
		}
		for (const FNiagaraEmitterInstanceRef& Emitter : Instance->GetEmitters())
		{
			const FName Name = Emitter->GetEmitterHandle().GetName();
			const int32 Count = Emitter->IsComplete() ? 0 : Emitter->GetNumParticles();
			if (Name == LidarScanParams::InjectedEmitterName)
			{
				Stats.InjectedParticles += Count;
			}
			else if (Name == LidarScanParams::CapturedEmitterName)
			{
				Stats.CapturedParticles += Count;
			}
			else if (Name == LidarScanParams::LinesEmitterName)
			{
				Stats.LineParticles += Count;
			}
		}
	}
	return Result;
}

bool ULidarScanComponent::ReadNewestScanDepth(TArray<float>& OutDepth, int32& OutWidth, int32& OutHeight, FLidarScanContext& OutContext) const
{
	OutDepth.Reset();
	OutWidth = 0;
	OutHeight = 0;
	const FLidarScanSlot* Newest = nullptr;
	for (const FLidarScanSlot& Slot : Slots)
	{
		if (Slot.IsActive() && !Slot.IsFadingOut() && Slot.DepthTarget && (!Newest || Slot.ScanIndex > Newest->ScanIndex))
		{
			Newest = &Slot;
		}
	}
	FTextureRenderTargetResource* Resource = Newest ? Newest->DepthTarget->GameThread_GetRenderTargetResource() : nullptr;
	TArray<FLinearColor> Pixels;
	if (!Resource || !Resource->ReadLinearColorPixels(Pixels))
	{
		return false;
	}
	const int32 Width = Newest->DepthTarget->SizeX;
	const int32 Height = Newest->DepthTarget->SizeY;
	if (Width <= 0 || Height <= 0 || Pixels.Num() < Width * Height)
	{
		return false;
	}
	OutDepth.SetNumUninitialized(Width * Height);
	for (int32 Index = 0; Index < Width * Height; ++Index)
	{
		OutDepth[Index] = Pixels[Index].R;
	}
	OutWidth = Width;
	OutHeight = Height;
	OutContext = Newest->Context;
	return true;
}

void ULidarScanComponent::ActivateScanPoints(int32 ScanIndex)
{
	for (FLidarScanSlot& Slot : Slots)
	{
		if (Slot.ScanIndex == ScanIndex && Slot.Points)
		{
			// Re-runs the one-shot spawn burst. The slot holds no particles here: it is new, was released by ClearScans,
			// or its previous scan was evicted by Scan(); a reset alone would not remove them.
			Slot.Points->Activate(true);
			const UWorld* World = GetWorld();
			Slot.PointsWorldTime = World ? World->GetTimeSeconds() : 0.0;
			break;
		}
	}

	// Scan memory: the older scans test their points against this capture from the frame these points appear in.
	PushMemory(ScanIndex);

	// The GPU spawn burst runs on the system's next tick; report completion once that frame has gone through.
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimerForNextTick(
			FTimerDelegate::CreateUObject(this, &ULidarScanComponent::BroadcastScanCompleted, ScanIndex));
	}
	else
	{
		BroadcastScanCompleted(ScanIndex);
	}
}

void ULidarScanComponent::BroadcastScanCompleted(int32 ScanIndex)
{
	// The spawn burst (and its writes into the sample target) went to the GPU with the previous frame.
	ReadBackSamples(ScanIndex);
	const UWorld* World = GetWorld();
	OnScanCompleted.Broadcast(ScanIndex, World ? static_cast<float>(World->GetTimeSeconds()) : 0.f);
}

void ULidarScanComponent::ClearScans(float FadeOutSeconds)
{
	const float FadeOut = FMath::Max(FadeOutSeconds, 0.f);
	bool bAnyActive = false;

	for (FLidarScanSlot& Slot : Slots)
	{
		if (!Slot.IsActive())
		{
			// A warming slot still needs the tick that releases it.
			bAnyActive |= Slot.IsWarming();
			continue;
		}

		if (FadeOut <= 0.f)
		{
			ReleaseSlot(Slot);
		}
		else
		{
			if (!Slot.IsFadingOut())
			{
				Slot.FadeOutDuration = FadeOut;
				Slot.FadeOutElapsed = 0.f;
			}
			bAnyActive = true;
		}
	}

	SetComponentTickEnabled(bAnyActive);
}

void ULidarScanComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	const UWorld* World = GetWorld();
	const double Now = World ? World->GetRealTimeSeconds() : 0.0;

	bool bAnyActive = false;
	for (FLidarScanSlot& Slot : Slots)
	{
		if (Slot.IsWarming())
		{
			if (Now >= Slot.WarmUntilRealTime)
			{
				ReleaseSlot(Slot);
			}
			else
			{
				bAnyActive = true;
			}
			continue;
		}
		if (!Slot.IsFadingOut())
		{
			// Transient injected points are timed from their own scan, points that last until the next scan from the
			// scan that superseded theirs, both on real time: the only live values a steady scan needs every frame.
			if (Slot.IsActive() && Slot.Points)
			{
				Slot.Points->SetVariableFloat(LidarScanParams::ScanRealAge, static_cast<float>(FMath::Max(Now - Slot.StartRealTime, 0.0)));
				Slot.Points->SetVariableFloat(LidarScanParams::SupersededAge, Slot.SupersededRealTime < 0.0
					? -1.f : static_cast<float>(FMath::Max(Now - Slot.SupersededRealTime, 0.0)));
				PushLinkGrowth(Slot);
				PushMotionClock(Slot);
			}
			bAnyActive |= Slot.IsActive();
			continue;
		}

		Slot.FadeOutElapsed += DeltaTime;
		if (Slot.FadeOutElapsed >= Slot.FadeOutDuration)
		{
			ReleaseSlot(Slot);
		}
		else
		{
			PushLiveParameters(Slot);
			bAnyActive = true;
		}
	}

	// Searches of scans already gone are dropped by TickLinkSearches itself; it only needs the tick while any is pending.
	bAnyActive |= TickLinkSearches();

	if (!bAnyActive)
	{
		SetComponentTickEnabled(false);
		return;
	}

	// FOV or viewport size may have changed since the last frame (zoom, window resize).
	UpdateViewPixelScale();
	PushOccludedFactor();
}

void ULidarScanComponent::SetOcclusion(float InOccludedIntensity, float InLinkSeconds, float InFadeSeconds)
{
	OccludedIntensity = FMath::Clamp(InOccludedIntensity, 0.f, 1.f);
	LinkSeconds = FMath::Clamp(InLinkSeconds, 0.f, 10.f);
	OcclusionFadeSeconds = FMath::Clamp(InFadeSeconds, 0.f, 10.f);
	RefreshOcclusion();
}

bool ULidarScanComponent::IsOcclusionDisplayActive() const
{
	return OccludedIntensity > 0.f && OccludedMaterialInstance != nullptr;
}

float ULidarScanComponent::GetOccludedFactor() const
{
	const float Intensity = FMath::Clamp(OccludedIntensity, 0.f, 1.f);
	if (Intensity <= 0.f)
	{
		return 0.f;
	}
	const UWorld* World = GetWorld();
	if (PulseStartTime < 0.0 || !World)
	{
		return Intensity;
	}
	const double Age = World->GetTimeSeconds() - PulseStartTime;
	const double Link = FMath::Clamp(LinkSeconds, 0.f, 10.f);
	const double Fade = FMath::Clamp(OcclusionFadeSeconds, 0.f, 10.f);
	if (Age < Link)
	{
		return 1.f;
	}
	if (Fade <= 0.0)
	{
		return Intensity;
	}
	const float Alpha = static_cast<float>(FMath::Clamp((Age - Link) / Fade, 0.0, 1.0));
	return FMath::Lerp(1.f, Intensity, Alpha);
}

int32 ULidarScanComponent::GetOccludedMaterialSlotCount() const
{
	int32 Count = 0;
	for (const FLidarScanSlot& Slot : Slots)
	{
		Count += Slot.bOccludedMaterial ? 1 : 0;
	}
	return Count;
}

bool ULidarScanComponent::ResolveOcclusion()
{
	if (OccludedIntensity <= 0.f)
	{
		return false;
	}
	if (!OccludedMaterialInstance)
	{
		if (!LoadedOccludedMaterial)
		{
			LoadedOccludedMaterial = OccludedPointMaterial.LoadSynchronous();
			if (LoadedOccludedMaterial)
			{
				// As for the channel material: the editor compiles shaders on demand, so compile them once now.
				LoadedOccludedMaterial->EnsureIsComplete();
			}
		}
		if (!LoadedOccludedMaterial)
		{
			if (!bReportedOcclusionUnavailable)
			{
				bReportedOcclusionUnavailable = true;
				UE_LOG(LogLidarScan, Warning, TEXT("%s: OccludedIntensity is above 0 but OccludedPointMaterial '%s' could not be loaded; points behind geometry stay hidden."),
					*GetPathName(), *OccludedPointMaterial.ToString());
			}
			return false;
		}
		OccludedMaterialInstance = UMaterialInstanceDynamic::Create(LoadedOccludedMaterial, this);
		PushedOccludedFactor = -1.f;
	}
	return OccludedMaterialInstance != nullptr;
}

void ULidarScanComponent::RefreshOcclusion()
{
	const bool bActive = ResolveOcclusion();
	for (FLidarScanSlot& Slot : Slots)
	{
		if (Slot.Points && Slot.bOccludedMaterial != bActive)
		{
			// Off: the second renderer is disabled and its material unset, exactly as without occlusion display.
			Slot.Points->SetVariableMaterial(LidarScanParams::PointMaterial, bActive ? OccludedMaterialInstance.Get() : nullptr);
			Slot.Points->SetVariableBool(LidarScanParams::OcclusionDisplay, bActive);
			Slot.bOccludedMaterial = bActive;
		}
	}
	PushOccludedFactor();
}

void ULidarScanComponent::PushOccludedFactor()
{
	if (!OccludedMaterialInstance || OccludedIntensity <= 0.f)
	{
		return;
	}
	const float Factor = GetOccludedFactor();
	if (Factor != PushedOccludedFactor)
	{
		OccludedMaterialInstance->SetScalarParameterValue(LidarScanParams::OccludedFactorParameter, Factor);
		PushedOccludedFactor = Factor;
	}
}

void ULidarScanComponent::UpdateViewPixelScale()
{
	const float NewScale = ResolveViewPixelScale();
	if (FMath::IsNearlyEqual(NewScale, ViewPixelScale, ViewPixelScale * 1.e-4f))
	{
		return;
	}

	ViewPixelScale = NewScale;
	for (const FLidarScanSlot& Slot : Slots)
	{
		if (Slot.IsActive() && Slot.Points)
		{
			Slot.Points->SetVariableFloat(LidarScanParams::ViewPixelScale, ViewPixelScale);
		}
	}
}

void ULidarScanComponent::ReleaseSlot(FLidarScanSlot& Slot)
{
	if (Slot.Points)
	{
		Slot.Points->DeactivateImmediate();
	}
	// The slot's next scan is the newest when it appears: it tests nothing until a newer one does.
	StopMemoryTest(Slot);
	Slot.ScanIndex = INDEX_NONE;
	Slot.SupersededRealTime = -1.0;
	Slot.FadeOutDuration = 0.f;
	Slot.FadeOutElapsed = 0.f;
	Slot.WarmUntilRealTime = -1.0;
	Slot.bInjectedMotion = false;
	Slot.PointsWorldTime = -1.0;
}

void ULidarScanComponent::ApplyLiveSettings()
{
	TrimSlots();
	// An idle slot whose target does not match the next scan (channels switched) gets its new target now and is
	// warmed up (again) like a new slot, so its first scan never binds a target in its own frame (in packaged builds that
	// loses every captured point of that scan). Slots still warming from BeginPlay are converted too: channels are often
	// switched on by another component's BeginPlay, right after this one's.
	if (LoadedPointSystem && GetWorld() && GetWorld()->IsGameWorld())
	{
		const bool bChannels = ResolveChannels();
		const double Now = GetWorld()->GetRealTimeSeconds();
		bool bWarming = false;
		for (FLidarScanSlot& Slot : Slots)
		{
			if (Slot.IsActive() || !Slot.Points || Slot.bDepthTargetHasChannels == bChannels)
			{
				continue;
			}
			bool bCreated = false;
			EnsureDepthTarget(Slot, bChannels, bCreated);
			Slot.Points->SetVariableInt(LidarScanParams::PointCount, 0);
			Slot.Points->SetVariableInt(LidarScanParams::InjectedPointCount, 0);
			Slot.Points->SetVariableInt(LidarScanParams::LinkSpawnCount, 0);
			Slot.Points->SetVariableInt(LidarScanParams::LinkCount, 0);
			Slot.Points->Activate(true);
			Slot.WarmUntilRealTime = Now + LidarScanWarmUp::Seconds;
			bWarming = true;
		}
		if (bWarming)
		{
			SetComponentTickEnabled(true);
		}
	}
	for (const FLidarScanSlot& Slot : Slots)
	{
		PushLiveParameters(Slot);
	}
	RefreshOcclusion();
}

int32 ULidarScanComponent::GetAliveScanCount() const
{
	int32 Count = 0;
	for (const FLidarScanSlot& Slot : Slots)
	{
		Count += (Slot.IsActive() && !Slot.IsFadingOut()) ? 1 : 0;
	}
	return Count;
}

int32 ULidarScanComponent::AcquireSlot()
{
	// 1. An idle slot.
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		if (!Slots[Index].IsActive())
		{
			return Index;
		}
	}

	// 2. A new slot while under the cap (only when PrepareSlots could not create it).
	if (Slots.Num() < FMath::Clamp(MaxAliveScans, 1, MaxAliveScansLimit))
	{
		return CreateSlot();
	}

	// 3. Reuse the slot of the oldest scan (Scan() evicts it).
	int32 Oldest = 0;
	for (int32 Index = 1; Index < Slots.Num(); ++Index)
	{
		if (Slots[Index].ScanIndex < Slots[Oldest].ScanIndex)
		{
			Oldest = Index;
		}
	}
	return Oldest;
}

void ULidarScanComponent::DestroySlot(FLidarScanSlot& Slot)
{
	if (Slot.Points)
	{
		Slot.Points->DestroyComponent();
		Slot.Points = nullptr;
	}
	Slot.DepthTarget = nullptr;
	Slot.ScanIndex = INDEX_NONE;
	Slot.FadeOutDuration = 0.f;
	Slot.FadeOutElapsed = 0.f;
	Slot.WarmUntilRealTime = -1.0;
}

void ULidarScanComponent::TrimSlots()
{
	const int32 Cap = FMath::Clamp(MaxAliveScans, 1, MaxAliveScansLimit);
	while (Slots.Num() > Cap)
	{
		// Drop idle slots first, then the oldest scan.
		int32 Victim = 0;
		for (int32 Index = 1; Index < Slots.Num(); ++Index)
		{
			if (Slots[Index].ScanIndex < Slots[Victim].ScanIndex)
			{
				Victim = Index;
			}
		}
		DestroySlot(Slots[Victim]);
		Slots.RemoveAt(Victim);
	}
}

UTextureRenderTarget2D* ULidarScanComponent::EnsureDepthTarget(FLidarScanSlot& Slot, bool bChannels, bool& bOutCreated)
{
	bOutCreated = false;
	const int32 Resolution = FMath::Clamp(CaptureResolution, 64, 1024);
	if (Slot.DepthTarget && Slot.DepthTarget->SizeX == Resolution && Slot.DepthTarget->SizeY == Resolution
		&& Slot.bDepthTargetHasChannels == bChannels)
	{
		return Slot.DepthTarget;
	}

	// Depth alone in R (R32f), or depth in R and the channel in G (RGBA32f, written by the channel material).
	UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
	Target->RenderTargetFormat = bChannels ? RTF_RGBA32f : RTF_R32f;
	Target->ClearColor = FLinearColor::Black; // depth 0 -> no point
	Target->bAutoGenerateMips = false;
	Target->Filter = TF_Nearest;
	Target->AddressX = TA_Clamp;
	Target->AddressY = TA_Clamp;
	Target->InitAutoFormat(Resolution, Resolution);
	Target->UpdateResourceImmediate(true);

	Slot.DepthTarget = Target;
	Slot.bDepthTargetHasChannels = bChannels;
	bOutCreated = true;
	UNiagaraFunctionLibrary::SetTextureObject(Slot.Points, LidarScanParams::DepthTexture.ToString(), Target);
	return Target;
}

float ULidarScanComponent::ResolveHorizontalFOV() const
{
	if (FieldOfViewOverride > 0.f)
	{
		return FieldOfViewOverride;
	}

	for (const USceneComponent* Parent = GetAttachParent(); Parent; Parent = Parent->GetAttachParent())
	{
		if (const UCameraComponent* Camera = Cast<UCameraComponent>(Parent))
		{
			return FMath::Min(Camera->FieldOfView + FieldOfViewPadding, 170.f);
		}
	}
	return FMath::Min(90.f + FieldOfViewPadding, 170.f);
}

float ULidarScanComponent::ResolveViewPixelScale() const
{
	// Exact path: the projection the renderer builds for the local player viewing this world. M[1][1] is
	// 1 / tan(VerticalFOV / 2) whatever the aspect-ratio axis constraint, and the constrained rect excludes letterboxing.
	const UWorld* World = GetWorld();
	const APlayerController* Controller = nullptr;
	if (const APawn* Pawn = Cast<APawn>(GetOwner()))
	{
		Controller = Cast<APlayerController>(Pawn->GetController());
	}
	if (!Controller && World)
	{
		Controller = World->GetFirstPlayerController();
	}

	if (const ULocalPlayer* LocalPlayer = Controller ? Controller->GetLocalPlayer() : nullptr)
	{
		FViewport* Viewport = LocalPlayer->ViewportClient ? LocalPlayer->ViewportClient->Viewport : nullptr;
		FSceneViewProjectionData Projection;
		if (Viewport && LocalPlayer->GetProjectionData(Viewport, Projection))
		{
			const double ProjectionY = Projection.ProjectionMatrix.M[1][1];
			const int32 ViewHeight = Projection.GetConstrainedViewRect().Height();
			if (ProjectionY > UE_KINDA_SMALL_NUMBER && ViewHeight > 0)
			{
				return static_cast<float>(2.0 / (ProjectionY * ViewHeight));
			}
		}
	}

	// Fallback (no local player, e.g. editor preview): attached camera FOV across the game viewport width,
	// which is what the default horizontal-FOV constraint gives.
	FVector2D ViewportSize(1920.0, 1080.0);
	if (GEngine && GEngine->GameViewport)
	{
		FVector2D Size;
		GEngine->GameViewport->GetViewportSize(Size);
		if (Size.X > 0.0 && Size.Y > 0.0)
		{
			ViewportSize = Size;
		}
	}

	float CameraFOV = 90.f;
	for (const USceneComponent* Parent = GetAttachParent(); Parent; Parent = Parent->GetAttachParent())
	{
		if (const UCameraComponent* Camera = Cast<UCameraComponent>(Parent))
		{
			CameraFOV = Camera->FieldOfView;
			break;
		}
	}
	return static_cast<float>(2.0 * FMath::Tan(FMath::DegreesToRadians(CameraFOV * 0.5)) / ViewportSize.X);
}

void ULidarScanComponent::PushLiveParameters(const FLidarScanSlot& Slot) const
{
	UNiagaraComponent* Points = Slot.Points;
	if (!Points)
	{
		return;
	}

	FLinearColor Emissive = PointColor * FMath::Clamp(PointIntensity, 0.f, 4.f);
	Emissive.A = PointColor.A * Slot.GetFadeOutAlpha();

	Points->SetVariableFloat(LidarScanParams::PointPixelSize, FMath::Clamp(PointPixelSize, 0.5f, 8.f));
	Points->SetVariableFloat(LidarScanParams::ViewPixelScale, ViewPixelScale);
	Points->SetVariableFloat(LidarScanParams::SurfaceOffset, FMath::Clamp(SurfaceOffset, 0.f, 5.f));
	Points->SetVariableFloat(LidarScanParams::ViewOffsetMaxCm, FMath::Clamp(ViewOffsetMaxCm, 0.f, 10.f));
	Points->SetVariableLinearColor(LidarScanParams::PointColor, Emissive);
	Points->SetVariableFloat(LidarScanParams::FadeDuration, FadeDuration);
	Points->SetVariableFloat(LidarScanParams::AlphaFloor, AlphaFloor);
	Points->SetVariableFloat(LidarScanParams::DensityCompensation, FMath::Clamp(DensityCompensation, 0.f, 3.f));
	Points->SetVariableFloat(LidarScanParams::AngleCompensation, FMath::Clamp(AngleCompensation, 0.f, 1.f));
	Points->SetVariableFloat(LidarScanParams::DensityBoostMin, FMath::Clamp(DensityBoostMin, 0.01f, 1.f));
	Points->SetVariableFloat(LidarScanParams::DensityBoostMax, FMath::Clamp(DensityBoostMax, 1.f, 16.f));
	Points->SetVariableFloat(LidarScanParams::InjectedIntensity, FMath::Clamp(PointIntensity, 0.f, 4.f));
	Points->SetVariableFloat(LidarScanParams::FadeOutAlpha, Slot.GetFadeOutAlpha());
	for (int32 Index = 0; Index < NumChannels; ++Index)
	{
		const FLidarChannel Channel = Channels.IsValidIndex(Index) ? Channels[Index] : FLidarChannel();
		FLinearColor ChannelEmissive = Channel.Color * (FMath::Clamp(PointIntensity, 0.f, 4.f) * FMath::Clamp(Channel.IntensityMultiplier, 0.f, 16.f));
		ChannelEmissive.A = 1.f;
		Points->SetVariableLinearColor(LidarScanParams::ChannelColors[Index], ChannelEmissive);
	}

	const UWorld* World = GetWorld();
	const double Now = World ? World->GetRealTimeSeconds() : Slot.StartRealTime;
	Points->SetVariableFloat(LidarScanParams::ScanRealAge, static_cast<float>(FMath::Max(Now - Slot.StartRealTime, 0.0)));
	Points->SetVariableFloat(LidarScanParams::SupersededAge, Slot.SupersededRealTime < 0.0
		? -1.f : static_cast<float>(FMath::Max(Now - Slot.SupersededRealTime, 0.0)));

	Points->SetVariableFloat(LidarScanParams::LinePixelWidth, FMath::Clamp(LinePixelWidth, 0.5f, 8.f));
	Points->SetVariableFloat(LidarScanParams::LineIntensity, FMath::Clamp(LineIntensity, 0.f, 4.f));
	Points->SetVariableFloat(LidarScanParams::LineLiftTexels, FMath::Clamp(LineLiftTexels, 0.f, 2.f));
	Points->SetVariableFloat(LidarScanParams::LineLiftMaxCm, FMath::Clamp(LineLiftMaxCm, 0.f, 100.f));
	if (Slot.IsActive())
	{
		const double WorldNow = World ? World->GetTimeSeconds() : Slot.StartWorldTime;
		Points->SetVariableFloat(LidarScanParams::LinkGrowth, LidarScanLinkTiming::Growth(WorldNow - Slot.StartWorldTime, LinkSeconds));
	}
	PushMotionClock(Slot);
}

void ULidarScanComponent::PushMotionClock(const FLidarScanSlot& Slot) const
{
	// The injected points' tremor and pulse clock: world time since the scan, so it stands still while the game is paused.
	// Only a scan whose injected points move has it pushed: a scan that asks for no motion pushes nothing more.
	if (!Slot.bInjectedMotion || !Slot.Points)
	{
		return;
	}
	const UWorld* World = GetWorld();
	const double WorldNow = World ? World->GetTimeSeconds() : Slot.StartWorldTime;
	Slot.Points->SetVariableFloat(LidarScanParams::InjectedMotionSeconds, static_cast<float>(FMath::Max(WorldNow - Slot.StartWorldTime, 0.0)));
}

// --- Links ---

void ULidarScanComponent::SetLinks(int32 InNeighbours, float InMaxDistance, float InPixelWidth, float InIntensity, float InMaxNormalAngle)
{
	LinkNeighbours = FMath::Clamp(InNeighbours, 0, 8);
	LinkMaxDistance = FMath::Clamp(InMaxDistance, 1.f, 1000.f);
	LinePixelWidth = FMath::Clamp(InPixelWidth, 0.5f, 8.f);
	LineIntensity = FMath::Clamp(InIntensity, 0.f, 4.f);
	LinkMaxNormalAngle = FMath::Clamp(InMaxNormalAngle, 0.f, 180.f);
	for (const FLidarScanSlot& Slot : Slots)
	{
		if (Slot.IsActive() && Slot.Points)
		{
			Slot.Points->SetVariableFloat(LidarScanParams::LinePixelWidth, LinePixelWidth);
			Slot.Points->SetVariableFloat(LidarScanParams::LineIntensity, LineIntensity);
		}
	}
}

void ULidarScanComponent::SetLineLift(float InLiftTexels, float InLiftMaxCm)
{
	LineLiftTexels = FMath::Clamp(InLiftTexels, 0.f, 2.f);
	LineLiftMaxCm = FMath::Clamp(InLiftMaxCm, 0.f, 100.f);
	for (const FLidarScanSlot& Slot : Slots)
	{
		if (Slot.Points)
		{
			Slot.Points->SetVariableFloat(LidarScanParams::LineLiftTexels, LineLiftTexels);
			Slot.Points->SetVariableFloat(LidarScanParams::LineLiftMaxCm, LineLiftMaxCm);
		}
	}
}

// --- Memory ---

namespace LidarScanMemory
{
	/** Upper clamps of the two values (MemoryRatio, MemoryTolerance). */
	static constexpr float MaxRatio = 100000.f;
	static constexpr float MaxTolerance = 50.f;

	/** Live captured points and line particles of a slot's system (GPU counts, read back with a frame or two of latency). */
	static void CountParticles(const FLidarScanSlot& Slot, int32& OutPoints, int32& OutLines)
	{
		OutPoints = 0;
		OutLines = 0;
		const UNiagaraComponent* Points = Slot.Points;
		const FNiagaraSystemInstanceControllerConstPtr Controller = Points ? Points->GetSystemInstanceController() : nullptr;
		const FNiagaraSystemInstance* Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
		if (!Instance)
		{
			return;
		}
		for (const FNiagaraEmitterInstanceRef& Emitter : Instance->GetEmitters())
		{
			const FName Name = Emitter->GetEmitterHandle().GetName();
			const int32 Count = Emitter->IsComplete() ? 0 : Emitter->GetNumParticles();
			if (Name == LidarScanParams::CapturedEmitterName)
			{
				OutPoints += Count;
			}
			else if (Name == LidarScanParams::LinesEmitterName)
			{
				OutLines += Count;
			}
		}
	}
}

void ULidarScanComponent::SetReveal(float InSpeed, float InMaxSeconds)
{
	RevealSpeed = FMath::Clamp(InSpeed, 0.f, LidarScanReveal::MaxSpeed);
	RevealMaxSeconds = FMath::Clamp(InMaxSeconds, 0.f, LidarScanReveal::MaxSeconds);
}

bool ULidarScanComponent::IsRevealOn() const
{
	return FMath::Clamp(RevealSpeed, 0.f, LidarScanReveal::MaxSpeed) > 0.f && FMath::Clamp(RevealMaxSeconds, 0.f, LidarScanReveal::MaxSeconds) > 0.f;
}

float ULidarScanComponent::GetRevealSeconds(float Distance, float Speed, float MaxSeconds)
{
	const float S = FMath::Clamp(Speed, 0.f, LidarScanReveal::MaxSpeed);
	const float M = FMath::Clamp(MaxSeconds, 0.f, LidarScanReveal::MaxSeconds);
	if (S <= 0.f || M <= 0.f)
	{
		return 0.f;
	}
	// The point system's expression: min(d / max(speed, 0.001), max seconds).
	return FMath::Min(FMath::Max(Distance, 0.f) / FMath::Max(S, 0.001f), M);
}

float ULidarScanComponent::GetScanPointAge(int32 ScanIndex) const
{
	for (const FLidarScanSlot& Slot : Slots)
	{
		if (Slot.IsActive() && Slot.ScanIndex == ScanIndex)
		{
			if (Slot.PointsWorldTime < 0.0 || !Slot.Points)
			{
				return -1.f;
			}
			// The system's own age: reset when the points are spawned (Activate(true)), advanced by every tick it simulates.
			const FNiagaraSystemInstanceControllerConstPtr Controller = static_cast<const UNiagaraComponent*>(Slot.Points.Get())->GetSystemInstanceController();
			return Controller.IsValid() ? Controller->GetAge() : -1.f;
		}
	}
	return -1.f;
}

void ULidarScanComponent::SetMemory(float InRatio, float InTolerance)
{
	MemoryRatio = FMath::Clamp(InRatio, 0.f, LidarScanMemory::MaxRatio);
	MemoryTolerance = FMath::Clamp(InTolerance, 0.f, LidarScanMemory::MaxTolerance);
}

void ULidarScanComponent::StopMemoryTest(FLidarScanSlot& Slot)
{
	if (Slot.bMemoryTest && Slot.Points)
	{
		Slot.Points->SetVariableFloat(LidarScanParams::MemoryRatio, 0.f);
		Slot.Points->SetVariableBool(LidarScanParams::MemoryTest, false);
	}
	Slot.bMemoryTest = false;
}

void ULidarScanComponent::PushMemory(int32 NewestScanIndex)
{
	const float Ratio = FMath::Clamp(MemoryRatio, 0.f, LidarScanMemory::MaxRatio);
	const float Tolerance = FMath::Clamp(MemoryTolerance, 0.f, LidarScanMemory::MaxTolerance);
	const FLidarScanSlot* Newest = Slots.FindByPredicate([NewestScanIndex](const FLidarScanSlot& S) { return S.IsActive() && S.ScanIndex == NewestScanIndex; });
	const bool bOn = Ratio > 0.f && Newest && Newest->DepthTarget;
	int32 Older = 0;
	for (FLidarScanSlot& Slot : Slots)
	{
		const bool bTest = bOn && &Slot != Newest && Slot.Points && Slot.IsActive() && !Slot.IsFadingOut() && Slot.ScanIndex < NewestScanIndex;
		if (!bTest)
		{
			// Off, or the newest scan: nothing is set on a slot that never tested (off stays exactly as without memory).
			StopMemoryTest(Slot);
			continue;
		}

		// Diagnostics: the slot's particles right before its test against this scan.
		Slot.MemoryTestedBy = NewestScanIndex;
		LidarScanMemory::CountParticles(Slot, Slot.MemoryPointsBefore, Slot.MemoryLinesBefore);

		const FLidarMemoryCapture& New = Newest->MemoryCapture;
		UNiagaraComponent* Points = Slot.Points;
		UNiagaraFunctionLibrary::SetTextureObject(Points, LidarScanParams::MemoryDepthTexture.ToString(), Newest->DepthTarget);
		Points->SetVariablePosition(LidarScanParams::MemoryOrigin, New.Context.CaptureOrigin);
		Points->SetVariableVec3(LidarScanParams::MemoryForward, New.Context.CaptureForward);
		Points->SetVariableVec3(LidarScanParams::MemoryRight, New.Context.CaptureRight);
		Points->SetVariableVec3(LidarScanParams::MemoryUp, New.Context.CaptureUp);
		Points->SetVariableVec2(LidarScanParams::MemoryTanHalfFov, New.Context.TanHalfFOV);
		Points->SetVariableInt(LidarScanParams::MemoryCaptureWidth, New.Width);
		Points->SetVariableInt(LidarScanParams::MemoryCaptureHeight, New.Height);
		Points->SetVariableFloat(LidarScanParams::MemoryMaxRange, New.Context.MaxRange);
		Points->SetVariableFloat(LidarScanParams::MemoryMinSampleDepth, New.MinSampleDepth);
		Points->SetVariableFloat(LidarScanParams::MemoryNearThinningDistance, New.NearThinningDistance);
		Points->SetVariableFloat(LidarScanParams::MemoryTolerance, Tolerance);
		Points->SetVariableFloat(LidarScanParams::MemoryRatio, Ratio);
		Points->SetVariableBool(LidarScanParams::MemoryTest, true);
		Slot.bMemoryTest = true;
		++Older;
	}
	if (bOn)
	{
		LastMemoryScanIndex = NewestScanIndex;
		LastMemoryRatio = Ratio;
		LastMemoryTolerance = Tolerance;
		LastMemoryOlderScans = Older;
	}
}

FLidarMemoryStats ULidarScanComponent::GetLastMemoryStats() const
{
	FLidarMemoryStats Stats;
	Stats.ScanIndex = LastMemoryScanIndex;
	if (LastMemoryScanIndex == INDEX_NONE)
	{
		return Stats;
	}
	Stats.Ratio = LastMemoryRatio;
	Stats.Tolerance = LastMemoryTolerance;
	Stats.OlderScans = LastMemoryOlderScans;
	for (const FLidarScanSlot& Slot : Slots)
	{
		if (!Slot.IsActive() || Slot.MemoryTestedBy != LastMemoryScanIndex || Slot.ScanIndex >= LastMemoryScanIndex)
		{
			continue;
		}
		int32 Points = 0, Lines = 0;
		LidarScanMemory::CountParticles(Slot, Points, Lines);
		++Stats.OlderScansAlive;
		Stats.PointsBefore += Slot.MemoryPointsBefore;
		Stats.LinesBefore += Slot.MemoryLinesBefore;
		Stats.PointsNow += Points;
		Stats.LinesNow += Lines;
	}
	return Stats;
}

bool ULidarScanComponent::GetScanMemoryCapture(int32 ScanIndex, FLidarMemoryCapture& OutCapture) const
{
	for (const FLidarScanSlot& Slot : Slots)
	{
		if (Slot.IsActive() && Slot.ScanIndex == ScanIndex)
		{
			OutCapture = Slot.MemoryCapture;
			return true;
		}
	}
	return false;
}

bool ULidarScanComponent::MemoryRemovesPoint(const FVector& SurfacePosition, const FVector& Normal, const FLidarMemoryCapture& Own,
	const FLidarMemoryCapture& Newer, TConstArrayView<float> NewerDepth, float Ratio, float Tolerance)
{
	// The rule of the contract (Scan memory), step by step, in the order the point system evaluates it.
	if (Ratio <= 0.f || Normal.SizeSquared() < 0.25 || Newer.Width <= 0 || Newer.Height <= 0 || NewerDepth.Num() < Newer.Width * Newer.Height)
	{
		return false;
	}
	const FLidarScanContext& O = Own.Context;
	const FLidarScanContext& C = Newer.Context;
	const double OwnDepth = FVector::DotProduct(SurfacePosition - O.CaptureOrigin, O.CaptureForward);
	if (OwnDepth <= 0.0)
	{
		return false;
	}
	// The sample before its surface bias: at its raw depth on its (jittered) ray.
	const double Raw = OwnDepth + Own.SurfaceBias;
	const FVector Sample = O.CaptureOrigin + (SurfacePosition - O.CaptureOrigin) * (Raw / OwnDepth);

	// Coverage and the new scan's nearest depth.
	const FVector V = Sample - C.CaptureOrigin;
	const double D = FVector::DotProduct(V, C.CaptureForward);
	if (D <= FMath::Max(static_cast<double>(Newer.MinSampleDepth), 1.0) || D >= C.MaxRange)
	{
		return false;
	}
	const double U = FVector::DotProduct(V, C.CaptureRight) / (D * C.TanHalfFOV.X);
	const double Vv = FVector::DotProduct(V, C.CaptureUp) / (D * C.TanHalfFOV.Y);
	if (FMath::Abs(U) > 1.0 || FMath::Abs(Vv) > 1.0)
	{
		return false;
	}
	const int32 W = Newer.Width;
	const int32 H = Newer.Height;
	const int32 X = FMath::Clamp(FMath::FloorToInt32((U + 1.0) * 0.5 * W), 0, W - 1);
	const int32 Y = FMath::Clamp(FMath::FloorToInt32((1.0 - Vv) * 0.5 * H), 0, H - 1);
	auto DepthAt = [&](int32 Tx, int32 Ty) { return static_cast<double>(NewerDepth[Ty * W + Tx]); };
	auto Valid = [&](double Z) { return Z > 1.0 && Z < C.MaxRange; };
	auto Unproject = [&](int32 Tx, int32 Ty, double Z)
	{
		const double Cu = 2.0 * (Tx + 0.5) / W - 1.0;
		const double Cv = 1.0 - 2.0 * (Ty + 0.5) / H;
		return C.CaptureOrigin + (C.CaptureForward + Cu * C.TanHalfFOV.X * C.CaptureRight + Cv * C.TanHalfFOV.Y * C.CaptureUp) * Z;
	};
	const double Zc = DepthAt(X, Y);
	if (!Valid(Zc))
	{
		return false;
	}
	const FVector Pc = Unproject(X, Y, Zc);
	const FVector N = Normal.GetSafeNormal();

	// The captured surface's normal at that texel: per axis the one-sided difference that lies flattest on the point's own
	// surface (the smaller |cos| between it and the point's normal; at a corner the neighbour on the point's side of it).
	auto Tangent = [&](int32 Dx, int32 Dy, FVector& Out)
	{
		const bool bPlusIn = X + Dx >= 0 && X + Dx < W && Y + Dy >= 0 && Y + Dy < H;
		const bool bMinusIn = X - Dx >= 0 && X - Dx < W && Y - Dy >= 0 && Y - Dy < H;
		const double Zp = bPlusIn ? DepthAt(X + Dx, Y + Dy) : 0.0;
		const double Zm = bMinusIn ? DepthAt(X - Dx, Y - Dy) : 0.0;
		const bool bPlus = bPlusIn && Valid(Zp);
		const bool bMinus = bMinusIn && Valid(Zm);
		if (!bPlus && !bMinus)
		{
			return false;
		}
		const FVector Plus = bPlus ? Unproject(X + Dx, Y + Dy, Zp) - Pc : FVector::ZeroVector;
		const FVector Minus = bMinus ? Pc - Unproject(X - Dx, Y - Dy, Zm) : FVector::ZeroVector;
		const bool bUsePlus = bPlus && (!bMinus || FMath::Abs(FVector::DotProduct(Plus, N)) * Minus.Size() <= FMath::Abs(FVector::DotProduct(Minus, N)) * Plus.Size());
		const double Zk = bUsePlus ? Zp : Zm;
		if (FMath::Abs(Zk - Zc) > 0.25 * FMath::Max(Zc, 1.0))
		{
			return false;
		}
		Out = bUsePlus ? Plus : Minus;
		return true;
	};
	FVector TangentX, TangentY;
	FVector Captured = (C.CaptureOrigin - Pc).GetSafeNormal();
	const bool bTangentX = Tangent(1, 0, TangentX);
	const bool bTangentY = Tangent(0, 1, TangentY);
	if (bTangentX && bTangentY)
	{
		const FVector Cross = FVector::CrossProduct(TangentX, TangentY);
		if (Cross.SizeSquared() > 1.e-8)
		{
			Captured = Cross.GetUnsafeNormal() * (FVector::DotProduct(Cross, C.CaptureOrigin - Pc) >= 0.0 ? 1.0 : -1.0);
		}
	}

	// The same surface: facing the same way, and the sample on it within the tolerance plus its own sampling error (the
	// jitter of its ray across a texel of its own scan, which moves it off its surface by up to sqrt(2) jitter texels'
	// width times the sine between the surface's normal and its capture's axis).
	if (FVector::DotProduct(N, Captured) < 0.5)
	{
		return false;
	}
	const double OwnTexel = Raw * 2.0 * O.TanHalfFOV.X / FMath::Max(Own.Width, 1);
	const double AxisCos = FVector::DotProduct(N, O.CaptureForward);
	const double OwnError = UE_SQRT_2 * Own.SampleJitter * OwnTexel * FMath::Sqrt(FMath::Max(0.0, 1.0 - AxisCos * AxisCos));
	// The distance to the captured surface: to the plane through Pc with the captured normal, or to the plane with the point's
	// own normal through the centre texel or one of its four neighbours (in range), the nearest: within a texel the captured
	// sample may lie on the next face of the same surface (a step, an edge), while the point lies on the other.
	double Dist = FMath::Abs(FVector::DotProduct(Sample - Pc, Captured));
	const int32 Offsets[5][2] = { { 0, 0 }, { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
	for (const auto& Off : Offsets)
	{
		const int32 Tx = X + Off[0];
		const int32 Ty = Y + Off[1];
		if (Tx < 0 || Tx >= W || Ty < 0 || Ty >= H)
		{
			continue;
		}
		const double Zk = DepthAt(Tx, Ty);
		if (Valid(Zk))
		{
			Dist = FMath::Min(Dist, FMath::Abs(FVector::DotProduct(Sample - Unproject(Tx, Ty, Zk), N)));
		}
	}
	if (Dist > Tolerance + OwnError)
	{
		return false;
	}

	// Dense enough: the spacing of the two scans on the surface at the point, in world units.
	const double OwnThin = Own.NearThinningDistance > 0.f ? FMath::Max(1.0, Own.NearThinningDistance / FMath::Max(Raw, 1.0)) : 1.0;
	const double NewThin = Newer.NearThinningDistance > 0.f ? FMath::Max(1.0, Newer.NearThinningDistance / FMath::Max(D, 1.0)) : 1.0;
	const double OwnCos = FMath::Max(FMath::Abs(FVector::DotProduct(N, (Sample - O.CaptureOrigin).GetSafeNormal())), 0.02);
	const double NewCos = FMath::Max(FMath::Abs(FVector::DotProduct(N, V.GetSafeNormal())), 0.02);
	const double OwnSpacing = OwnTexel * OwnThin / OwnCos;
	const double NewSpacing = D * 2.0 * C.TanHalfFOV.X / W * NewThin / NewCos;
	return NewSpacing <= Ratio * OwnSpacing;
}

float ULidarScanComponent::GetLinkGrowth(int32 ScanIndex) const
{
	const UWorld* World = GetWorld();
	for (const FLidarScanSlot& Slot : Slots)
	{
		if (Slot.IsActive() && Slot.ScanIndex == ScanIndex)
		{
			return LidarScanLinkTiming::Growth((World ? World->GetTimeSeconds() : Slot.StartWorldTime) - Slot.StartWorldTime, LinkSeconds);
		}
	}
	return -1.f;
}

void ULidarScanComponent::PushLinkGrowth(FLidarScanSlot& Slot, bool bForce)
{
	if (!Slot.IsActive() || !Slot.Points)
	{
		return;
	}
	const UWorld* World = GetWorld();
	const float Growth = LidarScanLinkTiming::Growth((World ? World->GetTimeSeconds() : Slot.StartWorldTime) - Slot.StartWorldTime, LinkSeconds);
	if (bForce || Growth != Slot.PushedLinkGrowth)
	{
		Slot.Points->SetVariableFloat(LidarScanParams::LinkGrowth, Growth);
		Slot.PushedLinkGrowth = Growth;
	}
}

bool ULidarScanComponent::GetLastScanLinks(TArray<FLidarLink>& OutLinks, TArray<float>& OutPointDepths, TArray<int32>& OutDegrees, int32& OutWidth) const
{
	OutLinks = LastLinks;
	OutPointDepths = LastLinkPointDepths;
	OutDegrees = LastLinkDegrees;
	OutWidth = LastLinkWidth;
	return LastLinkStats.ScanIndex != INDEX_NONE;
}

bool ULidarScanComponent::GetLastScanSamples(TArray<FVector>& OutPositions, TArray<int32>& OutChannels, int32& OutWidth, FLidarScanContext& OutContext) const
{
	OutPositions = LastSamplePositions;
	OutChannels = LastSampleChannels;
	OutWidth = LastLinkWidth;
	OutContext = LastSampleContext;
	return LastLinkStats.ScanIndex != INDEX_NONE && LastSamplePositions.Num() > 0;
}

bool ULidarScanComponent::GetLastScanSampleNormals(TArray<FVector>& OutNormals) const
{
	OutNormals = LastSampleNormals;
	return LastLinkStats.ScanIndex != INDEX_NONE && LastSampleNormals.Num() > 0;
}

UTextureRenderTarget2D* ULidarScanComponent::GetPlaceholderSampleTarget()
{
	if (!PlaceholderSampleTarget)
	{
		UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
		Target->RenderTargetFormat = RTF_RGBA32f;
		Target->ClearColor = FLinearColor(0.f, 0.f, 0.f, LidarScanLinks::UnwrittenW);
		Target->bAutoGenerateMips = false;
		Target->Filter = TF_Nearest;
		Target->bCanCreateUAV = true;
		Target->InitAutoFormat(1, 1);
		Target->UpdateResourceImmediate(true);
		PlaceholderSampleTarget = Target;
	}
	return PlaceholderSampleTarget;
}

int32 ULidarScanComponent::GetCapturedParticles(const FLidarScanSlot& Slot) const
{
	const UNiagaraComponent* Points = Slot.Points;
	const FNiagaraSystemInstanceControllerConstPtr Controller = Points ? Points->GetSystemInstanceController() : nullptr;
	const FNiagaraSystemInstance* Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
	if (!Instance)
	{
		return 0;
	}
	for (const FNiagaraEmitterInstanceRef& Emitter : Instance->GetEmitters())
	{
		if (Emitter->GetEmitterHandle().GetName() == LidarScanParams::CapturedEmitterName)
		{
			return Emitter->IsComplete() ? 0 : Emitter->GetNumParticles();
		}
	}
	return 0;
}

bool ULidarScanComponent::StartLinkSearch(FLidarScanSlot& Slot)
{
	UNiagaraComponent* Points = Slot.Points;
	UTextureRenderTarget2D* Depth = Slot.DepthTarget;
	if (!Points || !Depth)
	{
		return false;
	}

	// One readback per scan: a scan whose samples are not yet being read back when a newer scan starts gets no links.
	for (const TSharedPtr<FLidarLinkJob, ESPMode::ThreadSafe>& Older : LinkJobs)
	{
		if (Older->State == FLidarLinkJob::WaitingSpawn)
		{
			FLidarScanSlot* OlderSlot = Slots.FindByPredicate([&Older](const FLidarScanSlot& S) { return S.IsActive() && S.ScanIndex == Older->ScanIndex; });
			RejectLinks(OlderSlot, *Older, 0, TEXT("a newer scan started before its samples were read back"));
			Older->State = FLidarLinkJob::Failed;
		}
	}
	LinkJobs.RemoveAll([](const TSharedPtr<FLidarLinkJob, ESPMode::ThreadSafe>& Job) { return Job->State == FLidarLinkJob::Failed; });

	// The sample target: twice the capture's width (samples, then normals), float, cleared to "unwritten" before each scan.
	bool bCreated = false;
	const int32 Width = Depth->SizeX * 2;
	const int32 Height = Depth->SizeY;
	if (!Slot.SampleTarget || Slot.SampleTarget->SizeX != Width || Slot.SampleTarget->SizeY != Height)
	{
		UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
		Target->RenderTargetFormat = RTF_RGBA32f;
		Target->ClearColor = FLinearColor(0.f, 0.f, 0.f, LidarScanLinks::UnwrittenW);
		Target->bAutoGenerateMips = false;
		Target->Filter = TF_Nearest;
		Target->AddressX = TA_Clamp;
		Target->AddressY = TA_Clamp;
		Target->bCanCreateUAV = true;
		Target->InitAutoFormat(Width, Height);
		Target->UpdateResourceImmediate(true);
		Slot.SampleTarget = Target;
		bCreated = true;
	}
	else
	{
		Slot.SampleTarget->UpdateResourceImmediate(true);
	}
	Points->SetVariableTextureRenderTarget(LidarScanParams::SampleTarget, Slot.SampleTarget);
	Points->SetVariableBool(LidarScanParams::ExportSamples, true);

	TSharedPtr<FLidarLinkJob, ESPMode::ThreadSafe> Job = MakeShared<FLidarLinkJob, ESPMode::ThreadSafe>();
	Job->ScanIndex = Slot.Context.ScanIndex;
	Job->Context = Slot.Context;
	const UWorld* World = GetWorld();
	Job->StartRealTime = World ? World->GetRealTimeSeconds() : 0.0;
	Job->TargetResource = Slot.SampleTarget->GameThread_GetRenderTargetResource();

	FLidarLinkSearchInput& In = Job->Input;
	In.Width = Depth->SizeX;
	In.Height = Depth->SizeY;
	In.Origin = Slot.Context.CaptureOrigin;
	In.Forward = Slot.Context.CaptureForward;
	In.NearThinningDistance = FMath::Clamp(NearThinningDistance, 0.f, 1000.f);
	In.Neighbours = FMath::Clamp(LinkNeighbours, 0, 8);
	In.bGrid = LinkMode == ELidarLinkMode::Grid;
	In.MaxDistance = FMath::Clamp(LinkMaxDistance, 1.f, 1000.f);
	In.MinNormalDot = LinkMaxNormalAngle >= 180.f ? -2.f : FMath::Cos(FMath::DegreesToRadians(FMath::Clamp(LinkMaxNormalAngle, 0.f, 180.f)));
	In.MaxLinks = FMath::Clamp(MaxLinksPerScan, 0, 262144);
	LinkJobs.Add(Job);
	return bCreated;
}

void ULidarScanComponent::ReadBackSamples(int32 ScanIndex)
{
	for (const TSharedPtr<FLidarLinkJob, ESPMode::ThreadSafe>& Job : LinkJobs)
	{
		if (Job->ScanIndex == ScanIndex && Job->State == FLidarLinkJob::WaitingSpawn)
		{
			// One more frame, so the copy is queued after the frame that ran the spawn whatever the tick order.
			Job->CopyAfterFrame = GFrameCounter + 1;
		}
	}
}

void ULidarScanComponent::EnqueueSampleCopy(const TSharedPtr<FLidarLinkJob, ESPMode::ThreadSafe>& Job)
{
	// The copy runs on the render thread after everything queued before it, the spawn's writes included.
	Job->State = FLidarLinkJob::Copying;
	Job->Readback = MakeUnique<FRHIGPUTextureReadback>(TEXT("LidarScanLinks"));
	ENQUEUE_RENDER_COMMAND(LidarScanLinksReadback)([Job](FRHICommandListImmediate& RHICmdList)
	{
		FRHITexture* Texture = Job->TargetResource ? Job->TargetResource->GetRenderTargetTexture().GetReference() : nullptr;
		if (Texture)
		{
			Job->Readback->EnqueueCopy(RHICmdList, Texture);
		}
		else
		{
			Job->State = FLidarLinkJob::Failed;
		}
	});
}

void ULidarScanComponent::RejectLinks(FLidarScanSlot* Slot, const FLidarLinkJob& Job, int32 Points, const TCHAR* Why)
{
	++RejectedLinkScans;
	if (Slot && Slot->Points)
	{
		Slot->Points->SetVariableInt(LidarScanParams::LinkCount, 0);
	}
	LastLinkStats = FLidarLinkStats();
	LastLinkStats.ScanIndex = Job.ScanIndex;
	LastLinkStats.Points = Points;
	LastLinkStats.bRejected = true;
	LastLinkStats.Mode = Job.Input.bGrid ? ELidarLinkMode::Grid : ELidarLinkMode::Nearest;
	LastLinks.Reset();
	LastLinkPointDepths.Reset();
	LastLinkDegrees.Reset();
	LastSamplePositions.Reset();
	LastSampleChannels.Reset();
	LastSampleNormals.Reset();
	UE_LOG(LogLidarScan, Warning, TEXT("%s: scan %d gets no lines: %s."), *GetName(), Job.ScanIndex, Why);
}

bool ULidarScanComponent::TickLinkSearches()
{
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetRealTimeSeconds() : 0.0;
	for (int32 Index = 0; Index < LinkJobs.Num();)
	{
		const TSharedPtr<FLidarLinkJob, ESPMode::ThreadSafe> Job = LinkJobs[Index];
		FLidarScanSlot* Slot = Slots.FindByPredicate([&Job](const FLidarScanSlot& S)
		{
			return S.IsActive() && !S.IsFadingOut() && S.ScanIndex == Job->ScanIndex;
		});
		const int32 State = Job->State;
		bool bRemove = false;

		if (State == FLidarLinkJob::Searching)
		{
			// The worker thread holds the job; wait for it even if the scan is gone.
		}
		else if (!Slot)
		{
			// The scan is gone (slot reused, cleared): whatever this job holds is dropped and touches nothing.
			++DiscardedLinkResults;
			bRemove = true;
		}
		else if (State == FLidarLinkJob::WaitingSpawn || State == FLidarLinkJob::Copying)
		{
			if (Now - Job->StartRealTime > LidarScanLinkTiming::ReadbackTimeoutSeconds)
			{
				RejectLinks(Slot, *Job, 0, TEXT("its samples were not read back in time"));
				bRemove = true;
			}
			else if (State == FLidarLinkJob::WaitingSpawn)
			{
				if (Job->CopyAfterFrame > 0 && GFrameCounter >= Job->CopyAfterFrame)
				{
					EnqueueSampleCopy(Job);
				}
			}
			else if (!Job->bPollInFlight)
			{
				Job->bPollInFlight = true;
				ENQUEUE_RENDER_COMMAND(LidarScanLinksPoll)([Job](FRHICommandListImmediate&)
				{
					if (Job->State == FLidarLinkJob::Copying && Job->Readback && Job->Readback->IsReady())
					{
						int32 RowPitch = 0;
						const float* Data = static_cast<const float*>(Job->Readback->Lock(RowPitch));
						FLidarLinkSearchInput& In = Job->Input;
						if (Data && RowPitch >= In.Width * 2)
						{
							In.Samples.SetNumUninitialized(In.Width * In.Height);
							In.Normals.SetNumUninitialized(In.Width * In.Height);
							for (int32 Y = 0; Y < In.Height; ++Y)
							{
								const float* Row = Data + static_cast<int64>(Y) * RowPitch * 4;
								for (int32 X = 0; X < In.Width; ++X)
								{
									const float* S = Row + X * 4;
									const float* N = Row + (In.Width + X) * 4;
									In.Samples[Y * In.Width + X] = FVector4f(S[0], S[1], S[2], S[3]);
									In.Normals[Y * In.Width + X] = FVector3f(N[0], N[1], N[2]);
								}
							}
							Job->State = FLidarLinkJob::Copied;
						}
						else
						{
							Job->State = FLidarLinkJob::Failed;
						}
						Job->Readback->Unlock();
					}
					Job->bPollInFlight = false;
				});
			}
		}
		else if (State == FLidarLinkJob::Copied)
		{
			// The live samples read back must be exactly the points the scan spawned, or the scan gets no links.
			if (Job->CopiedRealTime < 0.0)
			{
				Job->CopiedRealTime = Now;
			}
			int32 Live = 0;
			for (const FVector4f& Sample : Job->Input.Samples)
			{
				Live += Sample.W >= 0.f ? 1 : 0;
			}
			const int32 Captured = GetCapturedParticles(*Slot);
			if (Live == Captured)
			{
				Job->State = FLidarLinkJob::Searching;
				UE::Tasks::Launch(UE_SOURCE_LOCATION, [Job]()
				{
					LidarScanLinks::Find(Job->Input, Job->Output);
					Job->State = FLidarLinkJob::Done;
				});
			}
			else if (Now - Job->CopiedRealTime > LidarScanLinkTiming::CountMatchSeconds)
			{
				int32 Unwritten = 0, Dead = 0;
				for (const FVector4f& Sample : Job->Input.Samples)
				{
					Unwritten += Sample.W <= LidarScanLinks::UnwrittenW + 0.5f ? 1 : 0;
					Dead += (Sample.W < 0.f && Sample.W > LidarScanLinks::UnwrittenW + 0.5f) ? 1 : 0;
				}
				const FVector4f First = Job->Input.Samples.Num() > 0 ? Job->Input.Samples[Job->Input.Samples.Num() / 2] : FVector4f();
				RejectLinks(Slot, *Job, Live, *FString::Printf(TEXT("%d live samples read back against %d captured points (%d texels unwritten, %d without a point; middle texel %.1f %.1f %.1f %.1f)"),
					Live, Captured, Unwritten, Dead, First.X, First.Y, First.Z, First.W));
				bRemove = true;
			}
		}
		else if (State == FLidarLinkJob::Done)
		{
			if (Job->DoneRealTime < 0.0)
			{
				Job->DoneRealTime = Now;
			}
			if (Now - Job->DoneRealTime >= FMath::Clamp(LinkResultDelaySeconds, 0.f, 10.f))
			{
				const FLidarLinkSearchOutput& Out = Job->Output;
				UNiagaraComponent* Points = Slot->Points;
				UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayPosition(Points, LidarScanParams::LinkStarts, Out.Starts);
				UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayPosition(Points, LidarScanParams::LinkEnds, Out.Ends);
				UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayColor(Points, LidarScanParams::LinkStartNormals, Out.StartNormals);
				UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayColor(Points, LidarScanParams::LinkEndNormals, Out.EndNormals);
				Points->SetVariableInt(LidarScanParams::LinkCount, Out.Starts.Num());

				LastLinkStats = FLidarLinkStats();
				LastLinkStats.ScanIndex = Job->ScanIndex;
				LastLinkStats.Points = Out.Points;
				LastLinkStats.Links = Out.Starts.Num();
				LastLinkStats.Dropped = Out.Dropped;
				LastLinkStats.MaxDegree = Out.MaxDegree;
				LastLinkStats.LongestLink = Out.Longest;
				LastLinkStats.SearchMilliseconds = static_cast<float>(Out.Milliseconds);
				LastLinkStats.ReadySeconds = static_cast<float>(Now - Job->StartRealTime);
				LastLinkStats.UnwrittenTexels = Out.Unwritten;
				LastLinkStats.Mode = Job->Input.bGrid ? ELidarLinkMode::Grid : ELidarLinkMode::Nearest;
				LastLinkStats.FirstDroppedTexel = Out.FirstDroppedTexel;
				LastLinks.SetNum(Out.Starts.Num());
				for (int32 Link = 0; Link < Out.Starts.Num(); ++Link)
				{
					FLidarLink& L = LastLinks[Link];
					L.Start = Out.Starts[Link];
					L.End = Out.Ends[Link];
					L.StartTexel = Out.StartTexels[Link];
					L.EndTexel = Out.EndTexels[Link];
					L.StartChannel = FMath::RoundToInt32(Out.StartNormals[Link].A);
					L.EndChannel = FMath::RoundToInt32(Out.EndNormals[Link].A);
					L.StartNormal = FVector(Out.StartNormals[Link].R, Out.StartNormals[Link].G, Out.StartNormals[Link].B);
					L.EndNormal = FVector(Out.EndNormals[Link].R, Out.EndNormals[Link].G, Out.EndNormals[Link].B);
				}
				LastLinkPointDepths = Out.PointDepths;
				LastLinkDegrees.SetNum(Out.Degrees.Num());
				for (int32 Texel = 0; Texel < Out.Degrees.Num(); ++Texel)
				{
					LastLinkDegrees[Texel] = Out.Degrees[Texel];
				}
				const int32 Texels = Job->Input.Samples.Num();
				LastSamplePositions.SetNumUninitialized(Texels);
				LastSampleChannels.SetNumUninitialized(Texels);
				LastSampleNormals.SetNumUninitialized(Texels);
				for (int32 Texel = 0; Texel < Texels; ++Texel)
				{
					const FVector4f& Sample = Job->Input.Samples[Texel];
					LastSamplePositions[Texel] = FVector(Sample.X, Sample.Y, Sample.Z);
					LastSampleChannels[Texel] = FMath::RoundToInt32(Sample.W);
					LastSampleNormals[Texel] = Job->Input.Normals.IsValidIndex(Texel) ? FVector(Job->Input.Normals[Texel]) : FVector::ZeroVector;
				}
				LastSampleContext = Job->Context;
				LastLinkWidth = Job->Input.Width;

				if (Out.Dropped > 0)
				{
					UE_LOG(LogLidarScan, Warning, TEXT("%s: scan %d dropped %d links over the cap of %d per scan."),
						*GetName(), Job->ScanIndex, Out.Dropped, Job->Input.MaxLinks);
				}
				UE_LOG(LogLidarScan, Log, TEXT("%s: scan %d links: %d points, %d links (%d dropped), at most %d per point, longest %.1f cm, %d texels unwritten, search %.2f ms, ready %.3f s after the scan."),
					*GetName(), Job->ScanIndex, Out.Points, Out.Starts.Num(), Out.Dropped, Out.MaxDegree, Out.Longest, Out.Unwritten, Out.Milliseconds, Now - Job->StartRealTime);
				bRemove = true;
			}
		}
		else if (State == FLidarLinkJob::Failed)
		{
			RejectLinks(Slot, *Job, 0, TEXT("its samples could not be read back"));
			bRemove = true;
		}

		if (bRemove)
		{
			LinkJobs.RemoveAt(Index);
		}
		else
		{
			++Index;
		}
	}
	return LinkJobs.Num() > 0;
}
