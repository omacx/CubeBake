#include "BoxImpostorEditorComponent.h"
#include "VoxelMesh.h"
#include "AtlasRevision.h"
#include <AzCore/Serialization/EditContext.h>
#include <AzCore/Serialization/SerializeContext.h>
#include <AzCore/Asset/AssetManager.h>
#include <AzCore/Asset/AssetCommon.h>
#include <AzFramework/Asset/AssetCatalogBus.h>
#include <AzToolsFramework/API/ToolsApplicationAPI.h>
#include <AtomLyIntegration/CommonFeatures/Mesh/MeshComponentBus.h>
#include <Atom/RPI.Reflect/Model/ModelLodAsset.h>
#include <AzCore/IO/FileIO.h>
#include <AzCore/IO/Path/Path.h>
#include <AzCore/IO/SystemFile.h>
#include <AzCore/Settings/SettingsRegistry.h>
#include <AzCore/std/optional.h>
#include <array>
#include <map>
#include <QProgressDialog>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QUrl>
#include <AzCore/Utils/Utils.h>

namespace BoxImpostor
{
    void BoxImpostorEditorComponent::Reflect(AZ::ReflectContext* context)
    {
        if(auto* sc=azrtti_cast<AZ::SerializeContext*>(context))
        {
            sc->Class<BoxImpostorEditorComponent,AzToolsFramework::Components::EditorComponentBase>()->Version(11)
                ->Field("Settings",&BoxImpostorEditorComponent::m_settings)->Field("PendingMaterial",&BoxImpostorEditorComponent::m_pendingMaterial)
                ->Field("LodChain", &BoxImpostorEditorComponent::m_chain)
                ->Field("PendingBakeRevision", &BoxImpostorEditorComponent::m_pendingBakeRevision)
                ->Field("SelectedTier", &BoxImpostorEditorComponent::m_selectedTier)
                ->Field("EditTierList", &BoxImpostorEditorComponent::m_editTierList)
                ->Field("SwitchDistance", &BoxImpostorEditorComponent::m_switchDistance)
                ->Field("GenerateAutomaticLods", &BoxImpostorEditorComponent::m_generateAutomaticLods)
                ->Field("AutomaticLodPreset", &BoxImpostorEditorComponent::m_automaticLodPreset)
                ->Field("PendingVoxel", &BoxImpostorEditorComponent::m_pendingVoxel)
                ->Field("PendingVoxelTier", &BoxImpostorEditorComponent::m_pendingVoxelTier)
                ->Field("PendingVoxelSource", &BoxImpostorEditorComponent::m_pendingVoxelSource)
                ->Field("PendingSettings", &BoxImpostorEditorComponent::m_pendingSettings)
                ->Field("HasPendingSettings", &BoxImpostorEditorComponent::m_hasPendingSettings)
                ->Field("Preview", &BoxImpostorEditorComponent::m_preview)
                ->Field("Status", &BoxImpostorEditorComponent::m_status)
                ->Field("CapturePercent", &BoxImpostorEditorComponent::m_capturePercent)
                ->Field("LodStatus", &BoxImpostorEditorComponent::m_lodStatus)
                ->Field("LodDiagnostic", &BoxImpostorEditorComponent::m_lodDiagnostic)
                ->Field("TextureVramEstimate", &BoxImpostorEditorComponent::m_textureVramEstimate)
                ->Field("LightingBakeStatus", &BoxImpostorEditorComponent::m_lightingBakeStatus);
            if(auto* ec=sc->GetEditContext())
            {
                ec->Class<BoxImpostorEditorComponent>("Eight-corner Box Impostor","Bake Eight-corner Box Impostor LOD tiers")
                    ->ClassElement(AZ::Edit::ClassElements::EditorData,"")
                    ->Attribute(AZ::Edit::Attributes::Category,"Rendering")
                    ->Attribute(AZ::Edit::Attributes::AppearsInAddComponentMenu,AZ_CRC_CE("Game"))
                    ->Attribute(AZ::Edit::Attributes::AutoExpand,true)
                    ->DataElement(AZ::Edit::UIHandlers::ComboBox, &BoxImpostorEditorComponent::m_selectedTier, "LOD",
                        "Select a tier to edit and preview. LOD 0 shows the source mesh.")
                    ->Attribute(AZ::Edit::Attributes::GenericValueList, &BoxImpostorEditorComponent::LodChoices)
                    ->Attribute(AZ::Edit::Attributes::ChangeNotify, &BoxImpostorEditorComponent::OnSelectedTierChanged)
                    ->Attribute(AZ::Edit::Attributes::ReadOnly, &BoxImpostorEditorComponent::IsBakePending)
                    ->DataElement(0, &BoxImpostorEditorComponent::m_preview, "Preview selected LOD",
                        "Turn off to check automatic switching while editing the selected tier.")
                    ->DataElement(0, &BoxImpostorEditorComponent::m_editTierList, "Edit full LOD list", "Show every tier and allow adding, removing or reordering tiers.")
                    ->Attribute(AZ::Edit::Attributes::ChangeNotify, &BoxImpostorEditorComponent::OnEditTierListChanged)
                    ->Attribute(AZ::Edit::Attributes::ReadOnly, &BoxImpostorEditorComponent::IsBakePending)
                    ->DataElement(0, &BoxImpostorEditorComponent::m_switchDistance, "Switch distance",
                        "Enter a distance from the object center using the current perspective viewport as reference. CubeBake saves the equivalent screen-height threshold.")
                    ->Attribute(AZ::Edit::Attributes::Suffix, " m")
                    ->Attribute(AZ::Edit::Attributes::Min, 0.001f)
                    ->Attribute(AZ::Edit::Attributes::Visibility, &BoxImpostorEditorComponent::SelectedTierVisibility)
                    ->Attribute(AZ::Edit::Attributes::ReadOnly, &BoxImpostorEditorComponent::IsSwitchDistanceReadOnly)
                    ->Attribute(AZ::Edit::Attributes::ChangeNotify, &BoxImpostorEditorComponent::ApplySwitchDistance)
                    ->DataElement(0, &BoxImpostorEditorComponent::m_chain, "LOD chain", "")
                    ->DataElement(0, &BoxImpostorEditorComponent::m_generateAutomaticLods, "Generate automatic LOD chain", "Bake three connected tiers and a fourth color-only billboard using one full set of captures. Existing LODs remain active until all new tiers are imported.")
                    ->Attribute(AZ::Edit::Attributes::Visibility,&BoxImpostorEditorComponent::AutomaticLodVisibility)
                    ->Attribute(AZ::Edit::Attributes::ReadOnly,&BoxImpostorEditorComponent::IsBakePending)
                    ->DataElement(AZ::Edit::UIHandlers::ComboBox, &BoxImpostorEditorComponent::m_automaticLodPreset, "Automatic LOD preset", "Performance, balanced, or quality. Applies on the next automatic bake.")
                    ->EnumAttribute(AutoLod::Preset::Performance,"Performance")
                    ->EnumAttribute(AutoLod::Preset::Balanced,"Balanced")
                    ->EnumAttribute(AutoLod::Preset::Quality,"Quality")
                    ->Attribute(AZ::Edit::Attributes::Visibility,&BoxImpostorEditorComponent::AutomaticLodVisibility)
                    ->Attribute(AZ::Edit::Attributes::ReadOnly,&BoxImpostorEditorComponent::IsBakePending)
                    ->DataElement(0, &BoxImpostorEditorComponent::m_lightingBakeStatus, "Active lighting", "Reads the material actually assigned to the selected tier, not the pending bake settings.")
                    ->Attribute(AZ::Edit::Attributes::ReadOnly,true)
                    ->UIElement(AZ::Edit::UIHandlers::Button,"Bake / Rebake","Bake the selected impostor tier or regenerate the automatic chain. Source preview uses LOD 1, and the far billboard rebakes its shared capture.")
                    ->Attribute(AZ::Edit::Attributes::ButtonText,"Bake / Rebake")
                    ->Attribute(AZ::Edit::Attributes::ChangeNotify,&BoxImpostorEditorComponent::Bake)
                    ->Attribute(AZ::Edit::Attributes::ReadOnly,&BoxImpostorEditorComponent::IsBakePending)
                    ->UIElement(AZ::Edit::UIHandlers::Button,"Cancel","")
                    ->Attribute(AZ::Edit::Attributes::ButtonText,"Cancel")
                    ->Attribute(AZ::Edit::Attributes::ChangeNotify,&BoxImpostorEditorComponent::Cancel)
                    ->UIElement(AZ::Edit::UIHandlers::Button,"Open capture folder",
                        "Open PNG capture previews for the selected tier, or its baked atlas folder if previews are not available")
                    ->Attribute(AZ::Edit::Attributes::ButtonText,"Open capture folder")
                    ->Attribute(AZ::Edit::Attributes::ChangeNotify,&BoxImpostorEditorComponent::OpenBakeFolder)
                    ->DataElement(0, &BoxImpostorEditorComponent::m_lodStatus, "Editor LOD", "Which representation is active in the Editor viewport")
                    ->Attribute(AZ::Edit::Attributes::ReadOnly, true)
                    ->DataElement(0, &BoxImpostorEditorComponent::m_lodDiagnostic, "LOD measurement", "Live screen-height percentage, switching thresholds and camera distance for the first eligible tier. Updates twice per second. No rebake needed.")
                    ->Attribute(AZ::Edit::Attributes::ReadOnly, true)
                    ->DataElement(0, &BoxImpostorEditorComponent::m_textureVramEstimate, "Texture memory",
                        "Estimated memory used by baked textures. Streamed detail can increase the total up to the displayed limit. Includes mipmaps, but actual graphics-card usage can be higher.")
                    ->Attribute(AZ::Edit::Attributes::ReadOnly, true)
                    ->DataElement(AZ::Edit::UIHandlers::Slider, &BoxImpostorEditorComponent::m_capturePercent,
                        "Bake progress", "View capture progress or completion of voxel mesh generation. Status shows when Asset Processor finishes.")
                    ->Attribute(AZ::Edit::Attributes::Min, 0u)
                    ->Attribute(AZ::Edit::Attributes::Max, 100u)
                    ->Attribute(AZ::Edit::Attributes::ReadOnly, true)
                    ->DataElement(0,&BoxImpostorEditorComponent::m_status,"Status","")
                    ->Attribute(AZ::Edit::Attributes::ReadOnly,true);
            }
        }
    }
    AZStd::vector<AZStd::pair<AZ::u32, AZStd::string>> BoxImpostorEditorComponent::LodChoices() const
    {
        AZStd::vector<AZStd::pair<AZ::u32, AZStd::string>> choices;
        choices.emplace_back(0u, "LOD 0 - Source mesh");
        for (size_t index = 0; index < m_chain.m_tiers.size(); ++index)
        {
            choices.emplace_back(aznumeric_cast<AZ::u32>(index + 1), AZStd::string::format("LOD %zu", index + 1));
        }
        return choices;
    }

    void BoxImpostorEditorComponent::UpdateTierVisibility()
    {
        m_selectedTier = AZStd::min(m_selectedTier, aznumeric_cast<AZ::u32>(m_chain.m_tiers.size()));
        m_chain.m_editTierList = m_editTierList;
        for (size_t index = 0; index < m_chain.m_tiers.size(); ++index)
        {
            m_chain.m_tiers[index].m_lodEditorVisible = m_editTierList || index + 1 == m_selectedTier;
        }
    }

    AZ::u32 BoxImpostorEditorComponent::OnSelectedTierChanged()
    {
        m_preview = true;
        return OnEditTierListChanged();
    }

    AZ::u32 BoxImpostorEditorComponent::OnEditTierListChanged()
    {
        UpdateTierVisibility();
        return AZ::Edit::PropertyRefreshLevels::EntireTree;
    }

    AZ::Crc32 BoxImpostorEditorComponent::SelectedTierVisibility() const
    {
        return m_selectedTier && m_selectedTier <= m_chain.m_tiers.size() ?
            AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }

    bool BoxImpostorEditorComponent::IsSwitchDistanceReadOnly() const
    {
        return IsBakePending() || m_playing || m_proxy.GetLodDiagnostic().perspectiveCoverageScale <= 0.f;
    }

    AZ::u32 BoxImpostorEditorComponent::ApplySwitchDistance()
    {
        if (!IsSwitchDistanceReadOnly() && m_selectedTier && m_selectedTier <= m_chain.m_tiers.size() && m_switchDistance > 0.f)
        {
            const float scale = m_proxy.GetLodDiagnostic().perspectiveCoverageScale;
            m_chain.m_tiers[m_selectedTier - 1].m_threshold = AZStd::clamp(scale / m_switchDistance, 0.0001f, 1.f);
            SetDirty();
        }
        return AZ::Edit::PropertyRefreshLevels::ValuesOnly;
    }

    void BoxImpostorEditorComponent::Activate()
    {
        EditorComponentBase::Activate();
        const bool initialize = !m_chain.m_initialized;
        m_chain.Initialize(m_settings);
        for(auto& tier:m_chain.m_tiers)tier.MigrateBoxCaptureLayout();
        if(m_generateAutomaticLods&&AppendFarBillboardTier(m_chain.m_tiers))
            m_status="Automatic LOD chain ready (3 connected + far billboard)";
        m_chain.QueueBakedAssets();
        if (m_pendingSettings.m_type == TierType::LegacySixViewBillboard)
            m_pendingSettings.m_type = TierType::SixViewBox;
        if (initialize)
        {
            m_selectedTier = aznumeric_cast<AZ::u32>(m_chain.m_tiers.size());
            if (!m_pendingMaterial.empty())
            {
                auto& tier = m_chain.m_tiers.back();
                tier.m_tierId = AZ::Uuid::CreateRandom();
                m_pendingSettings.m_tierId = tier.m_tierId;
                m_pendingSettings.m_type = tier.m_type;
            }
        }
        UpdateTierVisibility();
        AzToolsFramework::EditorEntityContextNotificationBus::Handler::BusConnect();
        AZ::TickBus::Handler::BusConnect();
    }
    void BoxImpostorEditorComponent::Deactivate()
    {
        AZ::TickBus::Handler::BusDisconnect();
        AZ::Data::AssetBus::MultiHandler::BusDisconnect();
        AzToolsFramework::EditorEntityContextNotificationBus::Handler::BusDisconnect();
        m_baker.Cancel();
        AbortAutomaticBake();
        m_queuedVoxelTier = AZ::Uuid::CreateNull();
        CloseBakeProgress();
        m_proxy.Reset();
        EditorComponentBase::Deactivate();
    }
    void BoxImpostorEditorComponent::OnAssetReloaded(AZ::Data::Asset<AZ::Data::AssetData> asset)
    {
        if(m_pendingMaterial.empty())return;
        if(asset.GetId()==m_observedMaterial)
        {
            m_loadingMaterial=asset;
            m_materialImportGate.OnReload(m_materialInputsReady);
            return;
        }
        for(auto* image:{&m_loadingAtlas,&m_loadingNormalDepth,&m_loadingFillAtlas,&m_loadingFillDepth,
            &m_loadingPackedDepth,&m_loadingSunShadow,&m_loadingOwnership})
            if(image->GetId()==asset.GetId())*image=asset;
    }
    void BoxImpostorEditorComponent::CleanupCommittedRevision()
    {
        if(!m_pendingBakeRevision)return;
        const AZ::IO::Path relative(m_pendingMaterial.c_str());
        if(relative.IsAbsolute())return;
        const AZ::IO::Path project(AZ::Utils::GetProjectPath());
        const auto folder=(project/relative.ParentPath()).LexicallyNormal();
        const auto assets=(project/"Assets").LexicallyNormal();
        const auto folderText=QString::fromUtf8(folder.StringAsPosix().c_str());
        const auto assetsText=QString::fromUtf8(assets.StringAsPosix().c_str())+"/";
        if(!folderText.startsWith(assetsText,Qt::CaseInsensitive) ||
            !AZ::IO::SystemFile::Exists((folder/"Bake.json").c_str()))return;
        QFile metadata(QString::fromUtf8((folder/"Bake.json").c_str()));
        if(!metadata.open(QIODevice::ReadOnly))return;
        const QByteArray marker=QByteArray("\"bakeRevision\":")+QByteArray::number(m_pendingBakeRevision)+",";
        if(!metadata.readAll().contains(marker))return; // A newer publish superseded this import.
        AZ::IO::SystemFile::FindFiles((folder/"*").c_str(),[this,&folder](const char* name,bool isFile)
        {
            if(isFile && AtlasRevision::IsObsoleteRevisionFile(name,m_pendingBakeRevision))
                AZ::IO::SystemFile::Delete((folder/name).c_str());
            return true;
        });
    }
    void BoxImpostorEditorComponent::OnStartPlayInEditorBegin()
    {
        m_playing = true;
        m_proxy.Reset();
        if (m_baker.Busy() || m_autoRunning || !m_queuedVoxelTier.IsNull())
        {
            Cancel();
        }
    }
    void BoxImpostorEditorComponent::OnStopPlayInEditor()
    {
        m_playing = false;
    }
    void BoxImpostorEditorComponent::BuildGameEntity(AZ::Entity* entity)
    {
        auto* component = entity->CreateComponent<BoxImpostorComponent>();
        component->m_settings = m_settings;
        component->m_chain = m_chain;
        component->m_chain.Initialize(component->m_settings);
    }
    AZ::u32 BoxImpostorEditorComponent::OpenBakeFolder()
    {
        using namespace AZ;
        if (m_selectedTier==0 || m_selectedTier>m_chain.m_tiers.size())
        {
            m_status="Choose an LOD tier first";
            return Edit::PropertyRefreshLevels::ValuesOnly;
        }
        const auto& tier=m_chain.m_tiers[m_selectedTier-1];
        AZStd::string materialPath;
        if (!m_pendingMaterial.empty() && m_pendingSettings.m_tierId==tier.m_tierId)
            materialPath=m_pendingMaterial;
        else if (tier.m_material.GetId().IsValid())
            Data::AssetCatalogRequestBus::BroadcastResult(materialPath,&Data::AssetCatalogRequests::GetAssetPathById,tier.m_material.GetId());
        if (materialPath.empty() && m_baker.BakedSettings().m_tierId==tier.m_tierId)
            materialPath=m_baker.MaterialPath();
        if (materialPath.empty())
        {
            m_status="Bake the selected tier to create capture images";
            return Edit::PropertyRefreshLevels::ValuesOnly;
        }
        const IO::Path project(Utils::GetProjectPath());
        const IO::Path sourceFolder=(project/IO::Path(materialPath.c_str()).ParentPath()).LexicallyNormal();
        const IO::Path previews=project/"user"/"ImpostorCapturePreviews"/sourceFolder.Filename();
        auto folder=sourceFolder;
        if (tier.m_type==TierType::SixViewBox && QDir(QString::fromUtf8(previews.c_str())).exists()) folder=previews;
        if (!QDir(QString::fromUtf8(folder.c_str())).exists() ||
            !QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromUtf8(folder.c_str()))))
        {
            m_status="Capture folder is not available yet; complete a bake first";
            return Edit::PropertyRefreshLevels::ValuesOnly;
        }
        return Edit::PropertyRefreshLevels::None;
    }

    bool BoxImpostorEditorComponent::IsBakePending() const
    {
        return m_baker.Busy() || !m_queuedVoxelTier.IsNull() || BakeImportGate::BlocksBake(!m_pendingMaterial.empty(),m_importWaitSeconds) || !m_pendingVoxel.empty();
    }
    AZ::Crc32 BoxImpostorEditorComponent::AutomaticLodVisibility() const
    {
        return !m_chain.m_tiers.empty()&&m_chain.m_tiers.front().m_type==TierType::SixViewBox?
            AZ::Edit::PropertyVisibility::Show:AZ::Edit::PropertyVisibility::Hide;
    }
    void BoxImpostorEditorComponent::AbortAutomaticBake()
    {
        m_baker.EndCaptureReuse();
        if(m_autoRunning&&!m_pendingMaterial.empty())
        {
            // A staged chain cannot resume after component destruction;
            // never leave an orphan import request attached to the old chain.
            m_pendingMaterial.clear();m_hasPendingSettings=false;
        }
        m_autoTiers.clear();m_autoIndex=0;m_autoRunning=false;
    }
    bool BoxImpostorEditorComponent::AppendFarBillboardTier(AZStd::vector<Settings>& tiers)
    {
        // Older automatic chains can acquire LOD 4 without a rebake.
        // Only share a completed six-face connected material.
        if(tiers.size()!=3||!AZStd::all_of(tiers.begin(),tiers.end(),[](const Settings& tier)
            {return tier.m_streamAutomaticMaterial&&tier.m_material.GetId().IsValid();})||
            tiers.back().m_captureLayout!=BoxCaptureLayout::SourceConnectedFaces6)return false;
        Settings far=tiers.back();far.m_tierId=AZ::Uuid::CreateRandom();
        far.m_threshold=AZStd::min(AutoLod::FarBillboardHeight(m_automaticLodPreset),tiers.back().m_threshold*.5f);
        far.m_batchByTerrainCell=m_chain.m_tiers.size()>3&&m_chain.m_tiers[3].m_batchByTerrainCell;
        far.m_farBillboard=true;far.m_castSceneShadows=false;far.m_cachedSunShadow=false;
        far.m_fitProxyStrips=m_chain.m_tiers.size()>3&&m_chain.m_tiers[3].m_fitProxyStrips;far.m_sharedSurfaceEarlyDepth=false;far.m_foliageVolumeLighting=false;
        far.m_showRayWork=false;far.m_showPanelOutlines=false;far.m_boxSpecularStrength=0.f;
        tiers.push_back(AZStd::move(far));return true;
    }
    bool BoxImpostorEditorComponent::StartAutomaticTier()
    {
        if(!m_autoRunning||m_autoIndex>=m_autoTiers.size())return false;
        Settings capture=m_autoTiers[m_autoIndex];
        AZStd::string error;
        if(!m_baker.Start(GetEntityId(),capture,error))
        {
            m_status=error;AbortAutomaticBake();return false;
        }
        m_status=AZStd::string::format("Automatic LOD %zu/%zu: %s",m_autoIndex+1,m_autoTiers.size(),m_baker.Status().c_str());
        ShowBakeProgress();return true;
    }
    AZ::u32 BoxImpostorEditorComponent::Bake()
    {
        if (IsBakePending())
            return AZ::Edit::PropertyRefreshLevels::None;
        if (!m_pendingMaterial.empty())
        {
            // The capture has already been published. Retry importing it, not capturing again.
            m_loadingMaterial.Reset();
            m_loadingSurface.Reset();
            m_loadingAtlas.Reset();
            m_loadingNormalDepth.Reset();
            m_loadingFillAtlas.Reset();
            m_loadingFillDepth.Reset();
            m_loadingPackedDepth.Reset();
            m_loadingSunShadow.Reset();
            m_loadingOwnership.Reset();
            m_materialImportGate={};
            m_imageRetrySeconds=0;
            m_importWaitSeconds=0;
            m_importRetries=0;
            m_importLastTick={};
            m_status="Retrying saved bake";
            return AZ::Edit::PropertyRefreshLevels::EntireTree;
        }
        if (m_chain.m_tiers.empty())
        {
            m_status = "Add an impostor LOD tier before baking";
            return AZ::Edit::PropertyRefreshLevels::EntireTree;
        }

        // Preview selection is independent of which tier owns the capture.
        size_t bakeIndex = m_selectedTier > 0 && m_selectedTier <= m_chain.m_tiers.size() ? m_selectedTier - 1 : 0;
        const auto& selected = m_chain.m_tiers[bakeIndex];
        if (selected.IsFarBillboard() && selected.m_streamAutomaticMaterial)
        {
            const auto owner = AZStd::find_if(m_chain.m_tiers.begin(), m_chain.m_tiers.end(), [&](const Settings& tier)
            {
                return !tier.IsFarBillboard() && selected.m_material.GetId().IsValid() &&
                    tier.m_material.GetId() == selected.m_material.GetId();
            });
            if (owner == m_chain.m_tiers.end())
            {
                m_status = "The far billboard has no capture to rebake. Select a connected LOD and bake it first.";
                return AZ::Edit::PropertyRefreshLevels::EntireTree;
            }
            bakeIndex = static_cast<size_t>(owner - m_chain.m_tiers.begin());
        }
        const auto& templateTier = m_chain.m_tiers[bakeIndex];
        if(m_generateAutomaticLods&&templateTier.m_type==TierType::SixViewBox)
        {
            AbortAutomaticBake();
            const auto plan=AutoLod::MakePlan(m_automaticLodPreset);
            for(const auto& stage:plan)
            {
                Settings generated=templateTier;
                const size_t tierIndex=m_autoTiers.size();
                generated.m_batchByTerrainCell=tierIndex<m_chain.m_tiers.size()&&m_chain.m_tiers[tierIndex].m_batchByTerrainCell;
                generated.m_tierId=AZ::Uuid::CreateRandom();
                generated.m_material.Reset();generated.m_surfaceModel.Reset();generated.m_bakedTextureBytes=0;
                generated.m_captureLayout=static_cast<BoxCaptureLayout>(stage.layout);generated.m_farBillboard=false;
                generated.m_resolution=stage.resolution;generated.m_connectedDetailPercent=stage.detail;
                generated.m_threshold=stage.height;generated.m_fitProxyStrips=true;
                generated.m_castSceneShadows=templateTier.m_castSceneShadows&&stage.shadows;
                generated.m_foliageVolumeLighting=templateTier.m_foliageVolumeLighting&&stage.volumeLighting;
                generated.m_cachedSunShadow=templateTier.m_cachedSunShadow&&stage.shadows;
                generated.m_streamAutomaticMaterial=true;generated.m_method=CaptureMethod::SixView;
                generated.NormalizeBoxCaptureForBake();
                m_autoTiers.push_back(AZStd::move(generated));
            }
            m_autoIndex=0;m_autoRunning=true;m_baker.BeginCaptureReuse();StartAutomaticTier();
            return AZ::Edit::PropertyRefreshLevels::EntireTree;
        }
        m_baker.EndCaptureReuse();
        m_proxy.Reset();
        auto& tier = m_chain.m_tiers[bakeIndex];
        if (tier.IsVoxel())
        {
            if (tier.m_tierId.IsNull())
                tier.m_tierId = AZ::Uuid::CreateRandom();
            m_queuedVoxelTier = tier.m_tierId;
            // Give the modeless dialog a frame to paint before the synchronous mesh export.
            m_voxelStartFrames = 2;
            m_status = "Building voxel mesh";
            ShowBakeProgress();
            return AZ::Edit::PropertyRefreshLevels::EntireTree;
        }
        Settings capture = tier;
        capture.NormalizeBoxCaptureForBake();
        if(capture.m_captureLayout==BoxCaptureLayout::SourceConnectedCorners8&&tier.m_material.GetId().IsValid()&&
            AZStd::any_of(m_chain.m_tiers.begin(),m_chain.m_tiers.end(),[&](const Settings& alias)
                {return &alias!=&tier&&alias.IsFarBillboard()&&alias.m_material.GetId()==tier.m_material.GetId();}))
        {m_status="LOD 3 is shared with the far billboard; choose six faces or fourteen views before rebaking";return AZ::Edit::PropertyRefreshLevels::EntireTree;}

        if(capture.IsSourceConnectedCapture())
        {
            // Earlier shared-surface builds forcibly disabled strips. Enable
            // them once when migrating an existing baked tier; afterwards
            // preserve the artist's live choice.
            const auto layout=tier.m_material.IsReady()?tier.m_material->GetMaterialPropertiesLayout():nullptr;
            const auto ready=layout?layout->FindPropertyIndex(AZ::Name("impostor.sharedSurfaceBoundsReady")):AZ::RPI::MaterialPropertyIndex{};
            if(!ready.IsValid()||!tier.m_material->GetPropertyValues()[ready.GetIndex()].GetValue<bool>())
                capture.m_fitProxyStrips=true;
        }
        if (capture.m_tierId.IsNull())
            capture.m_tierId = AZ::Uuid::CreateRandom();
        capture.m_method = capture.m_type == TierType::SixViewBox ? CaptureMethod::SixView : CaptureMethod::Octahedral;
        if (capture.IsVolume())
        {
            capture.m_grid = 5;
            capture.m_hemisphere = false;
        }
        AZStd::string error;
        if (!m_baker.Start(GetEntityId(), capture, error))
        {
            m_status = error;
        }
        else
        {
            tier.m_tierId = capture.m_tierId;
            if(capture.IsSourceConnectedCapture())tier.m_captureLayout=capture.m_captureLayout;
            if(capture.IsSourceConnectedCapture())tier.m_fitProxyStrips=capture.m_fitProxyStrips;
            m_status = m_baker.Status();
            ShowBakeProgress();
        }
        return AZ::Edit::PropertyRefreshLevels::EntireTree;
    }
    AZ::u32 BoxImpostorEditorComponent::Cancel()
    {
        if (!m_queuedVoxelTier.IsNull())
        {
            m_queuedVoxelTier = AZ::Uuid::CreateNull();
            m_status = "Voxel bake canceled";
        }
        else if (!m_pendingVoxel.empty())
        {
            m_pendingVoxel.clear();
            m_loadingVoxel.Release();
            m_status = "Voxel assignment canceled";
            SetDirty();
        }
        else
        {
            m_baker.Cancel();
            if (!m_pendingMaterial.empty())
            {
                m_pendingMaterial.clear();
                m_loadingMaterial.Reset();
                m_loadingSurface.Reset();
                m_loadingAtlas.Reset();
                m_loadingNormalDepth.Reset();
            m_loadingFillAtlas.Reset();
            m_loadingFillDepth.Reset();
                m_loadingPackedDepth.Reset();
                m_loadingSunShadow.Reset();
                m_loadingOwnership.Reset();
                m_hasPendingSettings = false;
                m_status = "Material assignment canceled";
                SetDirty();
            }
            else
            {
                m_status = m_baker.Status();
            }
        }
        if(m_autoRunning){AbortAutomaticBake();m_status="Automatic LOD bake canceled; previous chain retained";}
        CloseBakeProgress();
        return AZ::Edit::PropertyRefreshLevels::EntireTree;
    }

    void BoxImpostorEditorComponent::ShowBakeProgress()
    {
        if (m_bakeProgress)
        {
            UpdateBakeProgress();
            return;
        }
        QWidget* parent = nullptr;
        AzToolsFramework::EditorRequestBus::BroadcastResult(parent, &AzToolsFramework::EditorRequests::GetMainWindow);
        if (!parent)
            return;

        m_bakeProgress = new QProgressDialog(parent);
        m_bakeProgress->setWindowTitle("Impostor Bake");
        m_bakeProgress->setWindowModality(Qt::NonModal);
        m_bakeProgress->setMinimumDuration(0);
        m_bakeProgress->setAutoClose(false);
        m_bakeProgress->setAutoReset(false);
        m_bakeProgress->setCancelButtonText("Cancel Bake");
        QObject::connect(m_bakeProgress.data(), &QProgressDialog::canceled, m_bakeProgress.data(), [this]()
        {
            Cancel();
            AzToolsFramework::ToolsApplicationEvents::Bus::Broadcast(
                &AzToolsFramework::ToolsApplicationEvents::InvalidatePropertyDisplay, AzToolsFramework::Refresh_Values);
        });
        UpdateBakeProgress();
        if (m_bakeProgress)
            m_bakeProgress->show();
    }

    void BoxImpostorEditorComponent::UpdateBakeProgress()
    {
        if (!m_bakeProgress)
            return;
        const bool capturing = m_baker.Busy();
        // The capture window ends when output has been saved. Asset loading continues
        // through the component status without keeping a modeless progress window open.
        if (!capturing && m_queuedVoxelTier.IsNull())
        {
            CloseBakeProgress();
            return;
        }

        m_bakeProgress->setLabelText(QString::fromUtf8(m_status.c_str()));
        m_bakeProgress->setRange(0, capturing ? 100 : 0);
        if (capturing)
            m_bakeProgress->setValue(m_autoRunning?int((m_autoIndex*100+m_baker.CapturePercent())/m_autoTiers.size()):int(m_baker.CapturePercent()));
    }

    void BoxImpostorEditorComponent::CloseBakeProgress()
    {
        if (auto* dialog = m_bakeProgress.data())
        {
            m_bakeProgress.clear();
            dialog->disconnect();
            dialog->hide();
            dialog->deleteLater();
        }
    }
    AZ::u32 BoxImpostorEditorComponent::ExportMaskMesh()
    {
        return ExportMesh(nullptr);
    }

    AZ::u32 BoxImpostorEditorComponent::ExportMesh(Settings* voxelTier)
    {
        using namespace AZ;
        auto finish = [this](AZStd::string status)
        {
            m_status = AZStd::move(status);
            return Edit::PropertyRefreshLevels::EntireTree;
        };

        Data::Asset<const RPI::ModelAsset> model;
        Render::MeshComponentRequestBus::EventResult(model, GetEntityId(), &Render::MeshComponentRequests::GetModelAsset);
        if (!model.IsReady() || model->GetLodAssets().empty() || !model->GetLodAssets().front().IsReady())
        {
            return finish("Wait for the imported mesh to load before exporting.");
        }
        AZStd::optional<VoxelMesh> voxels;
        if (voxelTier)
        {
            const auto& bounds = model->GetAabb();
            if (!bounds.IsValid() || !bounds.GetMin().IsFinite() || !bounds.GetMax().IsFinite() ||
                !bounds.GetExtents().IsFinite() || bounds.GetExtents().GetMaxElement() < 1e-6f)
                return finish("The source mesh has invalid voxel bounds.");
            voxels.emplace(bounds, AZStd::clamp(voxelTier->m_voxelResolution, 4u, 32u));
        }

        // Atom may release the CPU buffer assets after uploading the render model.
        struct ModelBufferReference
        {
            explicit ModelBufferReference(RPI::ModelAsset& modelAsset) : m_model(modelAsset)
            {
                m_model.AddRefBufferAssets();
            }
            ~ModelBufferReference() { m_model.ReleaseRefBufferAssets(); }

            RPI::ModelAsset& m_model;
        } bufferReference(*const_cast<RPI::ModelAsset*>(model.Get()));

        // Render meshes duplicate positions at UV seams and material boundaries.
        // Weld exact positions so the volume baker can check shared edges.
        std::map<std::array<float, 3>, size_t> vertexIds;
        AZStd::string vertices;
        AZStd::string faces;
        for (const auto& mesh : model->GetLodAssets().front()->GetMeshes())
        {
            const Name positionSemantic("POSITION");
            const auto* positionView = mesh.GetSemanticBufferAssetView(positionSemantic);
            const auto& indexView = mesh.GetIndexBufferAssetView().GetBufferViewDescriptor();
            if (!positionView || positionView->GetBufferViewDescriptor().m_elementSize != 3 * sizeof(float) ||
                indexView.m_elementSize != sizeof(uint32_t))
            {
                return finish("The imported model uses an unsupported position or index format.");
            }

            const auto positions = mesh.GetSemanticBufferTyped<float>(positionSemantic);
            const auto indices = mesh.GetIndexBufferTyped<uint32_t>();
            if (positions.size() != size_t(mesh.GetVertexCount()) * 3 ||
                indices.size() != mesh.GetIndexCount() || indices.size() % 3 != 0)
            {
                return finish("The imported model has missing or incomplete triangle buffers.");
            }

            AZStd::vector<size_t> localIds;
            if (!voxels)
                localIds.reserve(mesh.GetVertexCount());
            for (size_t i = 0; i < positions.size(); i += 3)
            {
                const std::array<float, 3> point{positions[i], positions[i + 1], positions[i + 2]};
                if (!std::isfinite(point[0]) || !std::isfinite(point[1]) || !std::isfinite(point[2]))
                {
                    return finish("The imported model has an invalid vertex position.");
                }
                if (!voxels)
                {
                    const auto [vertex, inserted] = vertexIds.emplace(point, vertexIds.size() + 1);
                    if (inserted)
                        vertices += AZStd::string::format("v %.9g %.9g %.9g\n", point[0], point[1], point[2]);
                    localIds.push_back(vertex->second);
                }
            }

            for (size_t i = 0; i < indices.size(); i += 3)
            {
                if (indices[i] >= mesh.GetVertexCount() || indices[i + 1] >= mesh.GetVertexCount() ||
                    indices[i + 2] >= mesh.GetVertexCount())
                {
                    return finish("The imported model has an out-of-range triangle index.");
                }
                if (voxels)
                {
                    auto point = [&](size_t index)
                    {
                        return Vector3::CreateFromFloat3(positions.data() + size_t(indices[index]) * 3);
                    };
                    voxels->AddTriangle(point(i), point(i + 1), point(i + 2));
                }
                else
                {
                    faces += AZStd::string::format("f %zu %zu %zu\n",
                        localIds[indices[i]], localIds[indices[i + 1]], localIds[indices[i + 2]]);
                }
            }
        }
        if (voxels)
        {
            bool importReadsRootTransform = false;
            if (const auto* registry = SettingsRegistry::Get())
                registry->Get(importReadsRootTransform, "/O3DE/Preferences/SceneAPI/AssImpReadRootTransform");
            voxels->WriteObj(vertices, faces, importReadsRootTransform);
        }

        const char* project = IO::FileIOBase::GetInstance()->GetAlias("@projectroot@");
        if (!project || faces.empty())
        {
            return finish("No triangles or project output folder are available for export.");
        }
        const auto id = voxelTier ? voxelTier->m_tierId : Uuid::CreateRandom();
        const auto filename = voxelTier ?
            AZStd::string::format("voxel_%llu_%s.obj", static_cast<unsigned long long>(static_cast<u64>(GetEntityId())),
                id.ToFixedString(false, false).c_str()) :
            AZStd::string::format("Mask_%s.obj", id.ToFixedString(false, false).c_str());
        IO::Path folder = IO::Path("user") / "ImpostorMasks";
        if (voxelTier)
        {
            const IO::Path relative(voxelTier->m_output.c_str());
            if (relative.IsAbsolute() || voxelTier->m_output.empty() || voxelTier->m_output.find("..") != AZStd::string::npos)
                return finish("Output must be a relative folder under project Assets, without '..'");
            folder = IO::Path("Assets") / relative;
        }
        const IO::Path path = IO::Path(project) / folder / filename;
        IO::Path staged = path;
        staged.ReplaceExtension(".tmp");
        IO::SystemFile output;
        if (!output.Open(staged.c_str(), IO::SystemFile::SF_OPEN_CREATE_NEW |
                IO::SystemFile::SF_OPEN_CREATE_PATH | IO::SystemFile::SF_OPEN_WRITE_ONLY))
        {
            return finish("Could not create the mesh export.");
        }
        if (output.Write(vertices.data(), vertices.size()) != vertices.size() ||
            output.Write(faces.data(), faces.size()) != faces.size())
        {
            output.Close();
            IO::SystemFile::Delete(staged.c_str());
            return finish("Could not write the mesh export.");
        }
        output.Close();
        if (!IO::SystemFile::Rename(staged.c_str(), path.c_str(), voxelTier != nullptr))
        {
            IO::SystemFile::Delete(staged.c_str());
            return finish("Could not publish the mesh export.");
        }
        if (voxelTier)
        {
            voxelTier->m_tierId = id;
            m_pendingVoxelTier = id;
            m_pendingVoxelSource = model.GetId();
            m_pendingVoxel = (folder / filename).StringAsPosix();
            m_pendingVoxel += ".azmodel";
            SetDirty();
            return finish("Voxel mesh written. Waiting for Asset Processor.");
        }
        return finish(AZStd::string::format("Volume Texture mask input: %s", path.c_str()));
    }

    bool BoxImpostorEditorComponent::UpdateVoxelBake()
    {
        if (m_pendingVoxel.empty())
            return false;

        AZ::Data::AssetId id;
        AZ::Data::AssetCatalogRequestBus::BroadcastResult(id, &AZ::Data::AssetCatalogRequests::GetAssetIdByPath,
            m_pendingVoxel.c_str(), azrtti_typeid<AZ::RPI::ModelAsset>(), false);
        if (!id.IsValid())
            return false;
        if (m_loadingVoxel.GetId() != id)
            m_loadingVoxel = AZ::Data::AssetManager::Instance().GetAsset<AZ::RPI::ModelAsset>(
                id, AZ::Data::AssetLoadBehavior::PreLoad);
        if (!m_loadingVoxel.IsReady() && !m_loadingVoxel.IsError())
            return false;

        auto tier = AZStd::find_if(m_chain.m_tiers.begin(), m_chain.m_tiers.end(), [this](const Settings& candidate)
        {
            return candidate.IsVoxel() && candidate.m_tierId == m_pendingVoxelTier;
        });
        if (m_loadingVoxel.IsError())
            m_status = "Baked voxel model failed to load. Inspect Asset Processor.";
        else if (tier == m_chain.m_tiers.end())
            m_status = "Voxel mesh saved. The target tier was removed or changed.";
        else
        {
            tier->m_voxelModel = m_loadingVoxel;
            tier->m_sourceModel = m_pendingVoxelSource;
            m_status = "Baked voxel model ready";
        }
        m_loadingVoxel.Release();
        m_pendingVoxel.clear();
        SetDirty();
        return true;
    }

    void BoxImpostorEditorComponent::OnTick(float deltaTime,AZ::ScriptTimePoint)
    {
        bool changed = false;
        if (!m_queuedVoxelTier.IsNull() && --m_voxelStartFrames == 0)
        {
            auto tier = AZStd::find_if(m_chain.m_tiers.begin(), m_chain.m_tiers.end(), [this](const Settings& candidate)
            {
                return candidate.IsVoxel() && candidate.m_tierId == m_queuedVoxelTier;
            });
            m_queuedVoxelTier = AZ::Uuid::CreateNull();
            if (tier != m_chain.m_tiers.end())
                ExportMesh(&*tier);
            else
                m_status = "Voxel bake canceled. The target tier was removed or changed.";
            changed = true;
        }
        const bool wasBusy=m_baker.Busy();
        m_baker.Tick();
        changed = UpdateVoxelBake() || changed;
        if(wasBusy)
        {
            changed = changed || m_status != m_baker.Status();
            m_status = m_autoRunning?AZStd::string::format("Automatic LOD %zu/%zu: %s",m_autoIndex+1,m_autoTiers.size(),m_baker.Status().c_str()):m_baker.Status();
            if(m_autoRunning&&!m_baker.Busy()&&m_baker.MaterialPath().empty())
                AbortAutomaticBake();
            if(!m_baker.Busy() && !m_baker.MaterialPath().empty())
            {
                m_materialImportGate={};m_materialInputsReady=false;m_imageRetrySeconds=0;
                m_pendingMaterial=m_baker.MaterialPath();
                m_pendingBakeRevision=m_baker.Revision();
                m_importLastTick = {};
                m_importWaitSeconds = 0.f;
                m_importRetries = 0;
                m_loadingMaterial.Reset();
                m_loadingSurface.Reset();
                m_loadingAtlas.Reset();
                m_loadingNormalDepth.Reset();
            m_loadingFillAtlas.Reset();
            m_loadingFillDepth.Reset();
                m_loadingPackedDepth.Reset();
                m_loadingSunShadow.Reset();
                m_loadingOwnership.Reset();
                m_pendingSettings = m_baker.BakedSettings();
                m_pendingSettings.m_material.Reset();
                m_hasPendingSettings = true;
                SetDirty();
            }
        }
        if(!m_pendingMaterial.empty())
        {
            const auto now = AZStd::chrono::steady_clock::now();
            if (m_importLastTick != AZStd::chrono::steady_clock::time_point{})
                m_importWaitSeconds += AZStd::chrono::duration<float>(now - m_importLastTick).count();
            m_importLastTick = now;
            // Queue textures and material independently. Neither readiness gate
            // may prevent requesting the other's dependencies during a rebake.
            const bool volume = m_pendingSettings.IsVolume();
            m_imageRetrySeconds=AZStd::max(0.f,m_imageRetrySeconds-AZStd::max(0.f,deltaTime));
            const bool retryImages=m_imageRetrySeconds<=0;
            if(retryImages)m_imageRetrySeconds=2.f;
            const auto queueImage = [this,retryImages](const char* productName, auto& image)
            {
                AZ::IO::Path path(m_pendingMaterial.c_str());
                path.ReplaceFilename(productName);
                AZ::Data::AssetId imageId;
                AZ::Data::AssetCatalogRequestBus::BroadcastResult(imageId,
                    &AZ::Data::AssetCatalogRequests::GetAssetIdByPath, path.StringAsPosix().c_str(),
                    azrtti_typeid<AZ::RPI::StreamingImageAsset>(), false);
                if (!imageId.IsValid()) return;
                if(!AZ::Data::AssetBus::MultiHandler::BusIsConnectedId(imageId))
                    AZ::Data::AssetBus::MultiHandler::BusConnect(imageId);
                if(image.IsError() && image.GetId()==imageId && retryImages)
                    AZ::Data::AssetManager::Instance().ReloadAsset(imageId,AZ::Data::AssetLoadBehavior::PreLoad);
                if (BakeImportGate::NeedsAssetRequest(image.GetId()==imageId,image.Get()!=nullptr))
                    image = AZ::Data::AssetManager::Instance().GetAsset<AZ::RPI::StreamingImageAsset>(
                        imageId, AZ::Data::AssetLoadBehavior::PreLoad);
                if (!image.IsReady() && !image.IsLoading() && !image.IsError()) image.QueueLoad();
            };
            const auto atlasFiles = AtlasRevision::Names(m_pendingBakeRevision);
            queueImage(volume ? "surface.voltex.streamingimage" : (atlasFiles.color + ".streamingimage").c_str(), m_loadingAtlas);
            if (!volume && !m_pendingSettings.IsSourceConnectedCapture()) queueImage((atlasFiles.depth + ".streamingimage").c_str(), m_loadingNormalDepth);
            if (!volume && m_pendingSettings.m_type==TierType::SixViewBox)
            {
                queueImage((atlasFiles.fillColor+".streamingimage").c_str(),m_loadingFillAtlas);
                queueImage((atlasFiles.fillDepth+".streamingimage").c_str(),m_loadingFillDepth);
                queueImage((atlasFiles.packedDepth+".streamingimage").c_str(),m_loadingPackedDepth);
                queueImage((atlasFiles.sunShadow+".streamingimage").c_str(),m_loadingSunShadow);
                queueImage((atlasFiles.ownership+".streamingimage").c_str(),m_loadingOwnership);
            }
            AZ::Data::AssetId id;
            AZ::Data::AssetCatalogRequestBus::BroadcastResult(id,&AZ::Data::AssetCatalogRequests::GetAssetIdByPath,
                m_pendingMaterial.c_str(),azrtti_typeid<AZ::RPI::MaterialAsset>(),false);
            if(id.IsValid())
            {
                if(!volume && m_observedMaterial!=id)
                {
                    if(m_observedMaterial.IsValid())
                        AZ::Data::AssetBus::MultiHandler::BusDisconnect(m_observedMaterial);
                    m_observedMaterial=id;
                    AZ::Data::AssetBus::MultiHandler::BusConnect(id);
                }
                // Never create the material before its new capture dependencies
                // are catalogued and loaded: Atom can cache fallback bindings.
                m_materialInputsReady=volume || (m_loadingAtlas.IsReady() && (m_pendingSettings.IsSourceConnectedCapture() || m_loadingNormalDepth.IsReady()) &&
                    (!m_pendingSettings.UsesSharedCornerDepth() || m_loadingPackedDepth.IsReady()) &&
                    (!m_pendingSettings.m_cachedSunShadow || m_pendingSettings.UsesBakedLighting() || m_pendingSettings.m_type!=TierType::SixViewBox || m_loadingSunShadow.IsReady()) &&
                    (!m_pendingSettings.IsCornerCapture() || !(m_pendingSettings.m_captureOwnership || m_pendingSettings.m_sourceSurfaceCoverage || m_pendingSettings.IsFootprintCapture() || m_pendingSettings.IsOrderedCornerCapture() || m_pendingSettings.IsClamshellCapture()) || m_loadingOwnership.IsReady()));
                if((volume || m_materialInputsReady) && BakeImportGate::NeedsAssetRequest(m_loadingMaterial.GetId()==id,m_loadingMaterial.Get()!=nullptr))
                    m_loadingMaterial = AZ::Data::AssetManager::Instance().GetAsset<AZ::RPI::MaterialAsset>(
                        id, AZ::Data::AssetLoadBehavior::PreLoad);
                if (m_loadingMaterial.GetId().IsValid() && !m_loadingMaterial.IsReady() && !m_loadingMaterial.IsLoading() && !m_loadingMaterial.IsError())
                    m_loadingMaterial.QueueLoad();
                if (volume && m_loadingMaterial.IsError() && retryImages)
                    AZ::Data::AssetManager::Instance().ReloadAsset(id,AZ::Data::AssetLoadBehavior::PreLoad);
                const bool immutableMaterial=AtlasRevision::IsImmutableProduct(
                    std::string_view(m_pendingMaterial.data(),m_pendingMaterial.size()),m_pendingBakeRevision);
                uint32_t importedRevision=0;
                bool revisionMismatch=false;
                bool imagesReady = m_loadingMaterial.IsReady();
                if(imagesReady && !volume && m_pendingBakeRevision!=0)
                {
                    const auto revision=m_loadingMaterial->GetMaterialPropertiesLayout()->FindPropertyIndex(AZ::Name("impostor.bakeRevision"));
                    const auto& materialValues=m_loadingMaterial->GetPropertyValues();
                    const bool hasRevision=revision.IsValid()&&materialValues[revision.GetIndex()].Is<uint32_t>();
                    if(hasRevision)importedRevision=materialValues[revision.GetIndex()].GetValue<uint32_t>();
                    imagesReady=hasRevision&&AtlasRevision::MatchesImported(m_pendingBakeRevision,importedRevision,immutableMaterial);
                    revisionMismatch=!imagesReady;
                }

                if(!volume)
                {
                    const bool correctRevision=imagesReady;
                    if((!immutableMaterial || !correctRevision || m_materialImportGate.referencesRejected) && m_materialImportGate.RequestRefresh(m_materialInputsReady && !m_loadingMaterial.IsLoading() && (m_loadingMaterial.IsReady() || m_loadingMaterial.IsError()),correctRevision,deltaTime))
                        AZ::Data::AssetManager::Instance().ReloadAsset(id,AZ::Data::AssetLoadBehavior::PreLoad);
                    imagesReady=m_materialImportGate.CanValidate(m_materialInputsReady,correctRevision,immutableMaterial);
                }
                AZStd::string waitingStatus = m_loadingMaterial.IsLoading() ? "Loading processed baked material" :
                    m_loadingMaterial.IsReady() ? "Checking baked material revision and references" : "Requesting processed baked material";
                if(revisionMismatch)
                    waitingStatus=AZStd::string::format("Bake revision mismatch: expected %u, imported %u",m_pendingBakeRevision,importedRevision);
                if(!volume && !m_materialInputsReady)
                {
                    unsigned total=1,ready=unsigned(m_loadingAtlas.IsReady());
                    if(!m_pendingSettings.IsSourceConnectedCapture()){++total;ready+=unsigned(m_loadingNormalDepth.IsReady());}
                    if(m_pendingSettings.UsesSharedCornerDepth()){++total;ready+=unsigned(m_loadingPackedDepth.IsReady());}
                    if(m_pendingSettings.m_type==TierType::SixViewBox && m_pendingSettings.m_cachedSunShadow && !m_pendingSettings.UsesBakedLighting())
                    {++total;ready+=unsigned(m_loadingSunShadow.IsReady());}
                    if(m_pendingSettings.IsCornerCapture() && (m_pendingSettings.m_captureOwnership || m_pendingSettings.m_sourceSurfaceCoverage || m_pendingSettings.IsFootprintCapture() || m_pendingSettings.IsOrderedCornerCapture() || m_pendingSettings.IsClamshellCapture()))
                    {++total;ready+=unsigned(m_loadingOwnership.IsReady());}
                    waitingStatus=AZStd::string::format("Loading saved bake images (%u/%u ready); no rebake needed",ready,total);
                }
                // The catalog lookup above uses the generation-specific material
                // filename. Validate its actual image references below rather than
                // depending on a redundant numeric material property surviving import.
                if (imagesReady)
                {
                    const char* imageProperties[] = {volume ? "impostor.volume" : "impostor.color", volume ? "impostor.volumeNormals" : "impostor.normalDepth",
                        volume ? "impostor.volumeProperties" : "impostor.fillColor", volume ? "impostor.occupancy" : "impostor.fillNormalDepth",
                        volume ? "impostor.brickLookup" : "impostor.packedDepth", "impostor.sunShadow", "impostor.captureOwnership"};
                    const auto& values = m_loadingMaterial->GetPropertyValues();
                    const auto fill=m_loadingMaterial->GetMaterialPropertiesLayout()->FindPropertyIndex(AZ::Name("impostor.sixViewHasFill"));
                    const bool hasFill=fill.IsValid() && values[fill.GetIndex()].Is<bool>() && values[fill.GetIndex()].GetValue<bool>();
                    const auto packed=m_loadingMaterial->GetMaterialPropertiesLayout()->FindPropertyIndex(AZ::Name("impostor.hasPackedDepth"));
                    const auto corners=m_loadingMaterial->GetMaterialPropertiesLayout()->FindPropertyIndex(AZ::Name("impostor.sharedCornerDepth"));
                    const bool hasCorners=corners.IsValid() && values[corners.GetIndex()].Is<bool>() && values[corners.GetIndex()].GetValue<bool>();
                    const bool hasPacked=hasCorners || (packed.IsValid() && values[packed.GetIndex()].Is<bool>() && values[packed.GetIndex()].GetValue<bool>());
                    const auto shadow=m_loadingMaterial->GetMaterialPropertiesLayout()->FindPropertyIndex(AZ::Name("impostor.hasSunShadow"));
                    const bool hasShadow=shadow.IsValid() && values[shadow.GetIndex()].Is<bool>() && values[shadow.GetIndex()].GetValue<bool>();
                    const auto occupancy=m_loadingMaterial->GetMaterialPropertiesLayout()->FindPropertyIndex(AZ::Name("impostor.hasOccupancy"));
                    const bool hasOccupancy=occupancy.IsValid() && values[occupancy.GetIndex()].GetValue<bool>();
                    const auto packedVolume=m_loadingMaterial->GetMaterialPropertiesLayout()->FindPropertyIndex(AZ::Name("impostor.packedVolume"));
                    const bool hasPackedVolume=packedVolume.IsValid() && values[packedVolume.GetIndex()].GetValue<bool>();
                    const auto ownership=m_loadingMaterial->GetMaterialPropertiesLayout()->FindPropertyIndex(AZ::Name("impostor.hasCaptureOwnership"));
                    const bool hasOwnership=ownership.IsValid() && values[ownership.GetIndex()].GetValue<bool>();
                    for(unsigned channel=0;channel<(volume ? 5u : 7u);++channel)
                    {
                        if(!volume && channel==1 && m_pendingSettings.IsSourceConnectedCapture()) continue;
                        if(!volume && (channel==2 || channel==3) && !hasFill) continue;
                        if(!volume && channel==4 && !hasPacked) continue;
                        if(!volume && channel==5 && !hasShadow) continue;
                        if(!volume && channel==6 && !hasOwnership) continue;
                        if(volume && channel==3 && !hasOccupancy) continue;
                        if(volume && channel==4 && !hasPackedVolume) continue;
                        const auto property = m_loadingMaterial->GetMaterialPropertiesLayout()->FindPropertyIndex(AZ::Name(imageProperties[channel]));
                        if (!property.IsValid() || !values[property.GetIndex()].Is<AZ::Data::Asset<AZ::RPI::ImageAsset>>())
                        {
                            imagesReady = false;
                            if(!volume)m_materialImportGate.RejectReferences();
                            waitingStatus = AZStd::string::format("Baked material is missing %s", imageProperties[channel]);
                            break;
                        }
                        const auto& reference = values[property.GetIndex()].GetValue<AZ::Data::Asset<AZ::RPI::ImageAsset>>();
                        auto& image = channel==0 ? m_loadingAtlas : channel==1 ? m_loadingNormalDepth :
                            channel==2 ? m_loadingFillAtlas : channel==3 ? m_loadingFillDepth : channel==4 ? m_loadingPackedDepth : channel==5 ? m_loadingSunShadow : m_loadingOwnership;
                        if (!volume && m_pendingBakeRevision != 0 && !image.GetId().IsValid())
                        {
                            imagesReady=false;
                            waitingStatus=AZStd::string::format("Waiting for saved %s product",imageProperties[channel]);
                            break;
                        }
                        if (!volume && m_pendingBakeRevision != 0 &&
                            (image.GetId().IsValid() && image.GetId() != reference.GetId()))
                        {
                            imagesReady = false;
                            if(!volume)m_materialImportGate.RejectReferences();
                            waitingStatus = AZStd::string::format("Waiting for this bake's %s reference", imageProperties[channel]);
                            break;
                        }
                        if (reference.GetId().IsValid() && BakeImportGate::NeedsAssetRequest(image.GetId()==reference.GetId(),image.Get()!=nullptr))
                            image = AZ::Data::AssetManager::Instance().GetAsset<AZ::RPI::StreamingImageAsset>(
                                reference.GetId(), AZ::Data::AssetLoadBehavior::PreLoad);
                        if (!image.IsReady())
                        {
                            imagesReady = false;
                            waitingStatus = AZStd::string::format("%s: %s", imageProperties[channel],
                                !reference.GetId().IsValid() ? "baked image reference missing" :
                                image.IsError() ? "baked image failed to load" : "loading baked image");
                            if (image.GetId().IsValid() && !image.IsLoading() && !image.IsError())
                                image.QueueLoad();
                            break;
                        }
                    }
                }
                if (imagesReady)
                {
                    const auto property = m_loadingMaterial->GetMaterialPropertiesLayout()->FindPropertyIndex(AZ::Name("impostor.surfaceMesh"));
                    const auto& values = m_loadingMaterial->GetPropertyValues();
                    const bool surface = property.IsValid() && values[property.GetIndex()].Is<bool>() && values[property.GetIndex()].GetValue<bool>();
                    if (surface)
                    {
                        AZ::IO::Path path(m_pendingMaterial.c_str());
                        path.ReplaceFilename((atlasFiles.surface+".azmodel").c_str());
                        AZ::Data::AssetId modelId;
                        AZ::Data::AssetCatalogRequestBus::BroadcastResult(modelId,
                            &AZ::Data::AssetCatalogRequests::GetAssetIdByPath, path.StringAsPosix().c_str(),
                            azrtti_typeid<AZ::RPI::ModelAsset>(), false);
                        if (modelId.IsValid())
                        {
                            if (m_loadingSurface.GetId()!=modelId || !m_loadingSurface.Get())
                                m_loadingSurface = AZ::Data::AssetManager::Instance().GetAsset<AZ::RPI::ModelAsset>(
                                modelId, AZ::Data::AssetLoadBehavior::PreLoad);
                            if (!m_loadingSurface.IsReady() && !m_loadingSurface.IsLoading() && !m_loadingSurface.IsError())
                                m_loadingSurface.QueueLoad();
                        }
                        imagesReady = m_loadingSurface.IsReady();
                        waitingStatus = m_loadingSurface.IsError() ? "Surface proxy failed to load; inspect Asset Processor" :
                            "Waiting for the processed six-view surface proxy";
                    }
                    else m_loadingSurface.Reset();
                }
                if (imagesReady)
                {
                    auto& targetTiers=m_autoRunning?m_autoTiers:m_chain.m_tiers;
                    auto tier = AZStd::find_if(targetTiers.begin(), targetTiers.end(), [this](const Settings& candidate)
                    {
                        return candidate.m_tierId == m_pendingSettings.m_tierId && candidate.m_type == m_pendingSettings.m_type;
                    });
                    if (tier != targetTiers.end())
                    {
                        if (m_hasPendingSettings)
                        {
                            tier->m_center = m_pendingSettings.m_center;
                            tier->m_radius = m_pendingSettings.m_radius;
                            tier->m_sourceModel = m_pendingSettings.m_sourceModel;
                        }
                        // Same material ID can now hold a different bake. Discard
                        // the proxy's previous material instance before assigning it.
                        if(!m_autoRunning)m_proxy.Reset();
                        const auto oldMaterialId=tier->m_material.GetId();
                        tier->m_material = m_loadingMaterial;
                        tier->m_surfaceModel = m_loadingSurface;
                        const auto bytesKey=m_loadingMaterial->GetMaterialPropertiesLayout()->FindPropertyIndex(AZ::Name("impostor.captureTextureBytes"));
                        if(bytesKey.IsValid()&&m_loadingMaterial->GetPropertyValues()[bytesKey.GetIndex()].Is<uint32_t>())tier->m_bakedTextureBytes=m_loadingMaterial->GetPropertyValues()[bytesKey.GetIndex()].GetValue<uint32_t>();
                        if(tier->m_streamAutomaticMaterial)
                        {
                            tier->m_material.SetAutoLoadBehavior(AZ::Data::AssetLoadBehavior::NoLoad);
                            tier->m_material.Release();
                        }
                        if(!m_autoRunning&&oldMaterialId.IsValid())
                            for(auto& alias:m_chain.m_tiers)
                            {
                                if(&alias==&*tier||!alias.IsFarBillboard()||alias.m_material.GetId()!=oldMaterialId)continue;
                                alias.m_material=tier->m_material;alias.m_center=tier->m_center;alias.m_radius=tier->m_radius;
                                alias.m_sourceModel=tier->m_sourceModel;alias.m_bakedTextureBytes=tier->m_bakedTextureBytes;
                                alias.m_captureLayout=tier->m_captureLayout;alias.m_resolution=tier->m_resolution;
                            }
                        if(!volume)CleanupCommittedRevision();
                    }
                    m_loadingMaterial.Reset();
                    m_loadingSurface.Reset();
                    m_loadingAtlas.Reset();
                    m_loadingNormalDepth.Reset();
                    m_loadingFillAtlas.Reset();
                    m_loadingFillDepth.Reset();
                m_loadingPackedDepth.Reset();
                m_loadingSunShadow.Reset();
                m_loadingOwnership.Reset();
                    m_pendingMaterial.clear();
                    m_hasPendingSettings = false;
                    m_status = tier != targetTiers.end() ?
                        (m_pendingSettings.IsVolumetricBillboard() ? "Baked volumetric billboard ready" :
                            m_pendingSettings.IsGaussianVolume() ? "Baked Gaussian volume ready" :
                            (volume ? "Baked voxel volume ready" : "Baked material ready")) :
                        "Bake saved; target tier was removed or changed";
                    if(m_autoRunning)
                    {
                        if(tier==targetTiers.end())AbortAutomaticBake();
                        else if(++m_autoIndex==m_autoTiers.size())
                        {
                            AppendFarBillboardTier(m_autoTiers);
                            m_proxy.Reset();m_chain.m_tiers=AZStd::move(m_autoTiers);
                            UpdateTierVisibility();
                            AzToolsFramework::ToolsApplicationEvents::Bus::Broadcast(
                                &AzToolsFramework::ToolsApplicationEvents::InvalidatePropertyDisplay, AzToolsFramework::Refresh_EntireTree);
                            AbortAutomaticBake();m_status="Automatic LOD chain ready (3 connected + far billboard)";
                        }
                        else StartAutomaticTier();
                    }
                    SetDirty();
                    changed = true;
                }
                else if (m_loadingMaterial.IsError())
                {
                    if (m_status != "Baked material failed to load; inspect Asset Processor" && m_status != "Saved bake pending; Bake / Rebake retries import: Baked material failed to load; inspect Asset Processor")
                    {
                        m_status = "Baked material failed to load; inspect Asset Processor";
                        changed = true;
                    }
                }
                else if (m_status != waitingStatus && m_status != "Saved bake pending; Bake / Rebake retries import: "+waitingStatus)
                {
                    m_status = AZStd::move(waitingStatus);
                    changed = true;
                }
            }
            else if (m_status != "Waiting for baked material in Asset Processor catalog" && m_status != "Saved bake pending; Bake / Rebake retries import: Waiting for baked material in Asset Processor catalog")
            {
                m_status="Waiting for baked material in Asset Processor catalog";
                changed=true;
            }
        }
        if (!m_pendingMaterial.empty() && m_importWaitSeconds >= BakeImportGate::TimeoutSeconds)
        {
            // Do not destroy in-flight asset containers; permit a manual retry of
            // the saved revision and continue polling in case AP is merely slow.
            if (m_importRetries == 0)
            {
                m_importRetries=1;
                changed=true;
            }
            const AZStd::string prefix="Saved bake pending; Bake / Rebake retries import: ";
            if (!m_status.starts_with(prefix))
            {
                m_status=prefix+m_status;
                changed=true;
            }
        }
        if (m_pendingMaterial.empty())
        {
            AZ::Data::AssetBus::MultiHandler::BusDisconnect();
            m_observedMaterial={};m_materialImportGate={};m_materialInputsReady=false;m_imageRetrySeconds=0;
            m_importWaitSeconds = 0.f;
            m_importLastTick = {};
            m_importRetries = 0;
        }
        AZStd::string lodStatus = "Source mesh (baking)";
        if (m_playing)
        {
            lodStatus = "Controlled by Play mode";
        }
        else if (!m_pendingMaterial.empty())
        {
            m_proxy.Reset();
            lodStatus = "Source mesh (waiting for new bake)";
        }
        else if (!m_baker.Busy())
        {
            const size_t previewTier = m_preview ? (m_selectedTier ? m_selectedTier : Proxy::PreviewSource) : 0u;
            lodStatus = m_proxy.Tick(GetEntityId(), m_chain, previewTier);
            if (m_selectedTier && m_selectedTier <= m_chain.m_tiers.size())
            {
                const float scale = m_proxy.GetLodDiagnostic().perspectiveCoverageScale;
                const float threshold = m_chain.m_tiers[m_selectedTier - 1].m_threshold;
                const float distance = threshold > 0.f ? scale / threshold : 0.f;
                if (m_switchDistance != distance)
                {
                    m_switchDistance = distance;
                    changed = true;
                }
            }
            if (const size_t tier = m_proxy.GetVisibleTier(); tier != 0)
                lodStatus = AZStd::string::format("LOD %zu - %s", tier, lodStatus.c_str());
            m_lodDiagnosticSeconds+=AZStd::clamp(deltaTime,0.f,1.f);
            if(m_lodDiagnosticSeconds>=.5f)
            {
                m_lodDiagnosticSeconds=0;
                const auto& d=m_proxy.GetLodDiagnostic();
                const auto text=!d.valid ? AZStd::string("No camera measurement; see Editor LOD") :
                    d.tier==0 ? AZStd::string::format("%s | height %.2f%% | %.1f m | no compatible tier ready",m_preview ? "Forced preview" : "Automatic",d.coverage*100,d.distance) :
                    AZStd::string::format("%s | height %.2f%% | LOD %zu enters <%.2f%%, returns >%.2f%% | %.1f m",m_preview ? "Forced preview" : "Automatic",d.coverage*100,d.tier,d.enter*100,d.exit*100,d.distance);
                if(text!=m_lodDiagnostic) { m_lodDiagnostic=text;changed=true; }
            }
        }
        if (m_lodStatus != lodStatus)
        {
            m_lodStatus = lodStatus;
            changed = true;
        }
        AZStd::string estimate = "Select a volume tier";
        if (m_selectedTier > 0 && m_selectedTier <= m_chain.m_tiers.size())
        {
            const auto& tier = m_chain.m_tiers[m_selectedTier - 1];
            if (tier.m_type==TierType::SixViewBox)
            {
                const double tiles=tier.IsCornerCapture() ? (tier.IsClamshellCapture()?6.0:(tier.m_captureLayout==BoxCaptureLayout::CornersAndFaces14 || tier.IsOrderedCornerCapture() || tier.IsFootprintCapture() || tier.IsUnmaskedClamshellCapture()) ? 14.0 : 8.0) : 6.0;
                const double pixels=tiles*(tier.m_resolution+4)*(tier.m_resolution+4);
                const double shadowBytes=tier.m_cachedSunShadow && !tier.UsesBakedLighting() ? 128.0*128.0*8.0 : 0.0;
                const double repairPixels=0.0; // Simplified baseline does not bake repair layers.
                estimate=AZStd::string::format("~%.2f MiB uncompressed atlas budget%s",((pixels+repairPixels)*(4.0*4.0/3.0+8.0)+(tier.m_packedMidpointDepth && !tier.IsCornerCapture() && !tier.m_sparseSurfaceBake && !tier.m_supplementalPatches ? pixels*8.0 : 0.0)+shadowBytes+(tier.IsCornerCapture() && ((!tier.UsesCaptureCube() && (tier.m_captureOwnership || tier.m_sourceSurfaceCoverage || tier.IsClamshellCapture())) || tier.IsFootprintCapture()) ? pixels*8.0 : 0.0))/(1024*1024),
                    tier.IsOrderedCornerCapture() ? " (8 corners first + 6 gap-fill faces; rebake settings)" : tier.IsClamshellCapture() ? " (front/back + 4 repair views; rebake settings)" : tier.IsCornerCapture() ? ((tier.m_captureLayout==BoxCaptureLayout::CornersAndFaces14 || tier.IsUnmaskedClamshellCapture()) ? " (14 views; rebake settings)" : " (8 corner views; rebake settings)") : (tier.m_packedMidpointDepth && !tier.m_sparseSurfaceBake && !tier.m_supplementalPatches ? " (includes paired outside/inside depths; rebake settings)" : " (primary only; rebake settings)"));
            }
            if(tier.IsConnectedSurfaceCapture())estimate=tier.m_bakedTextureBytes?
                AZStd::string::format("~%.2f MiB (baked tier)",tier.m_bakedTextureBytes/(1024.0*1024.0)):
                AZStd::string("Rebake to measure connected surface and capture textures");
            if(tier.m_type==TierType::SixViewBox && tier.m_material.IsReady())
            {
                const auto property=tier.m_material->GetMaterialPropertiesLayout()->FindPropertyIndex(AZ::Name("impostor.captureTextureBytes"));
                const auto& values=tier.m_material->GetPropertyValues();
                if(property.IsValid() && values[property.GetIndex()].GetValue<uint32_t>()>0)
                    estimate=AZStd::string::format("~%.2f MiB (current bake)",
                        (double(values[property.GetIndex()].GetValue<uint32_t>())+(tier.m_cachedSunShadow && !tier.UsesBakedLighting()?128.0*128.0*8:0))/(1024*1024));
            }
            if (tier.IsVolume())
            {
                const auto resolution = AZStd::clamp(tier.m_voxelResolution, 4u, tier.MaxVoxelResolution());
                uint32_t dimensions[] = {resolution, resolution, resolution};
                if (tier.SupportsVolumeRefinement() && tier.UsesExtraLayers())
                {
                    AZ::Data::Asset<const AZ::RPI::ModelAsset> model;
                    AZ::Render::MeshComponentRequestBus::EventResult(model, GetEntityId(), &AZ::Render::MeshComponentRequests::GetModelAsset);
                    if (model.IsReady())
                    {
                        const auto extents = model->GetAabb().GetExtents();
                        int axis = 0;
                        for (int candidate = 1; candidate < 3; ++candidate)
                            if (extents.GetElement(candidate) > extents.GetElement(axis))
                                axis = candidate;
                        dimensions[axis] *= 2;
                    }
                    else
                        dimensions[0] *= 2;
                }
                const auto mipBytes = [](uint32_t width, uint32_t height, uint32_t depth)
                {
                    size_t bytes = 0;
                    while (true)
                    {
                        bytes += size_t(width) * height * depth * 4;
                        if (width == 1 && height == 1 && depth == 1)
                            return bytes;
                        width = AZStd::max(1u, width / 2);
                        height = AZStd::max(1u, height / 2);
                        depth = AZStd::max(1u, depth / 2);
                    }
                };
                const auto [width, height, depth] = dimensions;
                size_t bytes = mipBytes(width, height, depth) * 3;
                const bool streamed = tier.IsDensityVolume() && tier.m_streamVolumeChunks;
                if (streamed)
                {
                    const uint32_t grid = AZStd::clamp(tier.m_chunkGrid, 3u, 5u);
                    const size_t fineBytes = mipBytes((width + grid - 1) / grid + 2,
                        (height + grid - 1) / grid + 2, (depth + grid - 1) / grid + 2);
                    bytes = 3 * (mipBytes(width / 2, height / 2, depth / 2) + 4 * fineBytes);
                }
                else if (tier.SupportsVolumeRefinement() && tier.m_paletteCompression)
                {
                    const uint32_t packedWidth = (width + 1) / 2;
                    const uint32_t plane = packedWidth * height;
                    bytes = 2 * mipBytes(width, height, depth) + mipBytes(packedWidth, height, depth + (256 + plane - 1) / plane);
                }
                estimate = AZStd::string::format("%.2f MiB (%u x %u x %u%s)", double(bytes) / (1024 * 1024),
                    width, height, depth, streamed ? ", coarse + up to four fine chunks" : "");
                if(tier.IsLightweightGaussian() && tier.m_material.IsReady())
                {
                    const auto* layout=tier.m_material->GetMaterialPropertiesLayout();
                    const auto base=layout->FindPropertyIndex(AZ::Name("impostor.volumeBaseBytes"));
                    const auto fine=layout->FindPropertyIndex(AZ::Name("impostor.volumeFineBytes"));
                    const auto& values=tier.m_material->GetPropertyValues();
                    if(base.IsValid() && fine.IsValid() && values[base.GetIndex()].GetValue<uint32_t>()>0)
                    {
                        const uint32_t baseBytes=values[base.GetIndex()].GetValue<uint32_t>();
                        const uint32_t fineBytes=AZStd::min(values[fine.GetIndex()].GetValue<uint32_t>(),tier.m_detailBudgetMiB*1024u*1024u);
                        const double minimum=double(baseBytes)/(1024*1024);
                        const double maximum=minimum+(tier.m_streamVolumeChunks?double(fineBytes)/(1024*1024):0.0);
                        estimate=maximum>minimum?AZStd::string::format("%.2f - %.2f MiB",minimum,maximum):AZStd::string::format("%.2f MiB",minimum);
                    }
                }
            }
        }
        AZStd::string lighting="Not baked";
        if(m_selectedTier>0&&m_selectedTier<=m_chain.m_tiers.size())
        {
            const auto& tier=m_chain.m_tiers[m_selectedTier-1];
            const auto mode=tier.GetBakedLightingMode();
            if(!tier.IsSourceConnectedCapture())lighting="Standard lighting";
            else if(mode==BakedLightingMode::Static)
                lighting=tier.UsesBakedLighting()?"Static baked lighting (fixed sun)":"STATIC - REBAKE to follow the sun";
            else if(mode!=BakedLightingMode::Unknown)
            {
                if(tier.UsesBakedLighting())lighting="DYNAMIC - REBAKE for static lighting";
                else if(mode==BakedLightingMode::DynamicFoliage)
                {
                    lighting=tier.m_dynamicFoliageLighting?"Dynamic foliage (live sun and sky)":"Dynamic (foliage controls off)";
                    if(tier.m_dynamicFoliageLighting&&tier.m_foliageVolumeLighting)
                    {
                        const auto layout=tier.m_material->GetMaterialPropertiesLayout();
                        const auto volume=layout->FindPropertyIndex(AZ::Name("impostor.foliageVolumeLighting"));
                        const auto& values=tier.m_material->GetPropertyValues();
                        lighting=volume.IsValid()&&values[volume.GetIndex()].Is<bool>()&&values[volume.GetIndex()].GetValue<bool>()?
                            "Dynamic foliage + volume visibility":"DYNAMIC - REBAKE for volume visibility";
                    }
                }
                else if(mode==BakedLightingMode::LegacyFoliage&&tier.m_dynamicFoliageLighting)
                    lighting="DYNAMIC - REBAKE for foliage material data";
                else lighting="Dynamic (live sun and sky)";
            }
        }
        if(lighting!=m_lightingBakeStatus){m_lightingBakeStatus=AZStd::move(lighting);changed=true;}
        if (m_textureVramEstimate != estimate)
        {
            m_textureVramEstimate = AZStd::move(estimate);
            changed = true;
        }
        const auto capturePercent = m_autoRunning?uint32_t((m_autoIndex*100+(m_baker.Busy()?m_baker.CapturePercent():99))/m_autoTiers.size()):m_baker.Busy() ? m_baker.CapturePercent() :
            (!m_pendingMaterial.empty() || !m_pendingVoxel.empty() ||
                m_status == "Baked material ready" || m_status == "Baked voxel model ready" ||
                m_status == "Baked voxel volume ready" || m_status == "Baked Gaussian volume ready" ||
                m_status == "Baked volumetric billboard ready" || m_status == "Automatic LOD chain ready (3 connected + far billboard)" ? 100u : 0u);
        if (m_capturePercent != capturePercent)
        {
            m_capturePercent = capturePercent;
            changed = true;
        }
        UpdateBakeProgress();
        if(changed) AzToolsFramework::ToolsApplicationEvents::Bus::Broadcast(
            &AzToolsFramework::ToolsApplicationEvents::InvalidatePropertyDisplay,AzToolsFramework::Refresh_AttributesAndValues);
    }
}
