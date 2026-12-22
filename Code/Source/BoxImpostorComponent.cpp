#include "BoxImpostorComponent.h"
#include "ImpostorMath.h"
#include "Tools/BoxCapturePolicy.h"
#include <optional>
#include <algorithm>
#include <map>
#include <tuple>
#include <cmath>
#include "Tools/VolumeOptimization.h"
#include "Tools/WeakProxyCache.h"
#include <AzCore/Component/NonUniformScaleBus.h>
#include <AzCore/Asset/AssetManagerBus.h>
#include <AzCore/Asset/AssetManager.h>
#include <AzCore/IO/Path/Path.h>
#include <Atom/RPI.Public/Image/StreamingImage.h>
#include <AzCore/Component/TransformBus.h>
#include <AzCore/Console/IConsole.h>
#include <AzCore/Interface/Interface.h>
#include <AzCore/Serialization/SerializeContext.h>
#include <AzCore/Serialization/EditContext.h>
#include <Atom/RPI.Public/Scene.h>
#include <Atom/RPI.Public/RenderPipeline.h>
#include <Atom/RPI.Public/Pass/Pass.h>
#include <Atom/RPI.Public/Pass/PassAttachment.h>
#include <Atom/RPI.Reflect/Pass/PassTemplate.h>
#include <Atom/RPI.Public/View.h>
#include <Atom/RPI.Reflect/Model/ModelAssetCreator.h>
#include <Atom/RPI.Reflect/Model/ModelLodAssetCreator.h>
#include <Atom/RPI.Reflect/Buffer/BufferAssetCreator.h>
#include <AtomLyIntegration/CommonFeatures/Mesh/MeshComponentBus.h>

namespace BoxImpostor
{
    AZ_CVAR(bool, boximpostor_enableLod, true, nullptr, AZ::ConsoleFunctorFlags::Null,
        "Enable intermediate voxel mesh LODs. Disable for direct mesh-to-billboard switching.");
    AZ_CVAR(bool, boximpostor_tightProxy, true, nullptr, AZ::ConsoleFunctorFlags::Null,
        "Use a fitted box with conservative depth for volumetric billboards.");

    void Settings::Reflect(AZ::ReflectContext* context)
    {
        auto* sc=azrtti_cast<AZ::SerializeContext*>(context); if(!sc) return;
        sc->Class<Settings>()->Version(58)
            ->Field("SharedCornerDepth", &Settings::m_sharedCornerDepth)
            ->Field("ConnectedSurfaceResolution", &Settings::m_connectedSurfaceResolution)
            ->Field("ConnectedDetailPercent", &Settings::m_connectedDetailPercent)
            ->Field("StreamAutomaticMaterial", &Settings::m_streamAutomaticMaterial)
            ->Field("BatchByTerrainCell", &Settings::m_batchByTerrainCell)
            ->Field("FarBillboard", &Settings::m_farBillboard)
            ->Field("BakedTextureBytes", &Settings::m_bakedTextureBytes)
            ->Field("SkipEmptySpace", &Settings::m_skipEmptySpace)
            ->Field("LimitSceneDepth", &Settings::m_limitSceneDepth)
            ->Field("PackOccupiedBricks", &Settings::m_packOccupiedBricks)
            ->Field("CompactLighting", &Settings::m_compactLighting)
            ->Field("DetailScreenHeight", &Settings::m_detailScreenHeight)
            ->Field("DetailBudgetMiB", &Settings::m_detailBudgetMiB)
            ->Field("VolumeDebug", &Settings::m_volumeDebug)
            ->Field("NormalFilteringStrength", &Settings::m_normalFilteringStrength)
            ->Field("Type", &Settings::m_type)->Field("TierId", &Settings::m_tierId)
            ->Field("Method",&Settings::m_method)->Field("Grid",&Settings::m_grid)
            ->Field("Resolution",&Settings::m_resolution)->Field("Hemisphere",&Settings::m_hemisphere)
            ->Field("VoxelResolution", &Settings::m_voxelResolution)
            ->Field("LightweightMidpoint", &Settings::m_lightweightMidpoint)
            ->Field("LightweightExtraLayers", &Settings::m_lightweightExtraLayers)
            ->Field("MidpointCapture", &Settings::m_midpointCapture)
            ->Field("CaptureSlabs", &Settings::m_captureSlabs)
            ->Field("ExtraLongAxisLayers", &Settings::m_extraLongAxisLayers)
            ->Field("BlendFoliage", &Settings::m_blendFoliage)
            ->Field("PaletteCompression", &Settings::m_paletteCompression)
            ->Field("StreamVolumeChunks", &Settings::m_streamVolumeChunks)
            ->Field("ChunkGrid", &Settings::m_chunkGrid)
            ->Field("GaussianSpread", &Settings::m_gaussianSpread)
            ->Field("GaussianOpacity", &Settings::m_gaussianOpacity)
            ->Field("GaussianSpecular", &Settings::m_gaussianSpecular)
            ->Field("GaussianSpecularWidth", &Settings::m_gaussianSpecularWidth)
            ->Field("GaussianSunStrength", &Settings::m_gaussianSunStrength)
            ->Field("GaussianGradientLighting", &Settings::m_gaussianGradientLighting)
            ->Field("CaptureHiddenBranches", &Settings::m_captureHiddenBranches)
            ->Field("GaussianNearest", &Settings::m_gaussianNearest)
            ->Field("SurfaceCenterGuide", &Settings::m_surfaceCenterGuide)
            ->Field("GaussianOpacityCleanup", &Settings::m_gaussianOpacityCleanup)
            ->Field("Padding",&Settings::m_padding)->Field("AlphaCutoff",&Settings::m_alphaCutoff)
            ->Field("Threshold",&Settings::m_threshold)->Field("Hysteresis",&Settings::m_hysteresis)
            ->Field("SixViewBox", &Settings::m_sixViewBox)
            ->Field("PairScales", &Settings::m_pairScales)
            ->Field("BoxCaptureLayout", &Settings::m_captureLayout)
            ->Field("SixViewUseFill", &Settings::m_sixViewUseFill)
            ->Field("CaptureSecondDepth", &Settings::m_captureSecondDepth)
            ->Field("PackedMidpointDepth", &Settings::m_packedMidpointDepth)
            ->Field("SparseSurfaceBake", &Settings::m_sparseSurfaceBake)
            ->Field("SupplementalPatches", &Settings::m_supplementalPatches)
            ->Field("SurfaceFootprintScale", &Settings::m_surfaceFootprintScale)
            ->Field("DepthSmoothing", &Settings::m_depthSmoothing)
            ->Field("CaptureOwnership", &Settings::m_captureOwnership)
            ->Field("SourceSurfaceCoverage", &Settings::m_sourceSurfaceCoverage)
            ->Field("CompactCaptureAtlas", &Settings::m_compactCaptureAtlas)
            ->Field("CaptureColors", &Settings::m_captureColors)
            ->Field("FitProxyStrips", &Settings::m_fitProxyStrips)
            ->Field("SharedSurfaceEarlyDepth", &Settings::m_sharedSurfaceEarlyDepth)
            ->Field("FoliageCoverage", &Settings::m_foliageCoverage)
            ->Field("DynamicFoliageLighting", &Settings::m_dynamicFoliageLighting)
            ->Field("FoliageVolumeLighting", &Settings::m_foliageVolumeLighting)
            ->Field("FoliageVolumeStrength", &Settings::m_foliageVolumeStrength)
            ->Field("FoliageTransmission", &Settings::m_foliageTransmission)
            ->Field("FoliageSkyFill", &Settings::m_foliageSkyFill)
            ->Field("FoliageSunStrength", &Settings::m_foliageSunStrength)
            ->Field("FoliageLightingDebug", &Settings::m_foliageLightingDebug)
            ->Field("BakeOriginalLighting", &Settings::m_bakeOriginalLighting)
            ->Field("BakedLightingExposure", &Settings::m_bakedLightingExposure)
            ->Field("SharedSceneDepth", &Settings::m_sharedSceneDepth)
            ->Field("BoxSpecularStrength", &Settings::m_boxSpecularStrength)
            ->Field("BoxRoughness", &Settings::m_boxRoughness)
            ->Field("CachedSunShadow", &Settings::m_cachedSunShadow)
            ->Field("CastSceneShadows", &Settings::m_castSceneShadows)
            ->Field("SceneShadowCoverage", &Settings::m_sceneShadowCoverage)
            ->Field("FastShadowReconstruction", &Settings::m_fastShadowReconstruction)
            ->Field("ShowPanelOutlines", &Settings::m_showPanelOutlines)
            ->Field("ShowRayWork", &Settings::m_showRayWork)
            ->Field("SceneShadowDistance", &Settings::m_sceneShadowDistance)
            ->Field("ShadowSun", &Settings::m_shadowSun)
            ->Field("ShadowStrength", &Settings::m_shadowStrength)
            ->Field("ShadowBias", &Settings::m_shadowBias)
            ->Field("UsePackedDepth", &Settings::m_usePackedDepth)
            ->Field("PackedLayerLimit", &Settings::m_packedLayerLimit)
            ->Field("PeelSeparation", &Settings::m_peelSeparation)
            ->Field("SecondDepthDivisor", &Settings::m_secondDepthDivisor)
            ->Field("RepairRadius", &Settings::m_repairRadius)
            ->Field("RepairTolerance", &Settings::m_repairTolerance)
            ->Field("DepthSearchDensity", &Settings::m_depthSearchDensity)
            ->Field("RepairDebug", &Settings::m_repairDebug)
            ->Field("UseVoxelLod",&Settings::m_useVoxelLod)->Field("VoxelModel",&Settings::m_voxelModel)
            ->Field("SurfaceModel", &Settings::m_surfaceModel)
            ->Field("BillboardThreshold",&Settings::m_billboardThreshold)
            ->Field("Center",&Settings::m_center)->Field("Radius",&Settings::m_radius)
            ->Field("SourceModel",&Settings::m_sourceModel)->Field("Output",&Settings::m_output)->Field("Material",&Settings::m_material);
        if(auto* ec=sc->GetEditContext())
        {
            ec->Class<Settings>("LOD tier", "")
                ->ClassElement(AZ::Edit::ClassElements::EditorData, "")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::LodEditorVisibility)
                ->DataElement(AZ::Edit::UIHandlers::ComboBox, &Settings::m_type, "Type", "Provided by Eight-corner Box Impostor")
                ->EnumAttribute(TierType::SixViewBox, "Eight-corner Box Impostor")
                ->Attribute(AZ::Edit::Attributes::ReadOnly, true)
                ->Attribute(AZ::Edit::Attributes::ChangeNotify, AZ::Edit::PropertyRefreshLevels::EntireTree)
                ->DataElement(0, &Settings::m_batchByTerrainCell, "Batch in terrain cells [Live]", "Group compatible shared-surface instances in 64-meter terrain cells when this tier is active. Requires Atom mesh instancing.")
                ->DataElement(0, &Settings::m_threshold, "Screen height [Live]", "Enter this tier below this fraction of screen height. List nearer tiers first.")
                ->Attribute(AZ::Edit::Attributes::Min, 0.0001f)->Attribute(AZ::Edit::Attributes::Max, 1.f)
                ->ClassElement(AZ::Edit::ClassElements::Group, "Capture / Bake")
                ->Attribute(AZ::Edit::Attributes::AutoExpand, true)
                ->DataElement(AZ::Edit::UIHandlers::ComboBox, &Settings::m_captureLayout, "Capture layout [Bake]", "Choose six faces, eight corners or all fourteen views. All new bakes use the connected surface atlas. Existing legacy bakes remain usable until rebaked.")
                ->EnumAttribute(BoxCaptureLayout::SourceConnectedFaces6, "Shared surface atlas (6 faces)")
                ->EnumAttribute(BoxCaptureLayout::SourceConnectedCorners8, "Shared surface atlas (8 corners)")
                ->EnumAttribute(BoxCaptureLayout::SourceConnectedAtlas, "Shared surface atlas (14 views)")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SixViewVisibility)
                ->Attribute(AZ::Edit::Attributes::ChangeNotify, &Settings::OnCaptureLayoutChanged)
                ->DataElement(0, &Settings::m_resolution, "Tile resolution [Bake]",
                    "Pixels per side of a captured view. Higher values increase bake time and temporary Editor memory.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::CaptureVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 64u)->Attribute(AZ::Edit::Attributes::Max, &Settings::MaxTileResolution)
                ->DataElement(0, &Settings::m_farBillboard, "Simple far billboard [Live]", "Display the closest face image on a camera-facing plane. No reconstructed surface or scene shadows. Requires six-face or fourteen-view source-connected content.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->DataElement(0, &Settings::m_connectedDetailPercent, "Surface detail (%) [Bake]", "Controls the connected surface section budget independently of capture resolution. Lower values reduce depth traversal work.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 10u)->Attribute(AZ::Edit::Attributes::Max, 100u)
                ->DataElement(0, &Settings::m_padding, "Padding [Bake]", "Extra space around the model in the capture.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::CaptureVisibility)
                ->DataElement(0, &Settings::m_alphaCutoff, "Alpha threshold [Bake]", "")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::CaptureVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.01f)->Attribute(AZ::Edit::Attributes::Max, 1.f)
                ->DataElement(0, &Settings::m_foliageCoverage, "Foliage mode [Bake]", "Preserve thin alpha-tested leaf surfaces using the existing shared surface atlas budget. Applies only to cutout assets; rebake required.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->DataElement(0, &Settings::m_grid, "Frame grid [Bake]", "Views per row and column. A grid of 8 captures 64 views.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::OctahedralVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 2u)->Attribute(AZ::Edit::Attributes::Max, 16u)
                ->DataElement(0, &Settings::m_hemisphere, "Upper hemisphere [Bake]", "Capture only views above the object.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::OctahedralVisibility)
                ->DataElement(0, &Settings::m_voxelResolution, "Voxel resolution [Bake]",
                    "Base grid resolution. Higher values increase texture memory for volume tiers and geometry for voxel meshes.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::VoxelResolutionVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 4u)->Attribute(AZ::Edit::Attributes::Max, &Settings::MaxVoxelResolution)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_gaussianSpread, "Gaussian spread [Bake]",
                    "Splat width for the next bake. Zero stores captured coverage directly. One uses the standard Gaussian spread.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::GaussianSettingsVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.f)->Attribute(AZ::Edit::Attributes::Max, 1.f)
                ->Attribute(AZ::Edit::Attributes::Step, 0.05f)
                ->DataElement(0, &Settings::m_captureHiddenBranches, "Capture hidden branches [Bake]",
                    "Add 16 views of opaque material slots to recover branches hidden behind leaves. Rebake to apply.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::LightweightSettingsVisibility)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_gaussianOpacityCleanup, "Gaussian opacity cleanup [Bake]",
                    "After spreading, reduce opacity above the captured coverage. One removes all excess opacity. Rebake to apply.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::GaussianSettingsVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.f)->Attribute(AZ::Edit::Attributes::Max, 1.f)
                ->Attribute(AZ::Edit::Attributes::Step, 0.05f)
                ->DataElement(0, &Settings::m_midpointCapture, "Midpoint capture [Bake]",
                    "Capture only the near half from each direction. Turn off for two views of every slab.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SliceSettingsVisibility)
                ->DataElement(0, &Settings::m_captureSlabs, "Capture slabs [Bake]",
                    "Number of slabs spanning each axis before midpoint capture. Zero matches Voxel resolution.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SliceSettingsVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0u)->Attribute(AZ::Edit::Attributes::Max, &Settings::MaxVoxelResolution)
                ->DataElement(0, &Settings::m_extraLongAxisLayers, "Extra long-axis layers [Bake]",
                    "Store twice as many texture layers along the model's longest axis. Turn off to reduce texture storage.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SliceSettingsVisibility)
                ->DataElement(0, &Settings::m_lightweightMidpoint, "Midpoint capture [Bake]",
                    "Capture only the camera-facing half from each orbit direction. Rebake to apply.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::LightweightSettingsVisibility)
                ->DataElement(0, &Settings::m_lightweightExtraLayers, "Extra long-axis layers [Bake]",
                    "Double the voxel grid along the longest local axis. Rebake to apply.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::LightweightSettingsVisibility)
                ->ClassElement(AZ::Edit::ClassElements::Group, "Surface reconstruction")
                ->Attribute(AZ::Edit::Attributes::AutoExpand, false)
                ->DataElement(0, &Settings::m_surfaceCenterGuide, "Surface center guide [Bake/Live]",
                    "Use baked opacity-weighted positions to reconstruct samples within voxels. Rebake older assets to enable. Uses interpolation while enabled. Adds sampling work without another texture.")
                    ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::GaussianSettingsVisibility)
                ->ClassElement(AZ::Edit::ClassElements::Group, "Lighting")
                ->Attribute(AZ::Edit::Attributes::AutoExpand, true)
                ->DataElement(0, &Settings::m_bakeOriginalLighting, "Bake source lighting into color [Bake]", "Shared surface only. Bake the selected sun, scene diffuse IBL and alpha-tested self-shadow into the color atlas. Static lighting; rebake if lighting or object orientation changes. No separate shadow texture.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->DataElement(0, &Settings::m_dynamicFoliageLighting, "Dynamic foliage lighting [Bake/Live]", "Use captured shading normals, roughness and reflection occlusion, plus live sun and sky lighting. Rebake foliage once to capture material data. Baked source lighting takes priority.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->DataElement(0, &Settings::m_foliageVolumeLighting, "Volume lighting visibility [Bake/Live]", "Bake six directional visibility values from a temporary 64-cubed alpha-aware density grid. Dynamic foliage only. Enable and rebake once; live toggle thereafter. No additional textures.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_foliageVolumeStrength, "Volume lighting strength [Live]", "Blend the directional light visibility and sky attenuation with the previous foliage lighting. Zero restores the previous lighting.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.f)->Attribute(AZ::Edit::Attributes::Max, 1.f)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_foliageTransmission, "Leaf transmission [Live]", "Live: sunlight passing through thin leaves. Does not brighten bark or solid objects.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.f)->Attribute(AZ::Edit::Attributes::Max, 1.f)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_foliageSkyFill, "Leaf sky fill [Live]", "Live: environment light contribution from the opposite face of thin leaves.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.f)->Attribute(AZ::Edit::Attributes::Max, 1.f)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_foliageSunStrength, "Foliage sun strength [Live]", "Live directional sunlight only. Does not amplify sky or base color. 1 is nominal scene intensity.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.f)->Attribute(AZ::Edit::Attributes::Max, 4.f)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_boxSpecularStrength, "Specular strength [Live]", "Live sunlight and environment highlights using captured normals. Zero restores diffuse-only lighting. No rebake or new textures. A shared dielectric response, not captured per-material metalness.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SixViewVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.f)->Attribute(AZ::Edit::Attributes::Max, 2.f)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_boxRoughness, "Surface roughness [Live]", "Live highlight width. Lower is sharper/glossier; higher is softer/matte. Shared by the box-view impostor; try 0.5 first.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SixViewVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, .06f)->Attribute(AZ::Edit::Attributes::Max, 1.f)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_bakedLightingExposure, "Baked lighting exposure [Live]", "Live brightness correction for baked source lighting. +1 doubles linear lighting; 0 preserves the exact bake. No rebake or additional textures.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, -2.f)->Attribute(AZ::Edit::Attributes::Max, 4.f)
                ->DataElement(0, &Settings::m_castSceneShadows, "Cast scene shadows [Live]", "Render reconstructed shared-surface depth into the engine shadow maps. Works with moving sunlight, terrain and other receivers. Off removes the shadow draw item; no rebake or additional textures.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->DataElement(0, &Settings::m_fastShadowReconstruction, "Simplified shadow reconstruction [Live]", "Cheaper ray/foliage intersection on connected foliage atlases. Keeps the same coverage mask and full-precision positions. Off retains the original shadow path, including important objects.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->DataElement(0, &Settings::m_showRayWork, "Show overdraw / ray work [Live]", "Debug the fitted panel: green/yellow = surface hit, dark/bright red = missed ray with low/high BVH work. This is per-impostor potential ray work, not accumulated scene overdraw or real GPU time. Turn off for normal rendering.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->DataElement(0, &Settings::m_showPanelOutlines, "Show panel outlines [Live]", "Debug overlay showing the actual fitted card/strip perimeters in cyan. Turn off for normal rendering. Does not affect scene shadows.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_sceneShadowCoverage, "Scene shadow coverage [Live]", "1 = full shadow, 0 = no shadow. Intermediate values approximate sunlight transmission with ordered shadow-map coverage. Use filtered shadows (PCF/ESM+PCF); no rebake or extra textures.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.f)->Attribute(AZ::Edit::Attributes::Max, 1.f)
                ->DataElement(0, &Settings::m_sceneShadowDistance, "Scene shadow distance (m) [Live]", "Maximum camera distance for this impostor to cast scene shadows. Zero means unlimited, for important landmarks. Uses a 10% hysteresis band. No rebake.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.f)
                ->DataElement(0, &Settings::m_cachedSunShadow, "Bake cached self-shadow [Bake/Live]", "Opaque assets only. Bake a fixed 128x128 object-local sun depth map, approximately 0.125 MiB. Select the sun entity below. Rebake when the sun or object orientation changes. No per-frame shadow ray tracing.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SixViewVisibility)
                ->DataElement(0, &Settings::m_shadowSun, "Shadow sun entity [Bake]", "Directional light used when baking the cache. Its current direction is converted to object space. Does not include other scene objects.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SixViewVisibility)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_shadowStrength, "Self-shadow strength [Bake/Live]", "Live direct sunlight attenuation. Zero disables the effect. Ambient and environment reflections are not darkened.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SixViewVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.f)->Attribute(AZ::Edit::Attributes::Max, 1.f)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_shadowBias, "Self-shadow bias (texels) [Bake/Live]", "Live bias to reduce self-shadow speckling. Higher values can detach shadows. Start at 0.75.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SixViewVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.1f)->Attribute(AZ::Edit::Attributes::Max, 4.f)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_gaussianSpecular, "Gaussian specular strength [Live]",
                    "Adjust direct and environment highlights. Changes apply without rebaking.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::GaussianSettingsVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.f)->Attribute(AZ::Edit::Attributes::Max, 1.f)
                ->Attribute(AZ::Edit::Attributes::Step, 0.05f)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_gaussianSpecularWidth, "Gaussian highlight width [Live]",
                    "Scale specular roughness. Lower values narrow glints. Higher values broaden them. No rebake required.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::GaussianSettingsVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.25f)->Attribute(AZ::Edit::Attributes::Max, 2.f)
                ->Attribute(AZ::Edit::Attributes::Step, 0.05f)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_gaussianSunStrength, "Gaussian sun strength [Live]",
                    "Adjust direct diffuse light from directional lights. Changes apply without rebaking.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::GaussianSettingsVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.f)->Attribute(AZ::Edit::Attributes::Max, 1.f)
                ->Attribute(AZ::Edit::Attributes::Step, 0.05f)
                ->DataElement(0, &Settings::m_gaussianGradientLighting, "Gaussian gradient lighting [Live]",
                    "Use hit position and light direction for broad lighting without sampling voxel normals. No rebake required.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::GaussianSettingsVisibility)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_normalFilteringStrength, "Normal filtering strength [Live]", "Live: zero preserves captured roughness; one retains the previous variance broadening. Lower values may shimmer at distance.")
                ->Attribute(AZ::Edit::Attributes::Min,0.f)->Attribute(AZ::Edit::Attributes::Max,1.f)
                ->Attribute(AZ::Edit::Attributes::Visibility,&Settings::LightweightSettingsVisibility)
                ->ClassElement(AZ::Edit::ClassElements::Group, "Performance / Memory")
                ->Attribute(AZ::Edit::Attributes::AutoExpand, false)
                ->DataElement(0, &Settings::m_fitProxyStrips, "Fit billboard strips [Bake/Live]", "Fit eight horizontal proxy strips to the surface bounds or the far billboard silhouette. Live toggle after one rebake with this build. Reduces empty pixel shading; does not fill holes. Older bakes safely keep full strips until rebaked.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SixViewVisibility)
                ->DataElement(0, &Settings::m_sharedSurfaceEarlyDepth, "Early depth rejection [Bake/Live]", "Use conservative front depth bounds to reject pixels already occluded by scene depth. Requires shared surface bounds from a new bake. Live toggle; preserves reconstructed depth and alpha holes.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->DataElement(0, &Settings::m_sharedSceneDepth, "Scene depth search limit [Live]", "Use the existing opaque prepass depth snapshot to stop hidden searches. Automatically falls back on unsupported pipelines, orthographic views and MSAA > 1. No new texture.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->DataElement(AZ::Edit::UIHandlers::Slider, &Settings::m_gaussianOpacity, "Gaussian opacity scale [Live]",
                    "Scales density during rendering. Changes apply without rebaking.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::GaussianSettingsVisibility)
                ->Attribute(AZ::Edit::Attributes::Min, 0.05f)->Attribute(AZ::Edit::Attributes::Max, 2.f)
                ->Attribute(AZ::Edit::Attributes::Step, 0.05f)
                ->DataElement(0, &Settings::m_gaussianNearest, "Nearest voxel [Live]",
                    "Use point sampling for Gaussian volume textures. Changes apply without rebaking.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::GaussianSettingsVisibility)
                ->DataElement(0, &Settings::m_blendFoliage, "Blend foliage [Live]",
                    "Blend accumulated volume opacity into the scene to preserve thin coverage. Changes apply without rebaking.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::DensitySettingsVisibility)
                ->DataElement(0, &Settings::m_paletteCompression, "Compress color with palette [Bake]",
                    "Use up to 256 shared colors and keep 8-bit opacity per voxel. Reduces texture size but adds GPU sampling work. Rebake to apply.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::RefinementSettingsVisibility)
                ->DataElement(0, &Settings::m_chunkGrid, "Chunk grid [Bake]",
                    "Chunks per axis for streamed bakes. Five makes up to 125 chunks. Empty chunks are omitted. Smaller chunks reduce fine coverage at the same four-chunk memory budget. Rebake to apply.")
                ->Attribute(AZ::Edit::Attributes::Min, 3u)
                ->Attribute(AZ::Edit::Attributes::Max, 5u)
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::RefinementSettingsVisibility)
                ->DataElement(0, &Settings::m_skipEmptySpace, "Skip empty space [Bake/Live]",
                    "Jump over conservatively empty regions. Rebake once to prepare the occupancy lookup; then toggle live. Preserves the original sampling phase.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::LightweightSettingsVisibility)
                ->DataElement(0, &Settings::m_limitSceneDepth, "Stop behind scene geometry [Live]",
                    "Live limit using opaque scene depth in Blend foliage mode. Solid passes and unsupported depth formats safely keep the normal ray range. Does not cull transparent trees behind each other.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::LightweightSettingsVisibility)
                ->DataElement(0, &Settings::m_packOccupiedBricks, "Store only occupied bricks [Bake]",
                    "Rebake: pack occupied 8-cell bricks with filtering borders. Falls back to dense storage when packing would increase memory. Overrides palette compression. Uncheck and rebake to compare storage.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::LightweightSettingsVisibility)
                ->DataElement(0, &Settings::m_compactLighting, "Compact lighting data [Bake]",
                    "Rebake: half-resolution normals; color, opacity, material properties and surface-center positions retain full resolution. May soften highlights. Uncheck and rebake to restore full normal resolution.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::LightweightSettingsVisibility)
                ->DataElement(0, &Settings::m_detailScreenHeight, "Fine detail screen height [Live]",
                    "Live screen-height fraction needed to load streamed fine bricks. Unloads below 78% of this value to avoid flicker. Requires a streamed bake.")
                ->Attribute(AZ::Edit::Attributes::Min, 0.005f)->Attribute(AZ::Edit::Attributes::Max, 1.f)
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::LightweightSettingsVisibility)
                ->DataElement(0, &Settings::m_detailBudgetMiB, "Fine detail budget (MiB) [Live]",
                    "Live per-proxy fine-texture budget, up to four occupied bricks. Excludes the resident base textures, allocator overhead and temporary engine upload buffers. Shared assets reuse image storage.")
                ->Attribute(AZ::Edit::Attributes::Min, 1u)->Attribute(AZ::Edit::Attributes::Max, 256u)
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::LightweightSettingsVisibility)
                ->DataElement(0, &Settings::m_streamVolumeChunks, "Stream detail by screen size [Bake]",
                    "Bake a coarse fallback and an adjustable grid of occupied fine chunks. Loads up to four camera-facing chunks for large proxies. Requires even voxel resolution and overrides palette compression.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::DensitySettingsVisibility)
                ->ClassElement(AZ::Edit::ClassElements::Group, "Diagnostics")
                ->Attribute(AZ::Edit::Attributes::AutoExpand, false)
                ->DataElement(0, &Settings::m_captureColors, "Show capture colors [Live]", "Live diagnostic: colors the surface by the selected capture. Orbit to inspect view ownership. No rebake needed.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SixViewVisibility)
                ->DataElement(AZ::Edit::UIHandlers::ComboBox, &Settings::m_foliageLightingDebug, "Foliage lighting view [Live]", "Live diagnostic: isolate directional light, environment, reflections or leaf classification. Pink in lighting views means the bake uses static lighting.")
                ->EnumAttribute(FoliageLightingDebug::Combined,"Combined")
                ->EnumAttribute(FoliageLightingDebug::Directional,"Directional light only")
                ->EnumAttribute(FoliageLightingDebug::Sky,"Sky light only")
                ->EnumAttribute(FoliageLightingDebug::Reflections,"Reflections only")
                ->EnumAttribute(FoliageLightingDebug::LeafCoverage,"Leaf classification")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::SharedSurfaceVisibility)
                ->DataElement(AZ::Edit::UIHandlers::ComboBox, &Settings::m_volumeDebug, "Optimization debug view [Live]",
                    "Live unlit views. Ray work is a relative sample-count indicator, not GPU milliseconds. Scene depth marks rays shortened by opaque geometry.")
                ->EnumAttribute(VolumeDebug::BaseColor,"Base color")
                ->EnumAttribute(VolumeDebug::ShadingNormal,"Shading normal")
                ->EnumAttribute(VolumeDebug::CapturedRoughness,"Captured roughness")
                ->EnumAttribute(VolumeDebug::FilteredRoughness,"Filtered roughness")
                ->EnumAttribute(VolumeDebug::DiffuseOnly,"Diffuse only")
                ->EnumAttribute(VolumeDebug::SpecularOnly,"Specular only")
                ->EnumAttribute(VolumeDebug::Off,"Off")
                ->EnumAttribute(VolumeDebug::OccupiedBricks,"Occupied brick regions")
                ->EnumAttribute(VolumeDebug::LoadedDetail,"Loaded fine detail")
                ->EnumAttribute(VolumeDebug::RayWork,"Ray sample work")
                ->EnumAttribute(VolumeDebug::SceneDepthLimit,"Scene depth limit")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::LightweightSettingsVisibility)
                ->ClassElement(AZ::Edit::ClassElements::Group, "Baked assets")
                ->Attribute(AZ::Edit::Attributes::AutoExpand, false)
                ->DataElement(0, &Settings::m_output, "Output folder [Bake]", "Relative to project Assets.")
                ->DataElement(0, &Settings::m_material, "Baked material", "Assigned after Asset Processor finishes.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::CaptureVisibility)
                ->DataElement(0, &Settings::m_voxelModel, "Voxel model", "Assigned by Bake / Rebake. You can also assign a custom voxel mesh.")
                ->Attribute(AZ::Edit::Attributes::Visibility, &Settings::VoxelVisibility)
                ->Attribute(AZ::Edit::Attributes::ChangeNotify, &Settings::OnVoxelModelChanged);
        }
    }

    BakedLightingMode Settings::GetBakedLightingMode() const
    {
        if(!IsSourceConnectedCapture()||!m_material.IsReady()||static_cast<unsigned>(GetBakedBoxRenderLayout())<11)return BakedLightingMode::Unknown;
        const auto layout=m_material->GetMaterialPropertiesLayout();
        const auto& values=m_material->GetPropertyValues();
        const auto flag=[&](const char* name)
        {
            const auto index=layout->FindPropertyIndex(AZ::Name(name));
            return index.IsValid()&&values[index.GetIndex()].Is<bool>()&&values[index.GetIndex()].GetValue<bool>();
        };
        if(!flag("impostor.relight"))return BakedLightingMode::Static;
        if(flag("impostor.dynamicFoliageLighting"))return BakedLightingMode::DynamicFoliage;
        return flag("impostor.surfaceCutout")?BakedLightingMode::LegacyFoliage:BakedLightingMode::Dynamic;
    }

    AZ::Crc32 Settings::VoxelVisibility() const
    {
        return IsVoxel() ? AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }

    AZ::Crc32 Settings::SixViewVisibility() const
    {
        return m_type==TierType::SixViewBox ? AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }
    bool Settings::MigrateBoxCaptureLayout()
    {
        if(m_type!=TierType::SixViewBox)return false;
        const auto selected=static_cast<BoxCaptureLayout>(BoxCapturePolicy::SupportedLayout(static_cast<unsigned>(m_captureLayout)));
        const bool changed=selected!=m_captureLayout;
        m_captureLayout=selected;
        return changed;
    }
    void Settings::NormalizeBoxCaptureForBake()
    {
        if(m_type!=TierType::SixViewBox)return;
        const bool migrated=MigrateBoxCaptureLayout();
        if(migrated)m_fitProxyStrips=true;
        m_sharedCornerDepth=false;m_packedMidpointDepth=false;m_captureSecondDepth=false;
        m_sparseSurfaceBake=false;m_supplementalPatches=false;m_sixViewUseFill=false;
        m_captureOwnership=false;m_sourceSurfaceCoverage=false;m_compactCaptureAtlas=false;
        m_depthSmoothing=0;m_surfaceFootprintScale=1;
    }
    BoxCaptureLayout Settings::GetBakedBoxRenderLayout() const
    {
        if(m_type!=TierType::SixViewBox||!m_material.IsReady())return m_captureLayout;
        const auto layout=m_material->GetMaterialPropertiesLayout();
        const auto key=layout->FindPropertyIndex(AZ::Name("impostor.cornerLayout"));
        if(!key.IsValid())return m_captureLayout;
        const auto& value=m_material->GetPropertyValues()[key.GetIndex()];
        if(!value.Is<AZ::u32>())return m_captureLayout;
        return static_cast<BoxCaptureLayout>(BoxCapturePolicy::RenderLayout(static_cast<unsigned>(m_captureLayout),value.GetValue<AZ::u32>()));
    }
    AZ::u32 Settings::OnCaptureLayoutChanged()
    {
        // The selected layout describes the next bake; old materials are
        // still decoded using their own immutable format ID.
        MigrateBoxCaptureLayout();
        return AZ::Edit::PropertyRefreshLevels::EntireTree;
    }
    AZ::Crc32 Settings::SharedSurfaceVisibility() const
    {return IsSourceConnectedCapture()?AZ::Edit::PropertyVisibility::Show:AZ::Edit::PropertyVisibility::Hide;}
    AZ::Crc32 Settings::ConnectedSurfaceVisibility() const
    {return IsConnectedSurfaceCapture()&&!IsSourceConnectedCapture()?AZ::Edit::PropertyVisibility::Show:AZ::Edit::PropertyVisibility::Hide;}
    AZ::Crc32 Settings::FootprintVisibility() const
    {return IsConnectedSurfaceCapture()?AZ::Edit::PropertyVisibility::Hide:SixViewVisibility();}
    AZ::Crc32 Settings::SourceCoverageVisibility() const
    {
        return IsCornerCapture() && !IsOrderedCornerCapture() && !UsesCaptureCube() ? AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }
    AZ::Crc32 Settings::OwnershipVisibility() const
    {
        return IsCornerCapture() && !IsClamshellCapture() && !IsOrderedCornerCapture() && !UsesCaptureCube() ? AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }
    AZ::Crc32 Settings::AxisViewVisibility() const
    {
        return m_type==TierType::SixViewBox && !IsCornerCapture() ? AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }

    AZ::Crc32 Settings::CaptureVisibility() const
    {
        return IsVoxel() ? AZ::Edit::PropertyVisibility::Hide : AZ::Edit::PropertyVisibility::Show;
    }

    AZ::Crc32 Settings::VoxelResolutionVisibility() const
    {
        return IsVoxel() || IsVolume() ? AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }

    AZ::Crc32 Settings::RefinementSettingsVisibility() const
    {
        return SupportsVolumeRefinement() ? AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }

    AZ::Crc32 Settings::SliceSettingsVisibility() const
    {
        return IsVolumetricBillboard() ? AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }

    AZ::Crc32 Settings::LightweightSettingsVisibility() const
    {
        return IsLightweightGaussian() ? AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }

    AZ::Crc32 Settings::GaussianSettingsVisibility() const
    {
        return IsGaussianVolume() ? AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }

    AZ::Crc32 Settings::DensitySettingsVisibility() const
    {
        return IsDensityVolume() ? AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }

    AZ::Crc32 Settings::OctahedralVisibility() const
    {
        return m_type == TierType::Octahedral ? AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }

    AZ::Crc32 Settings::LodEditorVisibility() const
    {
        return m_lodEditorVisible ? AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }

    void LodChain::Reflect(AZ::ReflectContext* context)
    {
        auto* sc = azrtti_cast<AZ::SerializeContext*>(context);
        if (!sc) return;
        sc->Class<LodChain>()->Version(3)
            ->Field("Tiers", &LodChain::m_tiers)
            ->Field("Lod3BatchLayer", &LodChain::m_legacyLod3BatchLayer)
            ->Field("Hysteresis", &LodChain::m_hysteresis)
            ->Field("UseVoxelLod", &LodChain::m_useVoxelLod)
            ->Field("Initialized", &LodChain::m_initialized);
        if (auto* ec = sc->GetEditContext())
        {
            ec->Class<LodChain>("LOD chain", "")
                ->ClassElement(AZ::Edit::ClassElements::EditorData, "")
                ->Attribute(AZ::Edit::Attributes::Visibility, AZ::Edit::PropertyVisibility::ShowChildrenOnly)
                ->DataElement(0, &LodChain::m_tiers, "LOD tiers", "The first entry is LOD 1. The source mesh supplies LOD 0.")
                ->Attribute(AZ::Edit::Attributes::ContainerCanBeModified, &LodChain::m_editTierList)
                ->Attribute(AZ::Edit::Attributes::ContainerReorderAllow, true)
                ->DataElement(0, &LodChain::m_hysteresis, "Hysteresis", "At 0.15, switch out below 85% of the threshold and switch back above 115%.")
                ->Attribute(AZ::Edit::Attributes::Min, 0.f)->Attribute(AZ::Edit::Attributes::Max, 0.9f);
        }
    }

    void LodChain::Initialize(Settings& legacy)
    {
        if(m_legacyLod3BatchLayer&&m_tiers.size()>=3)
            m_tiers[2].m_batchByTerrainCell=true;
        m_legacyLod3BatchLayer=0;

        if (m_initialized) return;
        m_initialized = true;
        m_hysteresis = legacy.m_hysteresis;
        m_useVoxelLod = true;
        legacy.m_type = TierType::SixViewBox;
        legacy.m_voxelModel.Reset();
        m_tiers.push_back(AZStd::move(legacy));
        legacy = Settings{};
    }

    void LodChain::QueueBakedAssets()
    {
        const auto queue = [](auto& asset)
        {
            if (asset.GetId().IsValid() && !asset.IsReady() && !asset.IsLoading())
                asset.QueueLoad();
        };
        for (auto& tier : m_tiers)
        {
            if (tier.IsVoxel())
                queue(tier.m_voxelModel);
            else
            {
                if(tier.m_streamAutomaticMaterial)
                {
                    tier.m_material.SetAutoLoadBehavior(AZ::Data::AssetLoadBehavior::NoLoad);
                    tier.m_material.Release();
                }
                else queue(tier.m_material);
                queue(tier.m_surfaceModel);
            }
        }
    }

    void BoxImpostorComponent::Reflect(AZ::ReflectContext* context)
    {
        Settings::Reflect(context);
        LodChain::Reflect(context);
        if (auto* sc = azrtti_cast<AZ::SerializeContext*>(context))
            sc->Class<BoxImpostorComponent, AZ::Component>()->Version(2)
                ->Field("Settings", &BoxImpostorComponent::m_settings)
                ->Field("LodChain", &BoxImpostorComponent::m_chain);
    }
    void BoxImpostorComponent::GetRequiredServices(AZ::ComponentDescriptor::DependencyArrayType& s)
    { s.push_back(AZ_CRC_CE("TransformService")); s.push_back(AZ_CRC_CE("MeshService")); }
    void BoxImpostorComponent::GetProvidedServices(AZ::ComponentDescriptor::DependencyArrayType& s)
    { s.push_back(AZ_CRC_CE("ImpostorService")); }

    static AZ::Data::Asset<AZ::RPI::ModelAsset> MakeProxyMesh(const AZ::Vector3* bounds,bool strips=false)
    {
        using namespace AZ;
        const float positions[] = {-1, 0, -1, 1, 0, -1, 1, 0, 1, -1, 0, 1};
        const float normals[] = {0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1, 0};
        const float uvs[] = {0, 1, 1, 1, 1, 0, 0, 0};
        const uint32_t indices[] = {0, 1, 2, 0, 2, 3};
        const uint32_t boxIndices[] = {
            0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7,
            0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5,
            2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7
        };
        float boxPositions[24];
        const float boxNormals[24] = {};
        const float boxUvs[16] = {};
        if (bounds)
        {
            constexpr float corners[] = {
                -1, -1, -1, 1, -1, -1, 1, 1, -1, -1, 1, -1,
                -1, -1, 1, 1, -1, 1, 1, 1, 1, -1, 1, 1
            };
            for (size_t i = 0; i < 24; ++i)
                boxPositions[i] = corners[i] * bounds->GetElement(static_cast<int>(i % 3));
        }
        auto makeBuffer=[](const void* data,size_t bytes,uint32_t count,RHI::Format format)
        {
            RPI::BufferAssetCreator creator; creator.Begin(Data::AssetId(Uuid::CreateRandom(),0));
            RHI::BufferDescriptor descriptor; descriptor.m_bindFlags=RHI::BufferBindFlags::InputAssembly|RHI::BufferBindFlags::ShaderRead;
            descriptor.m_byteCount=bytes; creator.SetBuffer(data,bytes,descriptor);
            creator.SetBufferViewDescriptor(RHI::BufferViewDescriptor::CreateTyped(0,count,format));
            creator.SetUseCommonPool(RPI::CommonBufferPoolType::StaticInputAssembly);
            Data::Asset<RPI::BufferAsset> buffer; creator.End(buffer); return buffer;
        };
        float stripPositions[96]{},stripNormals[96]{},stripUvs[64]{};uint32_t stripIndices[48]{};
        if(strips && !bounds)
            for(unsigned band=0;band<8;++band)
            {
                for(unsigned corner=0;corner<4;++corner)
                {
                    const unsigned vertex=band*4+corner;
                    stripPositions[vertex*3]=corner==0 || corner==3 ? -1.f : 1.f;
                    stripPositions[vertex*3+2]=-1.f+.25f*(band+(corner>=2 ? 1 : 0));
                    stripNormals[vertex*3+1]=-1;
                    stripUvs[vertex*2]=corner==0 || corner==3 ? 0.f : 1.f;
                    stripUvs[vertex*2+1]=float(band);
                }
                for(unsigned i=0;i<6;++i) stripIndices[band*6+i]=band*4+indices[i];
            }
        const bool stripCard=strips && !bounds;
        const uint32_t vertexCount = bounds ? 8 : (stripCard ? 32 : 4);
        const uint32_t indexCount=bounds ? 36 : (stripCard ? 48 : 6);
        auto vertices = makeBuffer(bounds ? boxPositions : (stripCard ? stripPositions : positions), vertexCount * 3 * sizeof(float), vertexCount, RHI::Format::R32G32B32_FLOAT);
        auto normalBuffer = makeBuffer(bounds ? boxNormals : (stripCard ? stripNormals : normals), vertexCount * 3 * sizeof(float), vertexCount, RHI::Format::R32G32B32_FLOAT);
        auto uvBuffer = makeBuffer(bounds ? boxUvs : (stripCard ? stripUvs : uvs), vertexCount * 2 * sizeof(float), vertexCount, RHI::Format::R32G32_FLOAT);
        auto index = makeBuffer(bounds ? boxIndices : (stripCard ? stripIndices : indices), indexCount*sizeof(uint32_t), indexCount, RHI::Format::R32_UINT);
        if (!vertices.IsReady() || !normalBuffer.IsReady() || !uvBuffer.IsReady() || !index.IsReady()) return {};
        RPI::ModelLodAssetCreator lod; lod.Begin(Data::AssetId(Uuid::CreateRandom(),0));
        lod.SetLodIndexBuffer(index);
        lod.AddLodStreamBuffer(vertices);
        lod.AddLodStreamBuffer(normalBuffer);
        lod.AddLodStreamBuffer(uvBuffer);
        lod.BeginMesh();
        const Vector3 meshBounds = bounds ? *bounds : Vector3::CreateOne();
        lod.SetMeshAabb(Aabb::CreateFromMinMax(-meshBounds, meshBounds));
        lod.SetMeshMaterialSlot(0);
        lod.SetMeshIndexBuffer(RPI::BufferAssetView(index,index->GetBufferViewDescriptor()));
        lod.AddMeshStreamBuffer(RHI::ShaderSemantic(AZ::Name("POSITION")),AZ::Name(),RPI::BufferAssetView(vertices,vertices->GetBufferViewDescriptor()));
        lod.AddMeshStreamBuffer(RHI::ShaderSemantic(AZ::Name("NORMAL")),AZ::Name(),RPI::BufferAssetView(normalBuffer,normalBuffer->GetBufferViewDescriptor()));
        lod.AddMeshStreamBuffer(RHI::ShaderSemantic(AZ::Name("UV"), 0),AZ::Name(),RPI::BufferAssetView(uvBuffer,uvBuffer->GetBufferViewDescriptor()));
        lod.EndMesh(); Data::Asset<RPI::ModelLodAsset> lodAsset; if(!lod.End(lodAsset)) return {};
        RPI::ModelAssetCreator model; model.Begin(Data::AssetId(Uuid::CreateRandom(),0));
        model.SetName(bounds ? "ImpostorBounds" : "ImpostorCard");
        RPI::ModelMaterialSlot slot; slot.m_stableId=0; model.AddMaterialSlot(slot); model.AddLodAsset(AZStd::move(lodAsset));
        Data::Asset<RPI::ModelAsset> result; model.End(result); return result;
    }
    static void ConfigureBoxMaterial(const AZ::Data::Instance<AZ::RPI::Material>& material,const Settings& settings,bool castSceneShadow)
    {
            const auto setLive=[&](const char* name, auto value)
            {
                const auto property=material->FindPropertyIndex(AZ::Name(name));
                if(property.IsValid()) material->SetPropertyValue(property,value);
            };
            setLive("impostor.pairScales", settings.m_pairScales.GetClamp(AZ::Vector3(.95f),AZ::Vector3(1.05f)));
            setLive("impostor.surfaceFootprintScale", AZStd::clamp(settings.m_surfaceFootprintScale,1.f,2.f));
            setLive("impostor.farBillboard",settings.IsFarBillboard());
            setLive("impostor.fitProxyStrips", settings.m_fitProxyStrips);
            setLive("impostor.sharedSurfaceEarlyDepth", settings.m_sharedSurfaceEarlyDepth&&!settings.IsFarBillboard());
            setLive("impostor.boxSpecularStrength",settings.IsFarBillboard()?0.f:AZStd::clamp(settings.m_boxSpecularStrength,0.f,2.f));
            setLive("impostor.boxRoughness", AZStd::clamp(settings.m_boxRoughness,.06f,1.f));
            setLive("impostor.useSunShadow", settings.m_cachedSunShadow&&!settings.IsFarBillboard());
            setLive("impostor.castSceneShadows",castSceneShadow);
            setLive("impostor.sceneShadowCoverage",AZStd::clamp(settings.m_sceneShadowCoverage,0.f,1.f));
            setLive("impostor.fastShadowReconstruction",castSceneShadow&&settings.m_fastShadowReconstruction);
            setLive("impostor.showPanelOutlines",settings.m_showPanelOutlines);
            setLive("impostor.showRayWork",settings.m_showRayWork);
            setLive("impostor.sunShadowStrength", AZStd::clamp(settings.m_shadowStrength,0.f,1.f));
            setLive("impostor.sunShadowBias", AZStd::clamp(settings.m_shadowBias,.1f,4.f));
            setLive("impostor.usePackedDepth", true);
            setLive("impostor.packedLayerLimit", AZStd::clamp(settings.m_packedLayerLimit,1u,2u));
            setLive("impostor.repairRadius", 0u);
            setLive("impostor.repairTolerance", AZStd::clamp(settings.m_repairTolerance,.1f,4.f));
            setLive("impostor.depthSearchDensity", AZStd::clamp(settings.m_depthSearchDensity,.5f,4.f));
            setLive("impostor.repairDebug", 0u);
            setLive("impostor.useCaptureOwnership",!settings.UsesCaptureCube() && (settings.m_captureOwnership || settings.m_sourceSurfaceCoverage || settings.IsOrderedCornerCapture() || settings.IsClamshellCapture()));
            setLive("impostor.captureColors",settings.m_captureColors);
            setLive("impostor.dynamicFoliageLighting",settings.IsSourceConnectedCapture()&&settings.m_dynamicFoliageLighting);
            setLive("impostor.foliageVolumeLighting",settings.m_foliageVolumeLighting);
            setLive("impostor.foliageVolumeStrength",AZStd::clamp(settings.m_foliageVolumeStrength,0.f,1.f));
            setLive("impostor.foliageTransmission",AZStd::clamp(settings.m_foliageTransmission,0.f,1.f));
            setLive("impostor.foliageSkyFill",AZStd::clamp(settings.m_foliageSkyFill,0.f,1.f));
            setLive("impostor.foliageSunStrength",AZStd::clamp(settings.m_foliageSunStrength,0.f,4.f));
            setLive("impostor.foliageLightingDebug",static_cast<AZ::u32>(settings.m_foliageLightingDebug));
            // Read the immutable HDR decoding scale, never the previously
            // adjusted instance value. Repeated ticks must not multiply exposure.
            const auto& asset=material->GetAsset();
            if(asset.IsReady())
            {
                const auto layout=asset->GetMaterialPropertiesLayout();
                const auto scale=layout->FindPropertyIndex(AZ::Name("impostor.bakedLightingScale"));
                const auto relight=layout->FindPropertyIndex(AZ::Name("impostor.relight"));
                const auto& values=asset->GetPropertyValues();
                if(scale.IsValid() && relight.IsValid() && values[scale.GetIndex()].Is<float>() &&
                    values[relight.GetIndex()].Is<bool>())
                {
                    const float base=values[scale.GetIndex()].GetValue<float>();
                    const bool baked=settings.IsSourceConnectedCapture()&&!values[relight.GetIndex()].GetValue<bool>();
                    setLive("impostor.bakedLightingScale",base*(baked?std::exp2(AZStd::clamp(settings.m_bakedLightingExposure,-2.f,4.f)):1.f));
                }
            }
    }
    static bool HasSharedSceneDepth(AZ::RPI::Scene* scene)
    {
        using namespace AZ;
        // One capability query per scene/tick, not per tree. We only use the
        // stock, explicitly connected single-sample snapshot. Sample 0 of
        // the MSAA resolve is NOT a conservative depth for all samples.
        ScriptTimePoint time;TickRequestBus::BroadcastResult(time,&TickRequests::GetTimeAtCurrentTick);
        static RPI::Scene* cachedScene=nullptr;
        static AZStd::chrono::steady_clock::time_point cachedTick{};
        static bool cached=false;
        if(scene==cachedScene&&time.Get()==cachedTick)return cached;
        cachedScene=scene;cachedTick=time.Get();cached=false;
        if(!scene||scene->GetRenderPipelines().empty())return false;
        for(auto& pipeline:scene->GetRenderPipelines())
        {
            if(!pipeline||pipeline->GetRenderSettings().m_multisampleState.m_samples!=1)return false;
            auto pass=pipeline->FindFirstPass(Name("Forward"));
            if(!pass||!pass->GetPassTemplate()||pass->GetPassTemplate()->m_name!=Name("ImpostorSharedForwardDepthTemplate"))return false;
            auto* binding=pass->FindAttachmentBinding(Name("ImpostorSceneDepth"));
            if(!binding||!binding->GetAttachment()||!pass->IsEnabled())return false;
            auto prepass=pipeline->FindFirstPass(Name("DepthPass")),linear=pipeline->FindFirstPass(Name("DepthToLinearDepthPass"));
            if(!prepass||!prepass->IsEnabled()||!linear||!linear->IsEnabled())return false;
            auto* output=linear->FindAttachmentBinding(Name("Output"));
            if(!output||output->GetAttachment()!=binding->GetAttachment())return false;
        }
        cached=true;return true;
    }
    struct SharedProxyKey
    {
        const AZ::RPI::MaterialAsset* asset=nullptr;
        AZ::u32 revision=0;
        AZStd::array<float,17> values{};
        AZ::u32 options=0;
        bool batchByCell=false;
        double cellX=0,cellY=0;

        bool operator<(const SharedProxyKey& other) const
        {
            if(asset!=other.asset)return std::less<const AZ::RPI::MaterialAsset*>{}(asset,other.asset);
            const auto group=std::tie(revision,options,batchByCell,cellX,cellY);
            const auto otherGroup=std::tie(other.revision,other.options,other.batchByCell,other.cellX,other.cellY);
            if(group!=otherGroup)return group<otherGroup;
            return std::lexicographical_compare(values.begin(),values.end(),other.values.begin(),other.values.end());
        }
        bool operator==(const SharedProxyKey& other) const
        {
            return asset==other.asset&&revision==other.revision&&values==other.values&&options==other.options&&
                batchByCell==other.batchByCell&&cellX==other.cellX&&cellY==other.cellY;
        }
    };
    static SharedProxyKey MakeSharedProxyKey(const Settings& settings,bool sceneDepth,bool castSceneShadow)
    {
        SharedProxyKey key;key.asset=settings.m_material.Get();
        const auto layout=key.asset->GetMaterialPropertiesLayout();
        const auto revision=layout->FindPropertyIndex(AZ::Name("impostor.bakeRevision"));
        if(revision.IsValid())key.revision=key.asset->GetPropertyValues()[revision.GetIndex()].GetValue<AZ::u32>();
        const auto lightingMode=settings.GetBakedLightingMode();
        const bool actualStatic=lightingMode==BakedLightingMode::Static;
        const bool actualDynamic=settings.IsSourceConnectedCapture()&&!actualStatic&&settings.m_dynamicFoliageLighting;
        const auto scales=settings.m_pairScales.GetClamp(AZ::Vector3(.95f),AZ::Vector3(1.05f));
        key.values={scales.GetX(),scales.GetY(),scales.GetZ(),AZStd::clamp(settings.m_surfaceFootprintScale,1.f,2.f),
            AZStd::clamp(settings.m_boxSpecularStrength,0.f,2.f),AZStd::clamp(settings.m_boxRoughness,.06f,1.f),
            AZStd::clamp(settings.m_shadowStrength,0.f,1.f),AZStd::clamp(settings.m_shadowBias,.1f,4.f),
            AZStd::clamp(settings.m_repairTolerance,.1f,4.f),AZStd::clamp(settings.m_depthSearchDensity,.5f,4.f),
            float(AZStd::clamp(settings.m_packedLayerLimit,1u,2u)),
            actualStatic?AZStd::clamp(settings.m_bakedLightingExposure,-2.f,4.f):0.f,
            actualDynamic?AZStd::clamp(settings.m_foliageTransmission,0.f,1.f):0.f,
            actualDynamic?AZStd::clamp(settings.m_foliageSkyFill,0.f,1.f):0.f,
            actualDynamic?AZStd::clamp(settings.m_foliageSunStrength,0.f,4.f):0.f,
            actualDynamic&&settings.m_foliageVolumeLighting?AZStd::clamp(settings.m_foliageVolumeStrength,0.f,1.f):0.f,
            castSceneShadow?AZStd::clamp(settings.m_sceneShadowCoverage,0.f,1.f):0.f};
        key.options=unsigned(settings.m_fitProxyStrips)|unsigned(settings.m_sharedSurfaceEarlyDepth)<<1|unsigned(settings.m_cachedSunShadow)<<2|unsigned(settings.m_captureColors)<<3|unsigned(sceneDepth)<<4|unsigned(actualStatic)<<5|unsigned(actualDynamic)<<6|unsigned(settings.m_foliageLightingDebug)<<7|unsigned(actualDynamic&&settings.m_foliageVolumeLighting)<<11|unsigned(castSceneShadow)<<12|unsigned(castSceneShadow&&settings.m_fastShadowReconstruction)<<13|unsigned(settings.m_showPanelOutlines)<<14|unsigned(settings.m_showRayWork)<<15|unsigned(settings.IsFarBillboard())<<16;
        return key;
    }
    struct SharedProxyResources
    {
        SharedProxyKey key;
        std::shared_ptr<AZ::Data::Asset<AZ::RPI::ModelAsset>> model;
        AZ::Data::Instance<AZ::RPI::Material> material;
    };
    static std::shared_ptr<SharedProxyResources> AcquireSharedProxy(const Settings& settings,const SharedProxyKey& key)
    {
        // Proxy::Tick runs on the main thread. Weak entries cannot retain
        // renderer resources after the last prefab instance releases them.
        static WeakProxyCache<SharedProxyResources> cache;
        static std::weak_ptr<AZ::Data::Asset<AZ::RPI::ModelAsset>> commonCard;
        const auto create=[&]()->std::shared_ptr<SharedProxyResources>
        {
            using namespace AZ;
            auto resource=std::make_shared<SharedProxyResources>();resource->key=key;
            if(!key.batchByCell)resource->model=commonCard.lock();
            if(!resource->model)
            {
                auto model=MakeProxyMesh(nullptr,true);if(!model.IsReady())return {};
                resource->model=std::make_shared<Data::Asset<RPI::ModelAsset>>(AZStd::move(model));if(!key.batchByCell)commonCard=resource->model;
            }
            resource->material=RPI::Material::Create(settings.m_material);if(!resource->material)return {};
            auto material=resource->material;
            const auto bounds=material->FindPropertyIndex(Name("impostor.boxHalfExtents"));
            if(!bounds.IsValid())return {};
            material->SetPropertyValue(bounds,Vector3::CreateOne());
            for(const char* name:{"impostor.tightProxy","impostor.blendFoliage","impostor.sixViewUseFill"})
            {auto p=material->FindPropertyIndex(Name(name));if(p.IsValid())material->SetPropertyValue(p,false);}
            ConfigureBoxMaterial(material,settings,bool(key.options&(1u<<12)));
            const auto sceneDepth=material->FindPropertyIndex(Name("impostor.sharedSceneDepthReady"));
            if(sceneDepth.IsValid())material->SetPropertyValue(sceneDepth,bool(key.options&(1u<<4)));
            if(material->NeedsCompile())material->Compile();
            return resource;
        };
        if(!key.batchByCell)return cache.Acquire(key,create);

        // Atom groups matching model/material pairs. A separate proxy model
        // per cell gives each cell its own draw group without copying textures.
        static std::map<SharedProxyKey,std::weak_ptr<SharedProxyResources>> cellCache;
        static unsigned misses=0;
        if(auto found=cellCache.find(key);found!=cellCache.end())
            if(auto resource=found->second.lock())return resource;
        if(++misses%128==0)
        {
            for(auto it=cellCache.begin();it!=cellCache.end();)
                if(it->second.expired())it=cellCache.erase(it);else ++it;
        }
        auto resource=create();
        if(resource)cellCache[key]=resource;
        return resource;
    }
    void Proxy::UpdateFineBricks(const AZStd::array<uint32_t, 4>& mask, uint32_t grid, const AZ::Vector3& cameraDirection, float coverage,
        const AZ::Data::AssetId& materialId, const Settings& settings)
    {
        using namespace AZ;
        const auto now = AZStd::chrono::steady_clock::now();
        const float fadeStep = 5.f * AZStd::clamp(AZStd::chrono::duration<float>(now - m_lastChunkTick).count(), 0.f, 0.05f);
        m_lastChunkTick = now;

        const bool hasFine = AZStd::any_of(m_fineBricks.begin(), m_fineBricks.end(),
            [](const FineBrick& brick) { return brick.m_id >= 0; });
        const int count = int(grid * grid * grid);
        AZStd::array<bool, 125> wanted{};
        size_t slotBudget=FineBrickBudget;
        float enterHeight=0.045f;
        if(settings.IsLightweightGaussian())
        {
            enterHeight=AZStd::clamp(settings.m_detailScreenHeight,0.005f,1.f);
            const auto dimsProperty=m_material->FindPropertyIndex(AZ::Name("impostor.volumeDataDimensions"));
            const auto compactProperty=m_material->FindPropertyIndex(AZ::Name("impostor.compactLighting"));
            if(dimsProperty.IsValid())
            {
                const auto size=m_material->GetPropertyValue<AZ::Vector3>(dimsProperty);
                if(size.GetMinElement()>0.f)
                {
                    // Reserve the worst possible brick size, including all mips.
                    const VolumeOptimization::Dims brickSize={uint32_t(std::ceil(size.GetX()/grid))+2,
                        uint32_t(std::ceil(size.GetY()/grid))+2,uint32_t(std::ceil(size.GetZ()/grid))+2};
                    const bool compact=compactProperty.IsValid()&&m_material->GetPropertyValue<bool>(compactProperty);
                    const uint64_t bytes=2*VolumeOptimization::MipBytes(brickSize)+
                        VolumeOptimization::MipBytes(compact?VolumeOptimization::Half(brickSize):brickSize);
                    slotBudget=AZStd::min<size_t>(FineBrickBudget,(uint64_t(settings.m_detailBudgetMiB)*1024*1024)/AZStd::max<uint64_t>(bytes,1));
                }
            }
        }
        if (coverage >= enterHeight*(hasFine?0.78f:1.f))
        {
            const Vector3 direction = cameraDirection.GetNormalizedSafe();
            AZStd::array<float, 125> scores{};
            for (int id = 0; id < count; ++id)
            {
                const int axis = int(grid);
                const float scale = 2.f / float(grid - 1);
                const Vector3 cell = Vector3(float(id % axis), float(id / axis % axis), float(id / (axis * axis))) *
                    scale - Vector3::CreateOne();
                const float alongView = cell.Dot(direction);
                const float offAxisSquared = AZStd::max(0.f, cell.GetLengthSq() - alongView * alongView);
                scores[id] = alongView - 0.25f * offAxisSquared;
            }
            for (const FineBrick& brick : m_fineBricks)
                if (brick.m_id >= 0)
                    scores[brick.m_id] += 0.12f;

            for (size_t slot = 0; slot < slotBudget; ++slot)
            {
                int best = -1;
                for (int id = 0; id < count; ++id)
                    if ((!wanted[id] && (mask[id / 32] & (1u << (id % 32)))) && (best < 0 || scores[id] > scores[best]))
                        best = id;
                if (best < 0)
                    break;
                wanted[best] = true;
            }
        }

        constexpr const char* channels[] = {"surface", "normals", "surfaceproperties"};
        constexpr const char* bindings[] = {"Surface", "Normals", "Properties"};
        AZStd::string materialPath;
        for (size_t slot = 0; slot < m_fineBricks.size(); ++slot)
        {
            FineBrick& brick = m_fineBricks[slot];
            const auto property = [&](const char* name)
            {
                return m_material->FindPropertyIndex(Name(AZStd::string::format("impostor.brick%s%zu", name, slot)));
            };
            if(slot>=slotBudget)
            {
                // A reduced budget releases excess slots immediately; the base
                // volume remains available while the retained slots fade normally.
                if(brick.m_bound)
                {
                    m_material->SetPropertyValue(property("Blend"),0.f);
                    m_material->SetPropertyValue(property("Id"),int32_t(-1));
                    for(const char* binding:bindings) m_material->SetPropertyValue(property(binding),Data::Instance<RPI::Image>{});
                }
                brick={}; continue;
            }
            const bool keep = brick.m_id >= 0 && wanted[brick.m_id];
            if (brick.m_bound)
            {
                const float target = keep ? 1.f : 0.f;
                const float next = brick.m_blend + AZStd::clamp(target - brick.m_blend, -fadeStep, fadeStep);
                if (next != brick.m_blend)
                {
                    brick.m_blend = next;
                    m_material->SetPropertyValue(property("Blend"), brick.m_blend);
                }
            }
            if (brick.m_id >= 0 && !keep && brick.m_blend == 0.f)
            {
                if (brick.m_bound)
                {
                    m_material->SetPropertyValue(property("Id"), int32_t(-1));
                    for (const char* binding : bindings)
                        m_material->SetPropertyValue(property(binding), Data::Instance<RPI::Image>{});
                }
                brick = {};
            }
            if (brick.m_id < 0)
            {
                auto available = wanted;
                for (const FineBrick& other : m_fineBricks)
                    if (other.m_id >= 0)
                        available[other.m_id] = false;
                for (int id = 0; id < count; ++id)
                    if (available[id])
                    {
                        brick.m_id = id;
                        break;
                    }
            }
            if (brick.m_id < 0 || brick.m_bound)
                continue;
            if (materialPath.empty())
                Data::AssetCatalogRequestBus::BroadcastResult(materialPath, &Data::AssetCatalogRequests::GetAssetPathById, materialId);
            if (materialPath.empty())
                continue;

            AZStd::array<Data::Instance<RPI::StreamingImage>, 3> images;
            bool ready = true;
            for (size_t channel = 0; channel < images.size(); ++channel)
            {
                auto& asset = brick.m_assets[channel];
                if (!asset.GetId().IsValid())
                {
                    IO::Path path(materialPath.c_str());
                    path.ReplaceFilename(AZStd::string::format("brick%d%s.voltex.streamingimage", brick.m_id, channels[channel]).c_str());
                    Data::AssetId id;
                    Data::AssetCatalogRequestBus::BroadcastResult(id, &Data::AssetCatalogRequests::GetAssetIdByPath,
                        path.StringAsPosix().c_str(), azrtti_typeid<RPI::StreamingImageAsset>(), false);
                    if (id.IsValid())
                        asset = Data::AssetManager::Instance().GetAsset<RPI::StreamingImageAsset>(id, Data::AssetLoadBehavior::QueueLoad);
                }
                if (asset.IsReady())
                    images[channel] = RPI::StreamingImage::FindOrCreate(asset);
                ready = ready && bool(images[channel]);
            }
            if (ready)
            {
                for (size_t channel = 0; channel < images.size(); ++channel)
                    m_material->SetPropertyValue(property(bindings[channel]), Data::Instance<RPI::Image>(images[channel]));
                m_material->SetPropertyValue(property("Id"), int32_t(brick.m_id));
                brick.m_bound = true;
            }
        }
    }

    void Proxy::Reset()
    {
        m_fineImages = {};
        m_fineBricks = {};
        m_fineSide = -1;
        m_boundFineSide = -1;
        m_fineBlend = 0.f;
        m_lastChunkTick = {};
        if(m_source.IsValid() && m_showing)
            AZ::Render::MeshComponentRequestBus::Event(m_source,&AZ::Render::MeshComponentRequests::SetVisibility,m_sourceVisible);
        if(m_processor && m_mesh.IsValid()) m_processor->ReleaseMesh(m_mesh);
        m_streamedPending.Reset();
        m_processor=nullptr; m_material={}; m_sharedResources.reset(); m_proxyAssetId={}; m_usingVoxel=false; m_usingBox=false;
        m_usingTightBounds=false; m_source=AZ::EntityId(); m_showing=false; m_activeTier=0;
        m_blendingFoliage = false;
        m_sceneShadowActive=false;
    }
    const char* Proxy::Tick(AZ::EntityId source,const LodChain& chain, size_t previewTier)
    {
        using namespace AZ;
        m_lodDiagnostic={};
        Data::Asset<const RPI::ModelAsset> sourceModel;
        Render::MeshComponentRequestBus::EventResult(sourceModel, source, &Render::MeshComponentRequests::GetModelAsset);
        if (!sourceModel.IsReady())
        {
            Reset();
            return "Source mesh unavailable or changed";
        }
        auto* scene=RPI::Scene::GetSceneForEntityId(source); if(!scene) { Reset(); return "Waiting for render scene"; }
        auto pipeline=scene->GetDefaultRenderPipeline();
        if(!pipeline || !pipeline->GetDefaultView()) { Reset(); return "Waiting for viewport camera"; }
        // Entity visibility is global. Fail open for multi-pipeline scenes instead of hiding the source for other cameras.
        if(scene->GetRenderPipelines().size()!=1) { Reset(); return "Source mesh (multiple render pipelines)"; }
        auto view=pipeline->GetDefaultView();
        Transform world=Transform::CreateIdentity(); TransformBus::EventResult(world,source,&TransformBus::Events::GetWorldTM);
        const Settings* boundsTier = nullptr;
        for (const auto& tier : chain.m_tiers)
        {
            if (!tier.IsVoxel() && tier.m_material.GetId().IsValid() &&
                (!tier.m_sourceModel.IsValid() || tier.m_sourceModel == sourceModel.GetId()))
            {
                boundsTier = &tier;
                break;
            }
        }
        const Vector3 modelCenter = boundsTier ? boundsTier->m_center : sourceModel->GetAabb().GetCenter();
        const float modelRadius = boundsTier ? boundsTier->m_radius : sourceModel->GetAabb().GetExtents().GetLength() * 0.5f;
        Vector3 nonUniformScale = Vector3::CreateOne();
        NonUniformScaleRequestBus::EventResult(nonUniformScale, source, &NonUniformScaleRequests::GetScale);
        if (!nonUniformScale.IsFinite() || nonUniformScale.GetAbs().GetMinElement() <= 1e-6f)
        {
            Reset();
            return "Source mesh (invalid scale)";
        }
        const Vector3 center = world.TransformPoint(modelCenter * nonUniformScale);
        const float distance=(view->GetCameraTransform().GetTranslation()-center).GetLength();
        const float radius=modelRadius*std::abs(world.GetUniformScale());
        const auto& projection = view->GetViewToClipMatrix();
        const bool perspective = std::abs(projection.GetElement(3, 3)) < 0.5f;
        const float coverageScale = radius * nonUniformScale.GetAbs().GetMaxElement() * std::abs(projection.GetElement(1, 1));
        const float coverage = coverageScale / (perspective ? AZStd::max(distance, 0.001f) : 1.f);
        m_lodDiagnostic.perspectiveCoverageScale = perspective ? coverageScale : 0.f;
        m_lodDiagnostic.valid=true;
        m_lodDiagnostic.coverage=coverage;
        m_lodDiagnostic.distance=distance;
        if (previewTier == PreviewSource)
        {
            Reset();
            return "LOD 0 - Source mesh (forced preview)";
        }
        size_t selected = 0;
        std::optional<Settings> streamedSettings;
        const bool streamedChain=!chain.m_tiers.empty()&&AZStd::all_of(chain.m_tiers.begin(),chain.m_tiers.end(),
            [](const Settings& tier){return tier.m_type==TierType::SixViewBox;})&&
            AZStd::any_of(chain.m_tiers.begin(),chain.m_tiers.end(),[](const Settings& tier){return tier.m_streamAutomaticMaterial;});
        if(streamedChain)
        {
            // Pick a tier from immutable asset IDs and coverage, before loading
            // its material. Keep the active tier visible while the next loads,
            // and relinquish its GPU material as soon as the new one is ready.
            size_t desired=0;float threshold=1.f;
            for(size_t i=0;i<chain.m_tiers.size();++i)
            {
                const auto& tier=chain.m_tiers[i];
                threshold=AZStd::clamp(tier.m_threshold,0.f,threshold);
                if(!tier.m_material.GetId().IsValid()||(tier.m_sourceModel.IsValid()&&tier.m_sourceModel!=sourceModel.GetId()))continue;
                ++m_lodDiagnostic.ready;
                if(!m_lodDiagnostic.tier)
                {
                    m_lodDiagnostic.tier=i+1;
                    const float hysteresis=AZStd::clamp(chain.m_hysteresis,0.f,.95f);
                    m_lodDiagnostic.enter=threshold*(1-hysteresis);m_lodDiagnostic.exit=threshold*(1+hysteresis);
                }
                if(previewTier){if(previewTier==i+1)desired=i+1;}
                else if(Math::UseProxy(m_activeTier>=i+1,coverage,threshold,chain.m_hysteresis))desired=i+1;
                else break;
            }
            if(!desired)
            {
                if(m_mesh.IsValid()||m_streamedPending.GetId().IsValid())Reset();
                return "Source mesh (above streamed LOD threshold)";
            }
            const auto& target=chain.m_tiers[desired-1];
            const auto id=target.m_material.GetId();
            Data::Asset<RPI::MaterialAsset> active;
            if(m_material)active=m_material->GetAsset();
            Data::Asset<RPI::MaterialAsset> candidate;
            if(active.IsReady()&&active.GetId()==id){candidate=active;m_streamedPending.Reset();}
            else if(target.m_material.IsReady()){candidate=target.m_material;m_streamedPending.Reset();}
            else
            {
                if(m_streamedPending.GetId()!=id)
                    m_streamedPending=Data::AssetManager::Instance().GetAsset<RPI::MaterialAsset>(id,Data::AssetLoadBehavior::QueueLoad);
                candidate=m_streamedPending;
            }
            const auto compatible=[](const Data::Asset<RPI::MaterialAsset>& asset)
            {
                if(!asset.IsReady())return false;
                const auto key=asset->GetMaterialPropertiesLayout()->FindPropertyIndex(Name("impostor.cornerLayout"));
                return key.IsValid()&&asset->GetPropertyValues()[key.GetIndex()].Is<AZ::u32>()&&
                    asset->GetPropertyValues()[key.GetIndex()].GetValue<AZ::u32>()==11u;
            };
            if(compatible(candidate))
            {
                selected=desired;streamedSettings.emplace(target);streamedSettings->m_material=candidate;
            }
            else if(!previewTier&&m_activeTier>0&&m_activeTier<=chain.m_tiers.size()&&compatible(active)&&
                active.GetId()==chain.m_tiers[m_activeTier-1].m_material.GetId())
            {
                selected=m_activeTier;streamedSettings.emplace(chain.m_tiers[selected-1]);streamedSettings->m_material=active;
            }
            else
            {
                // No prepared compatible material yet: preserve the source.
                // Keep the pending load alive across the proxy reset.
                if(m_mesh.IsValid())
                {
                    auto pending=m_streamedPending;Reset();m_streamedPending=AZStd::move(pending);
                }
                return "Source mesh (loading streamed impostor tier)";
            }
        }
        if(!streamedChain)
        {
        float nextThreshold = 1.f;
        bool hasPendingThreshold = false;
        for (size_t index = 0; index < chain.m_tiers.size(); ++index)
        {
            const auto& tier = chain.m_tiers[index];
            if (tier.m_type != TierType::SixViewBox) continue;
            if (!hasPendingThreshold)
                nextThreshold = AZStd::clamp(tier.m_threshold, 0.f, nextThreshold);

            bool available = false;
            if (tier.IsVoxel())
            {
                available = chain.m_useVoxelLod && boximpostor_enableLod && tier.m_voxelModel.IsReady() &&
                    tier.m_voxelModel.GetId() != sourceModel.GetId() &&
                    (!tier.m_sourceModel.IsValid() || tier.m_sourceModel == sourceModel.GetId());
            }
            else if ((!tier.IsVolume() || (chain.m_useVoxelLod && boximpostor_enableLod)) &&
                tier.m_material.IsReady() && (!tier.m_sourceModel.IsValid() || tier.m_sourceModel == sourceModel.GetId()))
            {
                const auto method = tier.m_material->GetMaterialPropertiesLayout()->FindPropertyIndex(Name("impostor.method"));
                const uint32_t expected = tier.IsVolume() ? tier.VolumeMethod() :
                    static_cast<uint32_t>(tier.m_type == TierType::Octahedral ? CaptureMethod::Octahedral : CaptureMethod::SixView);
                if (method.IsValid())
                {
                    const auto& value = tier.m_material->GetPropertyValues()[method.GetIndex()];
                    available = value.Is<uint32_t>() && value.GetValue<uint32_t>() == expected;
                }
                const auto surface = tier.m_material->GetMaterialPropertiesLayout()->FindPropertyIndex(Name("impostor.surfaceMesh"));
                if (surface.IsValid() && tier.m_material->GetPropertyValues()[surface.GetIndex()].GetValue<bool>())
                    available = available && tier.m_surfaceModel.IsReady();
            }
            if (!available)
            {
                hasPendingThreshold = true;
                continue;
            }
            hasPendingThreshold = false;
            const size_t tierNumber = index + 1;
            ++m_lodDiagnostic.ready;
            if(m_lodDiagnostic.tier==0)
            {
                const float hysteresis=AZStd::clamp(chain.m_hysteresis,0.f,.95f);
                m_lodDiagnostic.tier=tierNumber;
                m_lodDiagnostic.enter=nextThreshold*(1-hysteresis);
                m_lodDiagnostic.exit=nextThreshold*(1+hysteresis);
            }
            if (previewTier != 0)
            {
                if (previewTier == tierNumber) selected = tierNumber;
            }
            else if (Math::UseProxy(m_activeTier >= tierNumber, coverage, nextThreshold, chain.m_hysteresis))
            {
                selected = tierNumber;
            }
            else
            {
                break;
            }
        }

        }
        if (selected == 0)
        {
            if (m_showing)
            {
                Render::MeshComponentRequestBus::Event(source, &Render::MeshComponentRequests::SetVisibility, m_sourceVisible);
                m_processor->SetVisible(m_mesh, false);
                m_showing = false;
            }
            m_activeTier = 0;
            if (m_fineSide >= 0 || AZStd::any_of(m_fineBricks.begin(), m_fineBricks.end(),
                [](const FineBrick& brick) { return brick.m_id >= 0; }))
                Reset();
            return previewTier ? "Source mesh (preview tier unavailable)" :
                m_lodDiagnostic.ready ? "Source mesh (above LOD threshold)" : "Source mesh (no compatible baked tier ready)";
        }

        const auto& selectedSettings=streamedSettings?*streamedSettings:chain.m_tiers[selected-1];
        std::optional<Settings> compatibility;
        const auto bakedLayout=selectedSettings.GetBakedBoxRenderLayout();
        if(bakedLayout!=selectedSettings.m_captureLayout)
        {
            compatibility.emplace(selectedSettings);
            compatibility->m_captureLayout=bakedLayout;
        }
        const auto& settings=compatibility?*compatibility:selectedSettings;
        const bool useVoxel = settings.IsVoxel();
        const auto surfaceProperty = !useVoxel ?
            settings.m_material->GetMaterialPropertiesLayout()->FindPropertyIndex(Name("impostor.surfaceMesh")) : RPI::MaterialPropertyIndex{};
        const bool useSurface = surfaceProperty.IsValid() &&
            settings.m_material->GetPropertyValues()[surfaceProperty.GetIndex()].GetValue<bool>() && settings.m_surfaceModel.IsReady();
        const Vector3 halfExtents = sourceModel->GetAabb().GetExtents() * 0.5f;
        const float proxyRadius = settings.m_radius;
        const bool useBox = settings.m_type == TierType::SixViewBox && (settings.UsesCaptureCube() || halfExtents.GetMinElement() > 0.f) && proxyRadius > 0.f;
        const bool limitVolumeBounds = settings.IsVolume() && proxyRadius > 0.f;
        const Vector3 bounds = settings.UsesCaptureCube() ? Vector3(proxyRadius) :
            limitVolumeBounds ? halfExtents.GetMax(Vector3(proxyRadius * 0.001f)) : halfExtents;
        const bool blendFoliage = settings.IsDensityVolume() && settings.m_blendFoliage &&
            settings.m_material->GetMaterialPropertiesLayout()->FindPropertyIndex(Name("impostor.blendFoliage")).IsValid();
        const auto streamProperty = settings.IsDensityVolume() ?
            settings.m_material->GetMaterialPropertiesLayout()->FindPropertyIndex(Name("impostor.volumeStreamsChunks")) :
            RPI::MaterialPropertyIndex{};
        const bool streamChunks = streamProperty.IsValid() &&
            settings.m_material->GetPropertyValues()[streamProperty.GetIndex()].GetValue<bool>();
        bool tightBounds = false;
        // Keep the streamed proxy's mesh and draw passes stable across camera changes.
        if (!streamChunks && !blendFoliage && boximpostor_tightProxy && settings.IsVolumetricBillboard() && limitVolumeBounds &&
            settings.m_material->GetMaterialPropertiesLayout()->FindPropertyIndex(Name("impostor.tightProxy")).IsValid() &&
            nonUniformScale.GetX() * nonUniformScale.GetY() * nonUniformScale.GetZ() > 0.f && world.GetUniformScale() > 0.f)
        {
            const Vector3 proxyCenter = world.TransformPoint(settings.m_center * nonUniformScale);
            const float worldRadius = (bounds * nonUniformScale).GetLength() * world.GetUniformScale();
            const Vector3 forward = -view->GetViewToWorldMatrix().GetColumn(2).GetAsVector3();
            const Vector4 nearest = view->GetWorldToClipMatrix() * Vector4::CreateFromVector3AndFloat(
                proxyCenter - forward * worldRadius, 1.f);
            // A clipped front face cannot bound the ray. Use the original card near the camera.
            tightBounds = nearest.GetW() > 0.f && nearest.GetZ() < nearest.GetW();
        }
        const auto assetId = useVoxel ? settings.m_voxelModel.GetId() : settings.m_material.GetId();
        const bool sharedEligible=settings.IsSourceConnectedCapture()&&useBox&&!useSurface&&!tightBounds&&!blendFoliage;
        const bool sceneDepth=sharedEligible&&!settings.IsFarBillboard()&&settings.m_sharedSurfaceEarlyDepth&&settings.m_sharedSceneDepth&&HasSharedSceneDepth(scene);
        const bool castSceneShadow=settings.IsSourceConnectedCapture()&&!settings.IsFarBillboard()&&settings.m_castSceneShadows&&settings.m_sceneShadowCoverage>0.f&&
            Math::UseSceneShadow(m_sceneShadowActive&&m_activeTier==selected,distance,settings.m_sceneShadowDistance);
        auto sharedKey=sharedEligible?MakeSharedProxyKey(settings,sceneDepth,castSceneShadow):SharedProxyKey{};
        const bool wantsCellBatch=sharedEligible&&settings.m_batchByTerrainCell;
        bool meshInstancing=false;
        if(wantsCellBatch)
        {
            if(auto* console=AZ::Interface<AZ::IConsole>::Get())
                console->GetCvarValue("r_meshInstancingEnabled",meshInstancing);
        }
        if(wantsCellBatch&&meshInstancing)
        {
            const Vector3 cellPosition=world.TransformPoint(settings.m_center*nonUniformScale);
            if(cellPosition.IsFinite())
            {
                constexpr double cellSize = 64.0;
                sharedKey.batchByCell=true;
                sharedKey.cellX=std::floor(double(cellPosition.GetX())/cellSize);
                sharedKey.cellY=std::floor(double(cellPosition.GetY())/cellSize);
            }
        }
        const bool groupChanged=sharedEligible!=bool(m_sharedResources)||(sharedEligible&&!(m_sharedResources->key==sharedKey));
        if (groupChanged || !m_mesh.IsValid() || m_usingVoxel != useVoxel || m_usingBox != useBox ||
            m_usingTightBounds != tightBounds || m_blendingFoliage != blendFoliage || m_proxyAssetId != assetId)
        {
            Reset();
            m_processor = scene->GetFeatureProcessor<Render::MeshFeatureProcessorInterface>();
            if (!m_processor) return "Waiting for mesh renderer";

            Render::MeshHandleDescriptor descriptor;
            if (useVoxel)
            {
                descriptor = Render::MeshHandleDescriptor(settings.m_voxelModel);
            }
            else if(sharedEligible)
            {
                m_sharedResources=AcquireSharedProxy(settings,sharedKey);
                if(!m_sharedResources){Reset();return "Waiting for shared proxy resources";}
                m_material=m_sharedResources->material;
                descriptor=Render::MeshHandleDescriptor(*m_sharedResources->model,m_material);
            }
            else
            {
                m_material = RPI::Material::Create(settings.m_material);
                if (!m_material) return "Could not create proxy material";
                if (useBox || limitVolumeBounds)
                {
                    const auto boxProperty = m_material->FindPropertyIndex(Name("impostor.boxHalfExtents"));
                    if (!boxProperty.IsValid() || !m_material->GetPropertyValue(boxProperty).Is<Vector3>())
                    {
                        Reset();
                        return "Proxy bounds property is unavailable";
                    }
                    m_material->SetPropertyValue(boxProperty, bounds / proxyRadius);
                }
                const Vector3 normalizedBounds = tightBounds ? bounds / proxyRadius : Vector3::CreateZero();
                const auto property = m_material->FindPropertyIndex(Name("impostor.tightProxy"));
                if (property.IsValid())
                    m_material->SetPropertyValue(property, tightBounds);
                const auto foliageProperty = m_material->FindPropertyIndex(Name("impostor.blendFoliage"));
                if (foliageProperty.IsValid())
                    m_material->SetPropertyValue(foliageProperty, blendFoliage);
                if (m_material->NeedsCompile())
                    m_material->Compile();
                auto model = useSurface ? settings.m_surfaceModel : MakeProxyMesh(tightBounds ? &normalizedBounds : nullptr,useBox && !tightBounds);
                if (!model.IsReady()) { Reset(); return "Could not create proxy mesh"; }
                descriptor = Render::MeshHandleDescriptor(model, m_material);
            }
            descriptor.m_isRayTracingEnabled = false;
            descriptor.m_excludeFromReflectionCubeMaps = true;
            descriptor.m_isAlwaysDynamic = true;
            m_mesh = m_processor->AcquireMesh(descriptor);
            if (!m_mesh.IsValid()) { Reset(); return "Could not acquire proxy mesh"; }

            m_source = source;
            m_proxyAssetId = assetId;
            if(settings.IsSourceConnectedCapture())
            {
                RHI::DrawItemSortKey sourceSortKey=0;
                Render::MeshComponentRequestBus::EventResult(sourceSortKey,source,&Render::MeshComponentRequests::GetSortKey);
                m_processor->SetSortKey(m_mesh,sourceSortKey);
            }
            m_usingVoxel = useVoxel;
            m_usingBox = useBox;
            m_usingTightBounds = tightBounds;
            m_blendingFoliage = blendFoliage;
            Render::MeshComponentRequestBus::EventResult(m_sourceVisible, source, &Render::MeshComponentRequests::GetVisibility);
            m_processor->SetVisible(m_mesh, false);
        }
        m_activeTier = selected;
        m_sceneShadowActive=castSceneShadow;
        if (useBox&&!m_sharedResources)
        {
            const auto fill=m_material->FindPropertyIndex(Name("impostor.sixViewUseFill"));
            if (fill.IsValid() && m_material->GetPropertyValue<bool>(fill)!=settings.m_sixViewUseFill)
                m_material->SetPropertyValue(fill,false);
        }
        if (useBox&&!m_sharedResources) ConfigureBoxMaterial(m_material,settings,castSceneShadow);
        if (settings.IsGaussianVolume())
        {
            const auto filterProperty=m_material->FindPropertyIndex(Name("impostor.normalFilteringStrength"));
            if(filterProperty.IsValid()) m_material->SetPropertyValue(filterProperty,AZStd::clamp(settings.m_normalFilteringStrength,0.f,1.f));
            const auto debugProperty=m_material->FindPropertyIndex(Name("impostor.volumeDebug"));
            const uint32_t debugMode=settings.IsLightweightGaussian()?static_cast<uint32_t>(settings.m_volumeDebug):0u;
            if(debugProperty.IsValid() && m_material->GetPropertyValue<uint32_t>(debugProperty)!=debugMode)
                m_material->SetPropertyValue(debugProperty,debugMode);
            for(const auto& option : {AZStd::pair<const char*,bool>{"impostor.skipEmptySpace",settings.IsLightweightGaussian()&&settings.m_skipEmptySpace},
                AZStd::pair<const char*,bool>{"impostor.limitSceneDepth",settings.IsLightweightGaussian()&&settings.m_limitSceneDepth}})
            {
                const auto property=m_material->FindPropertyIndex(Name(option.first));
                if(property.IsValid() && m_material->GetPropertyValue<bool>(property)!=option.second)
                    m_material->SetPropertyValue(property,option.second);
            }
            const auto opacity = m_material->FindPropertyIndex(Name("impostor.gaussianOpacity"));
            const float scale = AZStd::clamp(settings.m_gaussianOpacity, 0.05f, 2.f);
            if (opacity.IsValid() && m_material->GetPropertyValue<float>(opacity) != scale)
                m_material->SetPropertyValue(opacity, scale);
            const auto specular = m_material->FindPropertyIndex(Name("impostor.gaussianSpecular"));
            const float strength = AZStd::clamp(settings.m_gaussianSpecular, 0.f, 1.f);
            if (specular.IsValid() && m_material->GetPropertyValue<float>(specular) != strength)
                m_material->SetPropertyValue(specular, strength);
            const auto width = m_material->FindPropertyIndex(Name("impostor.gaussianSpecularWidth"));
            const float highlightWidth = AZStd::clamp(settings.m_gaussianSpecularWidth, 0.25f, 2.f);
            if (width.IsValid() && m_material->GetPropertyValue<float>(width) != highlightWidth)
                m_material->SetPropertyValue(width, highlightWidth);
            const auto sun = m_material->FindPropertyIndex(Name("impostor.gaussianSunStrength"));
            const float sunStrength = AZStd::clamp(settings.m_gaussianSunStrength, 0.f, 1.f);
            if (sun.IsValid() && m_material->GetPropertyValue<float>(sun) != sunStrength)
                m_material->SetPropertyValue(sun, sunStrength);
            const auto gradient = m_material->FindPropertyIndex(Name("impostor.gaussianGradientLighting"));
            if (gradient.IsValid() && m_material->GetPropertyValue<bool>(gradient) != settings.m_gaussianGradientLighting)
                m_material->SetPropertyValue(gradient, settings.m_gaussianGradientLighting);
            const auto centers = m_material->FindPropertyIndex(Name("impostor.useSurfaceCenters"));
            if (centers.IsValid() && m_material->GetPropertyValue<bool>(centers) != settings.m_surfaceCenterGuide)
                m_material->SetPropertyValue(centers, settings.m_surfaceCenterGuide);
            const auto nearest = m_material->FindPropertyIndex(Name("impostor.gaussianNearest"));
            if (nearest.IsValid() && m_material->GetPropertyValue<bool>(nearest) != settings.m_gaussianNearest)
                m_material->SetPropertyValue(nearest, settings.m_gaussianNearest);
        }
        if (streamChunks)
        {
            const auto streams = m_material->FindPropertyIndex(Name("impostor.volumeStreamsChunks"));
            if (streams.IsValid() && m_material->GetPropertyValue<bool>(streams))
            {
                const Vector3 cameraOffset = (world.GetInverse().TransformPoint(view->GetCameraTransform().GetTranslation()) -
                    settings.m_center * nonUniformScale) / nonUniformScale;
                const auto brickGrid = m_material->FindPropertyIndex(Name("impostor.volumeBrickGrid"));
                if (brickGrid.IsValid() && m_material->GetPropertyValue<bool>(brickGrid))
                {
                    const auto mask = m_material->FindPropertyIndex(Name("impostor.volumeBrickMask"));
                    AZStd::array<uint32_t, 4> masks = {m_material->GetPropertyValue<uint32_t>(mask), 0, 0, 0};
                    const auto gridProperty = m_material->FindPropertyIndex(Name("impostor.volumeBrickSize"));
                    const uint32_t grid = gridProperty.IsValid() ?
                        AZStd::clamp(m_material->GetPropertyValue<uint32_t>(gridProperty), 3u, 5u) : 3u;
                    for (unsigned word = 1; word < masks.size(); ++word)
                    {
                        const auto property = m_material->FindPropertyIndex(Name(
                            AZStd::string::format("impostor.volumeBrickMask%u", word)));
                        if (property.IsValid())
                            masks[word] = m_material->GetPropertyValue<uint32_t>(property);
                    }
                    UpdateFineBricks(masks, grid, cameraOffset * nonUniformScale,
                        settings.IsLightweightGaussian() && !settings.m_streamVolumeChunks ? 0.f : coverage, assetId, settings);
                }
                else
                {
                    const auto rows = m_material->FindPropertyIndex(Name("impostor.volumeChunkRows"));
                    const bool splitY = rows.IsValid() && m_material->GetPropertyValue<uint32_t>(rows) == 2;
                    const auto halves = m_material->FindPropertyIndex(Name("impostor.volumeCameraHalves"));
                    const bool cameraHalves = halves.IsValid() && m_material->GetPropertyValue<bool>(halves);
                    int wantedSide = -1;
                    if (coverage >= (m_fineSide < 0 ? 0.045f : 0.035f))
                    {
                        if (cameraHalves)
                        {
                            const Vector3 direction = cameraOffset * nonUniformScale;
                            const Vector3 magnitude = direction.GetAbs();
                            int axis = magnitude.GetX() >= magnitude.GetY() ? 0 : 1;
                            if (magnitude.GetZ() > magnitude.GetElement(axis))
                                axis = 2;
                            if (m_fineSide >= 0)
                            {
                                const int previousAxis = m_fineSide / 2;
                                if (magnitude.GetElement(previousAxis) >= magnitude.GetElement(axis) * 0.88f)
                                    axis = previousAxis;
                            }
                            wantedSide = axis * 2 + int(direction.GetElement(axis) >= 0.f);
                        }
                        else
                        {
                            const float deadZone = proxyRadius * 0.05f;
                            const auto chooseSide = [&](float offset, int previous)
                            {
                                return m_fineSide < 0 || std::abs(offset) > deadZone ? int(offset >= 0.f) : previous;
                            };
                            wantedSide = chooseSide(cameraOffset.GetX(), m_fineSide & 1);
                            if (splitY)
                                wantedSide |= chooseSide(cameraOffset.GetY(), (m_fineSide >> 1) & 1) << 1;
                        }
                    }
                    const char* properties[] = {"impostor.fineSurface", "impostor.fineNormals", "impostor.fineProperties"};
                    const auto now = AZStd::chrono::steady_clock::now();
                    const float elapsed = AZStd::clamp(AZStd::chrono::duration<float>(now - m_lastChunkTick).count(), 0.f, 0.05f);
                    m_lastChunkTick = now;
                    const auto blendProperty = m_material->FindPropertyIndex(Name("impostor.fineBlend"));
                    if (m_boundFineSide >= 0)
                    {
                        const float target = wantedSide == m_boundFineSide ? 1.f : 0.f;
                        const float next = m_fineBlend + AZStd::clamp(target - m_fineBlend, -elapsed * 5.f, elapsed * 5.f);
                        if (next != m_fineBlend)
                        {
                            m_fineBlend = next;
                            m_material->SetPropertyValue(blendProperty, m_fineBlend);
                        }
                    }
                    if (wantedSide != m_fineSide && m_fineBlend == 0.f)
                    {
                        m_material->SetPropertyValue(m_material->FindPropertyIndex(Name("impostor.fineSide")), int32_t(-1));
                        for (const char* property : properties)
                            m_material->SetPropertyValue(m_material->FindPropertyIndex(Name(property)), Data::Instance<RPI::Image>{});
                        m_fineImages = {};
                        m_boundFineSide = -1;
                        m_fineSide = wantedSide;
                    }
                    if (wantedSide >= 0 && wantedSide == m_fineSide && m_boundFineSide != wantedSide)
                    {
                        AZStd::string materialPath;
                        Data::AssetCatalogRequestBus::BroadcastResult(materialPath, &Data::AssetCatalogRequests::GetAssetPathById, assetId);
                        const char* channels[] = {"surface", "normals", "surfaceproperties"};
                        bool ready = true;
                        for (size_t channel = 0; channel < m_fineImages.size(); ++channel)
                        {
                            auto& image = m_fineImages[channel];
                            if (!image.GetId().IsValid() && !materialPath.empty())
                            {
                                IO::Path path(materialPath.c_str());
                                path.ReplaceFilename(AZStd::string::format("fine%d%s.voltex.streamingimage", wantedSide, channels[channel]).c_str());
                                Data::AssetId imageId;
                                Data::AssetCatalogRequestBus::BroadcastResult(imageId, &Data::AssetCatalogRequests::GetAssetIdByPath,
                                    path.StringAsPosix().c_str(), azrtti_typeid<RPI::StreamingImageAsset>(), false);
                                if (imageId.IsValid())
                                    image = Data::AssetManager::Instance().GetAsset<RPI::StreamingImageAsset>(imageId, Data::AssetLoadBehavior::QueueLoad);
                            }
                            ready = ready && image.IsReady();
                        }
                        if (ready)
                        {
                            for (size_t channel = 0; channel < m_fineImages.size(); ++channel)
                            {
                                Data::Instance<RPI::Image> image = RPI::StreamingImage::FindOrCreate(m_fineImages[channel]);
                                if (!image)
                                {
                                    ready = false;
                                    break;
                                }
                                m_material->SetPropertyValue(m_material->FindPropertyIndex(Name(properties[channel])), image);
                            }
                            if (ready)
                            {
                                m_material->SetPropertyValue(m_material->FindPropertyIndex(Name("impostor.fineSide")), int32_t(wantedSide));
                                m_boundFineSide = wantedSide;
                            }
                        }
                    }
                }
            }
        }
        if ((useBox || limitVolumeBounds) && m_material->NeedsCompile() && !m_material->Compile() && !m_showing)
            return "Waiting for proxy material";

        Transform proxyTransform = world;
        if (!useVoxel)
        {
            proxyTransform.SetTranslation(world.TransformPoint(settings.m_center * nonUniformScale));
            proxyTransform.SetUniformScale(proxyRadius * std::abs(world.GetUniformScale()));
        }
        m_processor->SetTransform(m_mesh, proxyTransform, nonUniformScale);
        const bool show = m_sourceVisible && m_processor->GetModel(m_mesh) != nullptr;
        if (show != m_showing)
        {
            Render::MeshComponentRequestBus::Event(source, &Render::MeshComponentRequests::SetVisibility, show ? false : m_sourceVisible);
            m_processor->SetVisible(m_mesh, show);
            m_showing = show;
        }
        if (!m_showing) return "Source mesh";
        if(sharedKey.batchByCell)return "Terrain cell batched proxy";
        if(wantsCellBatch&&!meshInstancing)return "Proxy (terrain batching requires Atom mesh instancing)";
        if (m_usingVoxel) return "Voxel mesh proxy";
        if (settings.IsVolumetricBillboard()) return "Volumetric billboard proxy";
        if (settings.IsLightweightGaussian()) return "Lightweight Gaussian proxy";
        if (settings.IsGaussianVolume()) return "Gaussian volume proxy";
        if (settings.IsVoxelVolume()) return "Voxel volume proxy";
        if (useSurface) return "Six-view surface proxy";
        return m_usingBox ? "Six-view box proxy" : "Billboard proxy";
    }
}
