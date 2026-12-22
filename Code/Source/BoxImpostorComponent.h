#pragma once
#include <AzCore/std/containers/array.h>
#include <memory>
#include <AzCore/std/chrono/chrono.h>
#include <Atom/RPI.Reflect/Image/StreamingImageAsset.h>
#include <AzCore/Component/Component.h>
#include <AzCore/Component/TickBus.h>
#include <AzCore/Asset/AssetSerializer.h>
#include <AzCore/Math/Vector3.h>
#include <AzCore/std/containers/vector.h>
#include <Atom/Feature/Mesh/MeshFeatureProcessorInterface.h>
#include <Atom/RPI.Public/Material/Material.h>

namespace BoxImpostor
{
    enum class CaptureMethod : AZ::u32
    {
        Octahedral,
        SixView
    };

    enum class TierType : AZ::u32
    {
        Octahedral,
        SixViewBox,
        LegacySixViewBillboard = 2,
        Voxel = 3,
        VoxelVolume = 4,
        GaussianVolume = 5,
        VolumetricBillboard = 6,
        LightweightGaussian = 7
    };

    enum class BakedLightingMode { Unknown, Static, Dynamic, DynamicFoliage, LegacyFoliage };
    enum class FoliageLightingDebug : AZ::u32 { Combined, Directional, Sky, Reflections, LeafCoverage };
    enum class RepairDebug : AZ::u32 { Combined, PrimaryOnly, SecondOnly, Highlight };
    enum class BoxCaptureLayout : AZ::u32 { Faces6, Corners8, CornersAndFaces14, FrontBackGapFill, CornersFirstGapFill, CornerOctants, AdaptiveCornerFaces, ConnectedCornerFaces, FusedSurfaceAtlas, ConnectedSurfaceAtlas, UnmaskedClamshells14, SourceConnectedAtlas, SourceConnectedFaces6, SourceConnectedCorners8 };
    enum class VolumeDebug : AZ::u32 { Off, OccupiedBricks, LoadedDetail, RayWork, SceneDepthLimit, BaseColor, ShadingNormal, CapturedRoughness, FilteredRoughness, DiffuseOnly, SpecularOnly };

    struct Settings
    {
        AZ_TYPE_INFO(Settings,"{E68996B3-0A20-500F-B6C1-A619D10641B3}");
        static void Reflect(AZ::ReflectContext*);
        bool IsVoxel() const { return false; }
        bool IsVoxelVolume() const { return false; }
        bool IsLightweightGaussian() const { return false; }
        bool IsGaussianVolume() const { return false; }
        bool IsVolumetricBillboard() const { return false; }
        bool IsVolume() const { return false; }
        bool SupportsVolumeRefinement() const { return IsVolumetricBillboard() || IsLightweightGaussian(); }
        bool IsDensityVolume() const { return IsGaussianVolume() || IsVolumetricBillboard(); }
        uint32_t MaxVoxelResolution() const
        {
            if (IsGaussianVolume())
                return 192u;
            return IsVolumetricBillboard() ? 128u : 32u;
        }
        uint32_t MaxTileResolution() const { return IsVolumetricBillboard() ? 256u : 512u; }
        uint32_t VolumeMethod() const { return IsVolumetricBillboard() ? 4u : (IsGaussianVolume() ? 3u : 2u); }
        AZ::Crc32 VoxelResolutionVisibility() const;
        AZ::Crc32 RefinementSettingsVisibility() const;
        AZ::Crc32 SliceSettingsVisibility() const;
        AZ::Crc32 DensitySettingsVisibility() const;
        AZ::Crc32 GaussianSettingsVisibility() const;
        float m_gaussianSpread = 1.f;
        float m_gaussianOpacity = 1.f;
        float m_gaussianSpecular = 1.f;
        float m_gaussianSpecularWidth = 1.f;
        float m_gaussianSunStrength = 1.f;
        bool m_gaussianGradientLighting = false;
        bool m_captureHiddenBranches = false;
        AZ::Crc32 LightweightSettingsVisibility() const;
        bool m_gaussianNearest = false;
        bool m_surfaceCenterGuide = true;
        float m_gaussianOpacityCleanup = 0.f;
        uint32_t CaptureSlabsPerAxis() const { return m_captureSlabs == 0 ? m_voxelResolution : m_captureSlabs; }
        void OnVoxelModelChanged() { m_sourceModel = {}; }
        AZ::Crc32 VoxelVisibility() const;
        AZ::Crc32 CaptureVisibility() const;
        AZ::Crc32 SixViewVisibility() const;
        AZ::Crc32 AxisViewVisibility() const;
        AZ::Crc32 OwnershipVisibility() const;
        AZ::Crc32 SourceCoverageVisibility() const;
        bool m_sharedCornerDepth=false;
        bool UsesSharedCornerDepth() const { return m_sharedCornerDepth && m_type==TierType::SixViewBox && (static_cast<unsigned>(m_captureLayout)<=3 || IsUnmaskedClamshellCapture()); }
        bool IsCornerCapture() const { return m_type==TierType::SixViewBox && m_captureLayout!=BoxCaptureLayout::Faces6; }
        AZ::u32 OnCaptureLayoutChanged();
        bool MigrateBoxCaptureLayout();
        void NormalizeBoxCaptureForBake();
        BoxCaptureLayout GetBakedBoxRenderLayout() const;
        bool IsFootprintCapture() const { return m_type==TierType::SixViewBox && (m_captureLayout==BoxCaptureLayout::AdaptiveCornerFaces || m_captureLayout==BoxCaptureLayout::ConnectedCornerFaces || m_captureLayout==BoxCaptureLayout::FusedSurfaceAtlas || IsConnectedSurfaceCapture()); }
        bool IsSourceConnectedCapture() const { return m_type==TierType::SixViewBox && (m_captureLayout==BoxCaptureLayout::SourceConnectedAtlas || m_captureLayout==BoxCaptureLayout::SourceConnectedFaces6 || m_captureLayout==BoxCaptureLayout::SourceConnectedCorners8); }
        bool IsConnectedSurfaceCapture() const { return m_type==TierType::SixViewBox && (m_captureLayout==BoxCaptureLayout::ConnectedSurfaceAtlas || IsSourceConnectedCapture()); }
        AZ::Crc32 ConnectedSurfaceVisibility() const;
        AZ::Crc32 SharedSurfaceVisibility() const;
        AZ::Crc32 FootprintVisibility() const;
        uint32_t m_connectedSurfaceResolution=64;
        uint32_t m_connectedDetailPercent=100;
        bool m_streamAutomaticMaterial=false;
        bool m_batchByTerrainCell = false;
        bool m_farBillboard=false;
        bool IsFarBillboard() const {return m_farBillboard&&IsSourceConnectedCapture()&&m_captureLayout!=BoxCaptureLayout::SourceConnectedCorners8;}
        uint32_t m_bakedTextureBytes=0;
        bool IsUnmaskedClamshellCapture() const { return m_type==TierType::SixViewBox && m_captureLayout==BoxCaptureLayout::UnmaskedClamshells14; }
        bool UsesCaptureCube() const { return IsOctantCapture() || IsFootprintCapture() || IsUnmaskedClamshellCapture(); }
        bool IsOctantCapture() const { return m_type==TierType::SixViewBox && m_captureLayout==BoxCaptureLayout::CornerOctants; }
        bool IsOrderedCornerCapture() const { return m_type==TierType::SixViewBox && m_captureLayout==BoxCaptureLayout::CornersFirstGapFill; }
        bool IsClamshellCapture() const { return m_type==TierType::SixViewBox && m_captureLayout==BoxCaptureLayout::FrontBackGapFill; }
        BoxCaptureLayout m_captureLayout=BoxCaptureLayout::SourceConnectedCorners8;
        AZ::Vector3 m_pairScales=AZ::Vector3(1.f,.998f,.996f);
        bool m_sixViewUseFill = false;
        bool m_captureSecondDepth = false;
        bool m_packedMidpointDepth = false;
        bool m_sparseSurfaceBake = false;
        bool m_supplementalPatches = false;
        float m_surfaceFootprintScale = 1.f;
        float m_depthSmoothing = 0.f;
        bool m_captureOwnership = false;
        bool m_sourceSurfaceCoverage = false;
        bool m_compactCaptureAtlas = true;
        bool m_captureColors = false;
        bool m_fitProxyStrips = false;
        bool m_sharedSurfaceEarlyDepth = true;
        bool m_foliageCoverage = false;
        bool m_dynamicFoliageLighting = true;
        bool m_foliageVolumeLighting = false;
        float m_foliageVolumeStrength = .65f;
        float m_foliageTransmission = .35f;
        float m_foliageSkyFill = .5f;
        float m_foliageSunStrength = 1.5f;
        FoliageLightingDebug m_foliageLightingDebug = FoliageLightingDebug::Combined;
        bool UsesDynamicFoliageLighting() const { return IsSourceConnectedCapture() && m_dynamicFoliageLighting && !UsesBakedLighting(); }
        bool m_bakeOriginalLighting = false;
        float m_bakedLightingExposure = 1.f;
        bool UsesBakedLighting() const { return IsSourceConnectedCapture() && m_bakeOriginalLighting; }
        BakedLightingMode GetBakedLightingMode() const;
        bool m_sharedSceneDepth = true;
        float m_boxSpecularStrength = 0.5f;
        float m_boxRoughness = 0.5f;
        bool m_cachedSunShadow = false;
        bool m_castSceneShadows = false;
        float m_sceneShadowCoverage = 1.f;
        bool m_fastShadowReconstruction = false;
        bool m_showPanelOutlines = false;
        bool m_showRayWork = false;
        float m_sceneShadowDistance = 0.f; // zero = unlimited (landmark override)
        AZ::EntityId m_shadowSun=AZ::EntityId();
        float m_shadowStrength = 0.75f;
        float m_shadowBias = 0.75f;
        bool m_usePackedDepth = true;
        uint32_t m_packedLayerLimit = 2;
        float m_peelSeparation = 0.25f;
        uint32_t m_secondDepthDivisor = 2;
        uint32_t m_repairRadius = 0;
        float m_repairTolerance = 1.f;
        float m_depthSearchDensity = 2.f;
        RepairDebug m_repairDebug = RepairDebug::Combined;
        AZ::Crc32 OctahedralVisibility() const;
        TierType m_type = TierType::SixViewBox;
        AZ::Uuid m_tierId = AZ::Uuid::CreateNull();
        CaptureMethod m_method=CaptureMethod::SixView;
        uint32_t m_grid=8;
        uint32_t m_resolution=256;
        uint32_t m_voxelResolution = 16;
        bool m_lightweightMidpoint = false;
        bool m_lightweightExtraLayers = false;
        bool UsesExtraLayers() const { return IsLightweightGaussian() ? m_lightweightExtraLayers : m_extraLongAxisLayers; }
        bool m_midpointCapture = true;
        uint32_t m_captureSlabs = 0;
        bool m_extraLongAxisLayers = true;
        bool m_blendFoliage = false;
        bool m_paletteCompression = false;
        bool m_streamVolumeChunks = false;
        uint32_t m_chunkGrid = 3;
        bool m_skipEmptySpace = false;
        bool m_limitSceneDepth = false;
        bool m_packOccupiedBricks = false;
        bool m_compactLighting = false;
        float m_detailScreenHeight = 0.045f;
        uint32_t m_detailBudgetMiB = 32;
        VolumeDebug m_volumeDebug = VolumeDebug::Off;
        float m_normalFilteringStrength = 1.f;
        bool m_hemisphere=false;
        float m_padding=0.08f;
        float m_alphaCutoff=0.5f;
        float m_threshold=0.08f;
        AZ::Crc32 LodEditorVisibility() const;
        bool m_lodEditorVisible=true;
        float m_hysteresis=0.15f;
        bool m_useVoxelLod = true;
        bool m_sixViewBox = true;
        float m_billboardThreshold = 0.025f;
        AZ::Data::Asset<AZ::RPI::ModelAsset> m_voxelModel{AZ::Data::AssetLoadBehavior::PreLoad};
        AZ::Data::Asset<AZ::RPI::ModelAsset> m_surfaceModel{AZ::Data::AssetLoadBehavior::PreLoad};
        AZ::Vector3 m_center=AZ::Vector3::CreateZero();
        float m_radius=1.f;
        AZ::Data::AssetId m_sourceModel;
        AZStd::string m_output="Impostors/BoxImpostor";
        AZ::Data::Asset<AZ::RPI::MaterialAsset> m_material{AZ::Data::AssetLoadBehavior::PreLoad};
    };

    struct LodChain
    {
        AZ_TYPE_INFO(LodChain, "{E4FF3F8F-C4F9-5067-B2BE-F20D0B204B72}");
        static void Reflect(AZ::ReflectContext* context);
        void Initialize(Settings& legacy);
        void QueueBakedAssets();
        AZStd::vector<Settings> m_tiers;
        bool m_editTierList=true;
        AZ::u32 m_legacyLod3BatchLayer = 0;
        float m_hysteresis = 0.15f;
        bool m_useVoxelLod = true;
        bool m_initialized = false;
    };

    // Owned rendering handle; never creates physics or changes the source transform.
    struct SharedProxyResources;
    class Proxy
    {
    public:
        struct LodDiagnostic
        {
            bool valid=false;
            float coverage=0,distance=0,enter=0,exit=0;
            float perspectiveCoverageScale=0;
            size_t ready=0,tier=0;
        };
        const LodDiagnostic& GetLodDiagnostic() const { return m_lodDiagnostic; }
        static constexpr size_t PreviewSource = static_cast<size_t>(-1);
        const char* Tick(AZ::EntityId source, const LodChain& chain, size_t previewTier = 0);
        size_t GetVisibleTier() const { return m_showing ? m_activeTier : 0; }
        void Reset();
        ~Proxy() { Reset(); }
    private:
        LodDiagnostic m_lodDiagnostic;
        AZ::EntityId m_source;
        bool m_sourceVisible=true;
        bool m_showing=false;
        AZ::Render::MeshFeatureProcessorInterface* m_processor=nullptr;
        AZ::Render::MeshFeatureProcessorInterface::MeshHandle m_mesh;
        AZ::Data::Instance<AZ::RPI::Material> m_material;
        AZ::Data::Asset<AZ::RPI::MaterialAsset> m_streamedPending;
        std::shared_ptr<SharedProxyResources> m_sharedResources;
        AZStd::array<AZ::Data::Asset<AZ::RPI::StreamingImageAsset>, 3> m_fineImages;
        static constexpr size_t FineBrickBudget = 4;
        struct FineBrick
        {
            AZStd::array<AZ::Data::Asset<AZ::RPI::StreamingImageAsset>, 3> m_assets;
            int m_id = -1;
            float m_blend = 0.f;
            bool m_bound = false;
        };
        AZStd::array<FineBrick, FineBrickBudget> m_fineBricks;
        void UpdateFineBricks(const AZStd::array<uint32_t, 4>& mask, uint32_t grid, const AZ::Vector3& cameraDirection, float coverage,
            const AZ::Data::AssetId& materialId, const Settings& settings);
        int m_fineSide = -1;
        int m_boundFineSide = -1;
        float m_fineBlend = 0.f;
        AZStd::chrono::steady_clock::time_point m_lastChunkTick;
        AZ::Data::AssetId m_proxyAssetId;
        bool m_usingVoxel = false;
        bool m_usingBox = false;
        bool m_usingTightBounds = false;
        bool m_blendingFoliage = false;
        bool m_sceneShadowActive = false;
        size_t m_activeTier = 0;
    };
    class BoxImpostorComponent final : public AZ::Component, private AZ::TickBus::Handler
    {
    public:
        AZ_COMPONENT(BoxImpostorComponent,"{5D7008FA-8CD8-56FC-8599-25F3060027D3}");
        static void Reflect(AZ::ReflectContext*);
        static void GetRequiredServices(AZ::ComponentDescriptor::DependencyArrayType& services);
        static void GetProvidedServices(AZ::ComponentDescriptor::DependencyArrayType& services);
        Settings m_settings;
        LodChain m_chain;
        void Activate() override { m_chain.Initialize(m_settings); m_chain.QueueBakedAssets(); AZ::TickBus::Handler::BusConnect(); }
        void Deactivate() override { AZ::TickBus::Handler::BusDisconnect(); m_proxy.Reset(); }
    private:
        void OnTick(float,AZ::ScriptTimePoint) override { m_proxy.Tick(GetEntityId(),m_chain); }
        Proxy m_proxy;
    };
}
