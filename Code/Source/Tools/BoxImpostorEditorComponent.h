#pragma once
#include "ImpostorBaker.h"
#include "AutoLodPlan.h"
#include "BakeImportGate.h"
#include <AzCore/Asset/AssetCommon.h>
#include <Atom/RPI.Reflect/Image/StreamingImageAsset.h>
#include <AzToolsFramework/ToolsComponents/EditorComponentBase.h>
#include <AzToolsFramework/Entity/EditorEntityContextBus.h>
#include <QPointer>

class QProgressDialog;

namespace BoxImpostor
{
    class BoxImpostorEditorComponent final : public AzToolsFramework::Components::EditorComponentBase, private AZ::TickBus::Handler,
          private AzToolsFramework::EditorEntityContextNotificationBus::Handler, private AZ::Data::AssetBus::MultiHandler
    {
    public:
        AZ_EDITOR_COMPONENT(BoxImpostorEditorComponent,"{85B56965-44D2-5C72-9677-5272FF9FD631}");
        static void Reflect(AZ::ReflectContext*);
        static void GetRequiredServices(AZ::ComponentDescriptor::DependencyArrayType& services) { BoxImpostorComponent::GetRequiredServices(services); }
        static void GetProvidedServices(AZ::ComponentDescriptor::DependencyArrayType& services) { BoxImpostorComponent::GetProvidedServices(services); }
        static void GetIncompatibleServices(AZ::ComponentDescriptor::DependencyArrayType& s) { s.push_back(AZ_CRC_CE("ImpostorService")); }
        void Activate() override;
        void Deactivate() override;
        void BuildGameEntity(AZ::Entity*) override;
    private:
        void OnTick(float,AZ::ScriptTimePoint) override;
        void OnAssetReloaded(AZ::Data::Asset<AZ::Data::AssetData>) override;
        BakeImportGate m_materialImportGate;
        AZ::Data::AssetId m_observedMaterial;
        bool m_materialInputsReady=false;
        float m_imageRetrySeconds=0;
        void CleanupCommittedRevision();
        void OnStartPlayInEditorBegin() override;
        void OnStopPlayInEditor() override;
        AZ::u32 Bake();
        AZStd::vector<AZStd::pair<AZ::u32, AZStd::string>> LodChoices() const;
        void UpdateTierVisibility();
        AZ::u32 OnSelectedTierChanged();
        AZ::u32 OnEditTierListChanged();
        AZ::Crc32 SelectedTierVisibility() const;
        bool IsSwitchDistanceReadOnly() const;
        AZ::u32 ApplySwitchDistance();
        bool m_editTierList = false;
        float m_switchDistance = 0.f;
        bool StartAutomaticTier();
        bool AppendFarBillboardTier(AZStd::vector<Settings>& tiers);
        void AbortAutomaticBake();
        AZ::Crc32 AutomaticLodVisibility() const;
        bool m_generateAutomaticLods=false;
        AutoLod::Preset m_automaticLodPreset=AutoLod::Preset::Balanced;
        bool m_autoRunning=false;
        size_t m_autoIndex=0;
        AZStd::vector<Settings> m_autoTiers;
        bool IsBakePending() const;
        AZ::u32 Cancel();
        AZ::u32 ExportMaskMesh();
        AZ::u32 OpenBakeFolder();
        AZ::u32 ExportMesh(Settings* voxelTier);
        bool UpdateVoxelBake();
        void ShowBakeProgress();
        void UpdateBakeProgress();
        void CloseBakeProgress();
        Settings m_settings;
        LodChain m_chain;
        AZ::u32 m_selectedTier = 1;
        Baker m_baker;
        Proxy m_proxy;
        QPointer<QProgressDialog> m_bakeProgress;
        AZ::Uuid m_queuedVoxelTier = AZ::Uuid::CreateNull();
        int m_voxelStartFrames = 0;
        AZStd::string m_status="Ready to bake a loaded static mesh";
        AZ::u32 m_capturePercent = 0;
        AZStd::string m_pendingMaterial;
        uint32_t m_pendingBakeRevision = 0;
        AZStd::string m_pendingVoxel;
        AZ::Uuid m_pendingVoxelTier = AZ::Uuid::CreateNull();
        AZ::Data::AssetId m_pendingVoxelSource;
        AZ::Data::Asset<AZ::RPI::ModelAsset> m_loadingVoxel;
        AZ::Data::Asset<AZ::RPI::MaterialAsset> m_loadingMaterial;
        AZ::Data::Asset<AZ::RPI::ModelAsset> m_loadingSurface;
        AZ::Data::Asset<AZ::RPI::StreamingImageAsset> m_loadingAtlas;
        AZ::Data::Asset<AZ::RPI::StreamingImageAsset> m_loadingNormalDepth;
        AZ::Data::Asset<AZ::RPI::StreamingImageAsset> m_loadingFillAtlas,m_loadingFillDepth;
        AZ::Data::Asset<AZ::RPI::StreamingImageAsset> m_loadingPackedDepth,m_loadingSunShadow,m_loadingOwnership;
        Settings m_pendingSettings;
        bool m_hasPendingSettings = false;
        float m_importWaitSeconds = 0.f;
        AZStd::chrono::steady_clock::time_point m_importLastTick{};
        unsigned m_importRetries = 0;
        bool m_preview=false;
        bool m_playing = false;
        AZStd::string m_lodStatus = "Waiting for a baked material";
        AZStd::string m_lodDiagnostic="Waiting for LOD measurement";
        float m_lodDiagnosticSeconds=0;
        AZStd::string m_textureVramEstimate;
        AZStd::string m_lightingBakeStatus="Not baked";
    };
}
