#include "ImpostorBaker.h"
#include "AutoLodPlan.h"
#include "ImpostorMath.h"
#include "SixViewShell.h"
#include "AtlasRevision.h"
#include "SurfaceProxy.h"
#include "CornerViews.h"
#include "CaptureOwnership.h"
#include "FusedSurfaceAtlas.h"
#include "ConnectedSurfaceAtlas.h"
#include "SourceConnectedAtlas.h"
#include "FoliageSurfaceAtlas.h"
#include "FoliageVolumeLighting.h"
#include "ConnectedColorPacking.h"
#include "PositionCaptureDiagnostic.h"
#include "SourceSurfaceBake.h"
#include "StripBounds.h"
#include "CachedSunShadow.h"
#include "VolumeOptimization.h"
#include <AzCore/Component/NonUniformScaleBus.h>
#include <AzCore/Component/TransformBus.h>
#include <AtomLyIntegration/CommonFeatures/CoreLights/DirectionalLightBus.h>
#include <Atom/Feature/ImageBasedLights/ImageBasedLightFeatureProcessorInterface.h>
#include <Atom/Feature/CoreLights/PhotometricValue.h>
#include <Atom/Feature/Utils/FrameCaptureBus.h>
#include <Atom/RPI.Public/RPISystemInterface.h>
#include <Atom/RPI.Public/Pass/PassSystemInterface.h>
#include <Atom/RPI.Reflect/Asset/AssetUtils.h>
#include <Atom/RPI.Reflect/Pass/PassAsset.h>
#include <Atom/RPI.Reflect/Pass/RasterPassData.h>
#include <AtomLyIntegration/CommonFeatures/Mesh/MeshComponentBus.h>
#include <AtomLyIntegration/CommonFeatures/Mesh/MeshHandleStateBus.h>
#include <AtomLyIntegration/CommonFeatures/Material/MaterialComponentBus.h>
#include <AzCore/Math/MatrixUtils.h>
#include <AzCore/Utils/Utils.h>
#include <AzCore/IO/SystemFile.h>
#include <AzCore/IO/Path/Path.h>
#include <AzCore/Settings/SettingsRegistryMergeUtils.h>
#include <AzCore/std/sort.h>
#include <AzCore/std/parallel/lock.h>
#include <AzCore/std/smart_ptr/make_shared.h>
#include <Atom/RPI.Public/Culling.h>
#include <Atom/RPI.Reflect/Model/ModelLodAsset.h>
#include <Atom/RPI.Public/Image/StreamingImage.h>
#include <Atom/RPI.Public/Image/ImageSystemInterface.h>
#include <QImage>
#include <QString>

namespace BoxImpostor
{
    using namespace AZ;
    static constexpr uint32_t GaussianDepthBands = 12;
    static constexpr uint32_t LightweightOrbitViews = 64;
    static constexpr uint32_t LightweightBranchViews = 16;
    static void WriteDepthPreview(const AZStd::string& path, const uint8_t* depth, const uint8_t* color,
        uint32_t width,uint32_t height)
    {
        QImage image(int(width),int(height),QImage::Format_ARGB32);
        for(uint32_t y=0;y<height;++y) for(uint32_t x=0;x<width;++x)
        {
            const size_t pixel=size_t(y)*width+x;
            float distance;std::memcpy(&distance,depth+16*pixel+12,4);
            const int value=int(AZStd::clamp(distance,0.f,1.f)*255.f+.5f);
            image.setPixel(int(x),int(y),qRgba(value,value,value,color[4*pixel+3]));
        }
        image.save(QString::fromUtf8(path.c_str()),"PNG");
    }
    static bool WriteText(const AZStd::string& path,const AZStd::string& text)
    {
        IO::SystemFile file;
        if(!file.Open(path.c_str(),IO::SystemFile::SF_OPEN_CREATE|IO::SystemFile::SF_OPEN_WRITE_ONLY)) return false;
        return file.Write(text.data(),text.size())==text.size();
    }
    Baker::~Baker() { Cancel(); }
    void Baker::StopScene()
    {
        if(m_connectedCancel)m_connectedCancel->store(true,std::memory_order_relaxed);
        if(m_connectedFuture.valid()){m_connectedFuture.wait();m_connectedFuture={};}
        m_connectedSurface.reset();m_connectedCancel.reset();m_connectedProgress.reset();
        m_sunCapture=false;
        m_fill.reset();
        decltype(m_sunShadow){}.swap(m_sunShadow);
        m_captureMaterials.clear();
        m_packedDepth.clear();m_packedHits=0;m_packedOverflow=0;
        m_firstDepthImage.reset();
        m_peelColor.clear();m_peelDepth.clear();m_peelCapture=false;
        decltype(m_wideColor){}.swap(m_wideColor);
        decltype(m_wideDepth){}.swap(m_wideDepth);
        for(auto& patchPixels:m_patchColor) AZStd::vector<uint8_t>{}.swap(patchPixels);
        for(auto& patchPixels:m_patchDepth) AZStd::vector<uint8_t>{}.swap(patchPixels);
        m_volumeShape = {};
        m_mailbox.reset();
        decltype(m_color){}.swap(m_color);
        decltype(m_normalDepth){}.swap(m_normalDepth);
        decltype(m_surfaceProperties){}.swap(m_surfaceProperties);
        if(m_meshProcessor && m_mesh.IsValid()) m_meshProcessor->ReleaseMesh(m_mesh);
        if (m_meshProcessor && m_branchMesh.IsValid()) m_meshProcessor->ReleaseMesh(m_branchMesh);
        m_meshProcessor=nullptr;
        if (m_pipeline && m_pipeline->GetScene())
        {
            m_scene->RemoveRenderPipeline(m_pipeline->GetId());
        }
        if (m_registered)
        {
            m_scene->Deactivate();
            RPI::RPISystemInterface::Get()->UnregisterScene(m_scene);
            m_registered = false;
        }
        m_pipeline.reset(); m_view.reset(); m_scene.reset(); m_busy=false; m_pending=false;
        if (!m_captureName.empty())
        {
            auto* passes = RPI::PassSystemInterface::Get();
            // Pipeline removal queues the root pass for removal. Release the
            // queued passes before unregistering their templates.
            passes->ProcessQueuedChanges();
            for (const char* suffix : {"_Root", "_Raster"})
            {
                const Name templateName(m_captureName + suffix);
                if (!passes->HasPassesForTemplateName(templateName))
                {
                    passes->RemovePassTemplate(templateName);
                }
            }
            m_captureName.clear();
        }
    }
    void Baker::Cancel()
    {
        const bool wasBusy=m_busy; StopScene();
        if(wasBusy) m_status="Cancelled; previous baked assets retained";
    }
    bool Baker::Start(EntityId source,Settings settings,AZStd::string& error)
    {
        Cancel(); m_materialPath.clear();
        settings.NormalizeBoxCaptureForBake();
        if(settings.UsesSharedCornerDepth())
        {settings.m_packedMidpointDepth=false;settings.m_captureOwnership=false;settings.m_sourceSurfaceCoverage=false;settings.m_compactCaptureAtlas=false;settings.m_depthSmoothing=0;}
        if(settings.IsSourceConnectedCapture()){settings.m_depthSmoothing=0;settings.m_sharedCornerDepth=false;}
        if(settings.UsesCaptureCube())
        {
            settings.m_sourceSurfaceCoverage=false;
            settings.m_captureOwnership=false;
            settings.m_compactCaptureAtlas=false;
        }
        if(settings.IsOrderedCornerCapture())
        {
            settings.m_sourceSurfaceCoverage=true;
            settings.m_captureOwnership=true;
            settings.m_compactCaptureAtlas=false;
        }
        if (settings.IsVolumetricBillboard())
        {
            settings.m_resolution = AZStd::clamp(settings.m_resolution, 64u, settings.MaxTileResolution());
            settings.m_voxelResolution = AZStd::clamp(settings.m_voxelResolution, 4u, settings.MaxVoxelResolution());
            settings.m_captureSlabs = AZStd::min(settings.m_captureSlabs, settings.MaxVoxelResolution());
        }
        auto fail=[&](const char* message)
        {
            error = message;
            m_status = message;
            AZ_Warning("BoxImpostor", false, "%s", message);
            StopScene();
            return false;
        };
        if (settings.m_type != TierType::SixViewBox)
            return fail("This component can only bake Eight-corner Box Impostor tiers");
        const bool invalidGrid = settings.m_method == CaptureMethod::Octahedral &&
            (settings.m_grid < 2 || settings.m_grid > 16 || settings.m_grid * settings.m_resolution > 4096);
        if(invalidGrid || settings.m_resolution<64 || settings.m_resolution>512 ||
            !std::isfinite(settings.m_padding) || settings.m_padding<0 || settings.m_padding>1 ||
            !std::isfinite(settings.m_alphaCutoff) || settings.m_alphaCutoff<=0 || settings.m_alphaCutoff>1)
            return fail("Invalid bake settings: check the tile size, grid, padding, and alpha threshold");
        if (settings.IsDensityVolume() && settings.m_streamVolumeChunks &&
            AZStd::clamp(settings.m_voxelResolution, 4u, settings.MaxVoxelResolution()) % 2 != 0)
            return fail("Fine volume chunks require an even voxel resolution");
        IO::Path relative(settings.m_output.c_str());
        if(relative.IsAbsolute() || settings.m_output.find("..")!=AZStd::string::npos || settings.m_output.empty())
            return fail("Output must be a relative folder under project Assets, without '..'");
        const auto project = Utils::GetProjectPath();
        if (project.empty()) return fail("Project path unavailable");
        if (settings.IsVolume())
        {
            bool volumeTextureEnabled = false;
            if (auto* registry = SettingsRegistry::Get())
            {
                SettingsRegistryMergeUtils::VisitActiveGems(*registry, [&](const auto& gemName, const auto&)
                {
                    volumeTextureEnabled = volumeTextureEnabled || gemName == "VolumeTexture";
                });
            }
            if (!volumeTextureEnabled)
                return fail("Enable the VolumeTexture gem to import baked voxel volumes");
        }
        bool canCapture=false; Render::FrameCaptureRequestBus::BroadcastResult(canCapture,&Render::FrameCaptureRequests::CanCapture);
        if(!canCapture) return fail("GPU frame capture is unavailable; run the Editor with a graphics renderer");
        Data::Asset<const RPI::ModelAsset> sourceAsset;
        Render::MeshComponentRequestBus::EventResult(sourceAsset,source,&Render::MeshComponentRequests::GetModelAsset);
        if(!sourceAsset.IsReady() || !sourceAsset->GetAabb().IsValid()) return fail("Source static mesh must finish loading before Bake");
        Render::MaterialAssignmentMap overrides;
        Render::MaterialComponentRequestBus::EventResult(overrides,source,&Render::MaterialComponentRequests::GetMaterialMapCopy);
        auto capture=RPI::AssetUtils::LoadAssetByProductPath<RPI::MaterialAsset>("materials/boximpostor/impostorcapture.azmaterial");
        auto pass=RPI::AssetUtils::LoadAssetByProductPath<RPI::PassAsset>("passes/impostorcapture.pass");
        if(!capture.IsReady() || !pass.IsReady()) return fail("Capture assets are not ready; inspect Asset Processor shader/material errors");
        Transform lightWorld=Transform::CreateIdentity(),sourceWorld=Transform::CreateIdentity();
        Vector3 sourceScale=Vector3::CreateOne();
        if (settings.m_cachedSunShadow || settings.UsesBakedLighting())
        {
            const auto* sourceScene = RPI::Scene::GetSceneForEntityId(source);
            const auto usableSun = [&](EntityId id)
            {
                return id.IsValid() && Render::DirectionalLightRequestBus::HasHandlers(id) &&
                    sourceScene && RPI::Scene::GetSceneForEntityId(id) == sourceScene;
            };
            if (!usableSun(settings.m_shadowSun))
            {
                EntityId onlySun;
                bool ambiguous = false;
                Render::DirectionalLightRequestBus::EnumerateHandlers([&](auto*)
                {
                    const auto* id = Render::DirectionalLightRequestBus::GetCurrentBusId();
                    if (id && sourceScene && RPI::Scene::GetSceneForEntityId(*id) == sourceScene)
                    {
                        ambiguous = onlySun.IsValid();
                        onlySun = *id;
                    }
                    return !ambiguous;
                });
                if (onlySun.IsValid() && !ambiguous)
                    settings.m_shadowSun = onlySun;
                else if (settings.UsesBakedLighting())
                    return fail("Baked color lighting needs a directional light. Choose Shadow sun entity or turn off Bake source lighting.");
                else
                {
                    settings.m_cachedSunShadow = false;
                    AZ_Warning("BoxImpostor", false,
                        "Continuing bake without cached self-shadow: choose Shadow sun entity to include it.");
                }
            }
        }
        if (settings.m_cachedSunShadow || settings.UsesBakedLighting())
        {
            TransformBus::EventResult(lightWorld,settings.m_shadowSun,&TransformBus::Events::GetWorldTM);
            TransformBus::EventResult(sourceWorld,source,&TransformBus::Events::GetWorldTM);
            NonUniformScaleRequestBus::EventResult(sourceScale,source,&NonUniformScaleRequests::GetScale);
            const auto& scale=sourceScale;
            if(!scale.IsFinite() || scale.GetAbs().GetMinElement()<1e-6f || std::abs(sourceWorld.GetUniformScale())<1e-6f)
                return fail("Cached self-shadow requires a nonzero source transform scale");
            m_cachedSunDirection=(sourceWorld.GetInverse().TransformVector(-lightWorld.GetBasisY())/scale).GetNormalizedSafe();
            if(!m_cachedSunDirection.IsFinite() || m_cachedSunDirection.GetLengthSq()<.5f)
                return fail("Shadow sun entity has an invalid direction");
        }
        if(settings.UsesBakedLighting())
        {
            Color sunColor=Color::CreateOne();
            float intensity=0;
            Render::PhotometricUnit unit=Render::PhotometricUnit::Lux;
            Render::DirectionalLightRequestBus::EventResult(sunColor,settings.m_shadowSun,&Render::DirectionalLightRequests::GetColor);
            Render::DirectionalLightRequestBus::EventResult(intensity,settings.m_shadowSun,&Render::DirectionalLightRequests::GetIntensity);
            Render::DirectionalLightRequestBus::EventResult(unit,settings.m_shadowSun,&Render::DirectionalLightRequests::GetIntensityMode);
            const float lux=Render::PhotometricValue::ConvertIntensityBetweenUnits(unit,Render::PhotometricUnit::Lux,intensity);
            m_bakedSunRgb=sunColor.GetAsVector3()*(lux/Constants::Pi);
            if(!m_bakedSunRgb.IsFinite() || lux<0)return fail("Invalid selected sun intensity");
        }
        if(settings.IsUnmaskedClamshellCapture())
        {
            settings.m_captureOwnership=false;settings.m_sourceSurfaceCoverage=false;settings.m_compactCaptureAtlas=false;
            settings.m_fitProxyStrips=false;settings.m_depthSmoothing=0;
        }
        m_settings=settings;
        if(m_settings.m_captureLayout==BoxCaptureLayout::ConnectedCornerFaces || m_settings.m_captureLayout==BoxCaptureLayout::FusedSurfaceAtlas || m_settings.IsConnectedSurfaceCapture())m_settings.m_depthSmoothing=0;
        m_revision = settings.IsVolume() ? 0u : AtlasRevision::FromHash(static_cast<uint32_t>(AZ::Uuid::CreateRandom().GetHash()));
        m_settings.m_sourceModel = sourceAsset.GetId();
        m_settings.m_center=sourceAsset->GetAabb().GetCenter();
        m_settings.m_radius=sourceAsset->GetAabb().GetExtents().GetLength()*0.5f*(1+settings.m_padding);
        m_captureDepthExtents=(sourceAsset->GetAabb().GetExtents()*.5005f).GetMax(Vector3(m_settings.m_radius*.0001f))/AZStd::max(m_settings.m_radius,1e-5f);
        if(m_settings.m_radius<1e-5f) return fail("Source bounds are degenerate");
        if (settings.IsDensityVolume())
        {
            const float resolution = float(AZStd::clamp(settings.m_voxelResolution, 4u, settings.MaxVoxelResolution()));
            m_sliceHalfExtents = (sourceAsset->GetAabb().GetExtents() * 0.5f).GetMax(Vector3(m_settings.m_radius * 0.001f)) /
                (1.f - 2.f / resolution);
        }
        Render::CustomMaterialMap materials;
        AZStd::vector<Render::CustomMaterialId> foliageSlots;
        auto fallback = RPI::Material::Create(capture);
        if (!fallback) return fail("Could not create the capture material");
        fallback->SetPropertyValue(fallback->FindPropertyIndex(Name("capture.cutoff")), settings.m_alphaCutoff);
        fallback->Compile();
        materials[Render::DefaultCustomMaterialId] = {fallback, {}};
        m_captureMaterials.push_back(fallback);

        constexpr Render::MaterialAssignmentLodIndex captureLod = 0;
        const Render::MeshFeatureProcessorInterface::MeshHandle* sourceHandle = nullptr;
        Render::MeshHandleStateRequestBus::EventResult(sourceHandle, source, &Render::MeshHandleStateRequests::GetMeshHandle);
        if (!sourceHandle || !sourceHandle->IsValid()) return fail("Source mesh renderer is not ready");

        const auto lods = sourceAsset->GetLodAssets();
        if (lods.empty() || !lods.front().IsReady()) return fail("Source model LOD 0 is not ready");
        if (settings.IsVoxelVolume() && !PrepareVolumeShape(*sourceAsset.Get()))
            return fail("Could not read source triangles for the voxel distance field");

        for (const auto& lodMesh : lods.front()->GetMeshes())
        {
            const auto id = lodMesh.GetMaterialSlotId();
            const Render::CustomMaterialId captureSlot{captureLod, id};
            if (materials.contains(captureSlot)) continue;

            for (const auto& [key, assignment] : overrides)
            {
                const bool matchesSlot = key.m_materialSlotStableId == id ||
                    key.m_materialSlotStableId == RPI::ModelMaterialSlot::InvalidStableId;
                const bool matchesLod = key.m_lodIndex == captureLod || key.m_lodIndex == Render::MaterialAssignmentId::NonLodIndex;
                if (matchesSlot && matchesLod && !assignment.m_materialInstance &&
                    (assignment.m_materialAsset.GetId().IsValid() || !assignment.m_propertyOverrides.empty()))
                {
                    return fail("Wait for the assigned material to finish loading before baking");
                }
            }

            // Resolve the same LOD, slot, and default overrides as the visible mesh.
            const auto assignment = (*sourceHandle)->GetCustomMaterialWithFallback(captureSlot);
            auto original = assignment.m_material;
            if (!original)
            {
                const auto& defaultAsset = sourceAsset->FindMaterialSlot(id).m_defaultMaterialAsset;
                if (!defaultAsset.GetId().IsValid()) continue;
                if (!defaultAsset.IsReady()) return fail("A source material is not ready");
                original = RPI::Material::FindOrCreate(defaultAsset);
            }
            if (!original) return fail("Could not load a source material");
            const auto color = original->FindPropertyIndex(Name("baseColor.color"));
            if (!color.IsValid() || !original->GetPropertyValue(color).Is<Color>())
                return fail("Only StandardPBR-compatible baseColor materials are supported by this capture path");

            auto baked = RPI::Material::Create(capture);
            if (!baked) return fail("Could not create a capture material for the source mesh");
            Color tint = original->GetPropertyValue<Color>(color);
            const auto factor = original->FindPropertyIndex(Name("baseColor.factor"));
            const auto blend = original->FindPropertyIndex(Name("baseColor.textureBlendMode"));
            const bool lerpColor = settings.IsVolume() && blend.IsValid() &&
                original->GetPropertyValue(blend).Is<uint32_t>() &&
                original->GetAsset()->GetMaterialPropertiesLayout()->GetPropertyDescriptor(blend)->GetEnumName(
                    original->GetPropertyValue<uint32_t>(blend)) == Name("Lerp");
            if (factor.IsValid() && original->GetPropertyValue(factor).Is<float>())
            {
                const float scale = original->GetPropertyValue<float>(factor);
                if (lerpColor)
                    baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.colorFactor")), scale);
                else
                    tint = Color(tint.GetR() * scale, tint.GetG() * scale, tint.GetB() * scale, tint.GetA());
            }
            baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.colorLerp")), lerpColor);
            baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.color")), tint);

            const auto map = original->FindPropertyIndex(Name("baseColor.textureMap"));
            const auto use = original->FindPropertyIndex(Name("baseColor.useTexture"));
            if (map.IsValid() && use.IsValid() && original->GetPropertyValue<bool>(use))
            {
                const auto& image = original->GetPropertyValue(map);
                if (image.Is<Data::Instance<RPI::Image>>() && image.GetValue<Data::Instance<RPI::Image>>())
                {
                    baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.colorMap")), image);
                    baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.useMap")), true);
                }
            }
            const auto colorUv = original->FindPropertyIndex(Name("baseColor.textureMapUv"));
            if (settings.IsVolume() || settings.UsesDynamicFoliageLighting())
            {
                auto copyFactor = [&](const char* sourceName, const char* captureName)
                {
                    const auto index = original->FindPropertyIndex(Name(sourceName));
                    if (index.IsValid() && original->GetPropertyValue(index).Is<float>())
                        baked->SetPropertyValue(baked->FindPropertyIndex(Name(captureName)), original->GetPropertyValue(index));
                };
                auto copyMap = [&](const char* group, const char* captureName, const char* captureToggle)
                {
                    const AZStd::string prefix(group);
                    const auto sourceMap = original->FindPropertyIndex(Name(prefix + ".textureMap"));
                    const auto enabled = original->FindPropertyIndex(Name(prefix + ".useTexture"));
                    const auto uv = original->FindPropertyIndex(Name(prefix + ".textureMapUv"));
                    if (!sourceMap.IsValid() || !enabled.IsValid() || !uv.IsValid() || !colorUv.IsValid() ||
                        !original->GetPropertyValue<bool>(enabled) ||
                        original->GetPropertyValue<uint32_t>(uv) != original->GetPropertyValue<uint32_t>(colorUv))
                        return;
                    const auto& image = original->GetPropertyValue(sourceMap);
                    if (image.Is<Data::Instance<RPI::Image>>() && image.GetValue<Data::Instance<RPI::Image>>())
                    {
                        baked->SetPropertyValue(baked->FindPropertyIndex(Name(captureName)), image);
                        baked->SetPropertyValue(baked->FindPropertyIndex(Name(captureToggle)), true);
                    }
                };
                copyFactor("metallic.factor", "capture.metallic");
                copyFactor("roughness.factor", "capture.roughness");
                copyFactor("roughness.lowerBound", "capture.roughnessLower");
                copyFactor("roughness.upperBound", "capture.roughnessUpper");
                copyMap("metallic", "capture.metallicMap", "capture.useMetallicMap");
                copyMap("roughness", "capture.roughnessMap", "capture.useRoughnessMap");
            }
            const auto occlusionUv = original->FindPropertyIndex(Name("occlusion.diffuseTextureMapUv"));
            const auto occlusionMap = original->FindPropertyIndex(Name("occlusion.diffuseTextureMap"));
            const auto useOcclusion = original->FindPropertyIndex(Name("occlusion.diffuseUseTexture"));
            if ((!settings.IsVolume() || settings.IsGaussianVolume()) &&
                colorUv.IsValid() && occlusionUv.IsValid() && occlusionMap.IsValid() && useOcclusion.IsValid() &&
                original->GetPropertyValue<uint32_t>(colorUv) == original->GetPropertyValue<uint32_t>(occlusionUv) &&
                original->GetPropertyValue<bool>(useOcclusion))
            {
                const auto& image = original->GetPropertyValue(occlusionMap);
                if (image.Is<Data::Instance<RPI::Image>>() && image.GetValue<Data::Instance<RPI::Image>>())
                {
                    baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.occlusionMap")), image);
                    const auto factorIndex = original->FindPropertyIndex(Name("occlusion.diffuseFactor"));
                    const float strength = factorIndex.IsValid() ? original->GetPropertyValue<float>(factorIndex) : 1.f;
                    baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.occlusionStrength")), strength);
                }
            }

            if(settings.UsesDynamicFoliageLighting())
            {
                const auto uv=original->FindPropertyIndex(Name("occlusion.specularTextureMapUv"));
                const auto specularMap=original->FindPropertyIndex(Name("occlusion.specularTextureMap"));
                const auto enabled=original->FindPropertyIndex(Name("occlusion.specularUseTexture"));
                if(uv.IsValid()&&specularMap.IsValid()&&enabled.IsValid()&&colorUv.IsValid()&&
                    original->GetPropertyValue<uint32_t>(uv)==original->GetPropertyValue<uint32_t>(colorUv)&&
                    original->GetPropertyValue<bool>(enabled))
                {
                    const auto& image=original->GetPropertyValue(specularMap);
                    if(image.Is<Data::Instance<RPI::Image>>()&&image.GetValue<Data::Instance<RPI::Image>>())
                    {
                        const auto specularFactor=original->FindPropertyIndex(Name("occlusion.specularFactor"));
                        baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.specularOcclusionMap")),image);
                        baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.specularOcclusionStrength")),
                            specularFactor.IsValid()?original->GetPropertyValue<float>(specularFactor):1.f);
                    }
                }
            }
            RPI::MaterialModelUvOverrideMap uvMapping;
            const auto& materialAsset = original->GetAsset();
            const auto* layout = materialAsset->GetMaterialPropertiesLayout();
            const auto findUvStream = [&](RPI::MaterialPropertyIndex property) -> Name
            {
                if (!property.IsValid() || !original->GetPropertyValue(property).Is<uint32_t>())
                    return {};
                const auto uvName = layout->GetPropertyDescriptor(property)->GetEnumName(original->GetPropertyValue<uint32_t>(property));
                for (const auto& uv : materialAsset->GetMaterialTypeAsset()->GetUvNameMap())
                {
                    if (uv.m_uvName != uvName) continue;
                    const auto assignedUv = assignment.m_uvMapping.find(uv.m_shaderInput);
                    if (assignedUv != assignment.m_uvMapping.end())
                        return assignedUv->second;
                    for (const auto& stream : lodMesh.GetStreamBufferInfoList())
                    {
                        if (stream.m_semantic == uv.m_shaderInput)
                            return stream.m_customName.IsEmpty()
                                ? Name(stream.m_semantic.ToString()) : stream.m_customName;
                    }
                    break;
                }
                return {};
            };
            const Name colorStream = findUvStream(colorUv);
            if (!colorStream.IsEmpty())
                uvMapping.emplace(RHI::ShaderSemantic(Name("UV"), 0), colorStream);

            if ((settings.IsLightweightGaussian() || settings.UsesBakedLighting() || settings.UsesDynamicFoliageLighting()) && !colorStream.IsEmpty() &&
                findUvStream(original->FindPropertyIndex(Name("normal.textureMapUv"))) == colorStream)
            {
                const auto leafNormalMap = original->FindPropertyIndex(Name("normal.textureMap"));
                const auto enabled = original->FindPropertyIndex(Name("normal.useTexture"));
                if (leafNormalMap.IsValid() && enabled.IsValid() && original->GetPropertyValue<bool>(enabled))
                {
                    const auto& image = original->GetPropertyValue(leafNormalMap);
                    if (image.Is<Data::Instance<RPI::Image>>() && image.GetValue<Data::Instance<RPI::Image>>())
                    {
                        baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.leafNormalMap")), image);
                        baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.useLeafNormal")), true);
                        const char* sourceNames[] = {"normal.factor", "normal.flipX", "normal.flipY"};
                        const char* captureNames[] = {"capture.leafNormalStrength", "capture.flipLeafX", "capture.flipLeafY"};
                        for (size_t property = 0; property < 3; ++property)
                        {
                            const auto index = original->FindPropertyIndex(Name(sourceNames[property]));
                            if (index.IsValid())
                                baked->SetPropertyValue(baked->FindPropertyIndex(Name(captureNames[property])), original->GetPropertyValue(index));
                        }
                    }
                }
            }
            const auto opacitySource = original->FindPropertyIndex(Name("opacity.alphaSource"));
            const auto opacityMode = original->FindPropertyIndex(Name("opacity.mode"));
            if (opacityMode.IsValid() && original->GetPropertyValue(opacityMode).Is<uint32_t>() &&
                layout->GetPropertyDescriptor(opacityMode)->GetEnumName(original->GetPropertyValue<uint32_t>(opacityMode)) != Name("Opaque"))
                foliageSlots.push_back(captureSlot);
            const auto opacityMap = original->FindPropertyIndex(Name("opacity.textureMap"));
            if (opacitySource.IsValid() && opacityMode.IsValid() && opacityMap.IsValid() &&
                original->GetPropertyValue(opacitySource).Is<uint32_t>() &&
                original->GetPropertyValue(opacityMode).Is<uint32_t>() &&
                layout->GetPropertyDescriptor(opacitySource)->GetEnumName(original->GetPropertyValue<uint32_t>(opacitySource)) == Name("Split") &&
                layout->GetPropertyDescriptor(opacityMode)->GetEnumName(original->GetPropertyValue<uint32_t>(opacityMode)) != Name("Opaque"))
            {
                const auto& image = original->GetPropertyValue(opacityMap);
                if (image.Is<Data::Instance<RPI::Image>>() && image.GetValue<Data::Instance<RPI::Image>>())
                {
                    const Name opacityStream = findUvStream(original->FindPropertyIndex(Name("opacity.textureMapUv")));
                    if (opacityStream.IsEmpty())
                        return fail("Could not resolve the source material's opacity map UV stream");
                    if (opacityStream != colorStream)
                    {
                        uvMapping.emplace(RHI::ShaderSemantic(Name("UV"), 1), opacityStream);
                        baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.useOpacityUv1")), true);
                    }
                    const auto opacityFactor = original->FindPropertyIndex(Name("opacity.factor"));
                    if (opacityFactor.IsValid() && original->GetPropertyValue(opacityFactor).Is<float>())
                        baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.opacityFactor")), original->GetPropertyValue(opacityFactor));
                    baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.opacityMap")), image);
                    baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.useOpacityMap")), true);
                }
            }
            baked->SetPropertyValue(baked->FindPropertyIndex(Name("capture.cutoff")), settings.m_alphaCutoff);
            baked->Compile();
            materials.emplace(captureSlot, Render::CustomMaterialInfo{baked, AZStd::move(uvMapping)});
            m_captureMaterials.push_back(baked);
        }
        m_surfaceCutout = !foliageSlots.empty();
        if(m_surfaceCutout && settings.UsesDynamicFoliageLighting())
        {
            for(const auto& [slot,info]:materials)
            {
                info.m_material->SetPropertyValue(info.m_material->FindPropertyIndex(Name("capture.dynamicFoliage")),true);
                info.m_material->SetPropertyValue(info.m_material->FindPropertyIndex(Name("capture.bakeLeaf")),
                    AZStd::find(foliageSlots.begin(),foliageSlots.end(),slot)!=foliageSlots.end());
                info.m_material->Compile();
            }
        }
        if(settings.UsesBakedLighting())
        {
            const auto* scene=RPI::Scene::GetSceneForEntityId(source);
            const auto* ibl=scene?scene->GetFeatureProcessor<Render::ImageBasedLightFeatureProcessorInterface>():nullptr;
            if(!scene)return fail("Source render scene is unavailable for baking lighting");
            const auto orientation=ibl?ibl->GetOrientation():Quaternion::CreateIdentity();
            const auto rotation=sourceWorld.GetRotation();
            const float uniformScale=sourceWorld.GetUniformScale();
            const auto configure=[&](const Data::Instance<RPI::Material>& material,bool leaf)
            {
                auto set=[&](const char* name,const auto& value){material->SetPropertyValue(material->FindPropertyIndex(Name(name)),value);};
                set("capture.bakeLighting",true);set("capture.bakeLeaf",leaf);
                set("capture.bakeHasIbl",bool(ibl&&ibl->GetDiffuseImage()));
                if(ibl&&ibl->GetDiffuseImage())set("capture.bakeIblMap",ibl->GetDiffuseImage());
                set("capture.bakeIblExposure",ibl?ibl->GetExposure():0.f);
                set("capture.bakeIblOrientation",Vector4(orientation.GetX(),orientation.GetY(),orientation.GetZ(),orientation.GetW()));
                set("capture.bakeWorldX",rotation.TransformVector(Vector3::CreateAxisX()/(sourceScale.GetX()*uniformScale)));
                set("capture.bakeWorldY",rotation.TransformVector(Vector3::CreateAxisY()/(sourceScale.GetY()*uniformScale)));
                set("capture.bakeWorldZ",rotation.TransformVector(Vector3::CreateAxisZ()/(sourceScale.GetZ()*uniformScale)));
                set("capture.bakeSunWorld",(-lightWorld.GetBasisY()).GetNormalizedSafe());
                material->Compile();
            };
            for(const auto& [slot,info]:materials)
                configure(info.m_material,AZStd::find(foliageSlots.begin(),foliageSlots.end(),slot)!=foliageSlots.end());
        }
        if(m_surfaceCutout&&settings.IsSourceConnectedCapture()){m_settings.m_sourceSurfaceCoverage=false;m_settings.m_captureOwnership=false;}
        if(settings.UsesSharedCornerDepth() && m_surfaceCutout)return fail("Shared corner rays currently support opaque models only; disable Use shared corner depths for foliage");
        if((settings.m_captureLayout==BoxCaptureLayout::ConnectedCornerFaces || settings.m_captureLayout==BoxCaptureLayout::FusedSurfaceAtlas || (settings.IsConnectedSurfaceCapture()&&!settings.IsSourceConnectedCapture())) && m_surfaceCutout)
            return fail("Shared surface needs opaque, closed meshes. For alpha-cutout trees choose Eight corners or Eight corners + six faces, with source coverage and shared corner depths off.");
        if(settings.IsCornerCapture() && settings.m_sourceSurfaceCoverage && m_surfaceCutout && !settings.IsSourceConnectedCapture())
        return fail("Source mesh surface coverage requires opaque materials. Disable it for cutout foliage.");

        if(settings.m_method==CaptureMethod::SixView && !settings.IsVolume() && settings.m_packedMidpointDepth && !settings.IsCornerCapture() && !settings.m_sparseSurfaceBake && !settings.m_supplementalPatches && m_surfaceCutout)
            return fail("Packed ray depths currently require opaque materials; alpha-cutout cards need opacity-aware ray tests.");
        const AZStd::string unique=AZStd::string::format("BoxImpostor_%s",Uuid::CreateRandom().ToFixedString(false,false).c_str());
        m_captureName = unique;
        auto raster=pass->GetPassTemplate()->Clone(); raster->m_name=Name(unique+"_Raster");
        for(auto& attachment:raster->m_imageAttachments) attachment.m_imageDescriptor.m_size=RHI::Size(settings.m_resolution,settings.m_resolution,1);
        auto data=AZStd::make_shared<RPI::RasterPassData>(); data->m_drawListTag=Name("impostorCapture");
        data->m_pipelineViewTag=Name("MainCamera"); data->m_bindViewSrg=true;
        data->m_overrideViewport=RHI::Viewport(0,float(settings.m_resolution),0,float(settings.m_resolution));
        data->m_overrideScissor=RHI::Scissor(0,0,settings.m_resolution,settings.m_resolution); raster->m_passData=data;
        auto root=AZStd::make_shared<RPI::PassTemplate>(); root->m_name=Name(unique+"_Root"); root->m_passClass=Name("ParentPass");
        RPI::PassRequest request; request.m_passName=Name("Capture"); request.m_templateName=raster->m_name; root->AddPassRequest(request);
        auto* passes=RPI::PassSystemInterface::Get(); passes->AddPassTemplate(raster->m_name,raster); passes->AddPassTemplate(root->m_name,root);
        RPI::SceneDescriptor scene;
        scene.m_nameId = Name(unique);
        scene.m_featureProcessorNames = {
            "AZ::Render::TransformServiceFeatureProcessor",
            "AZ::Render::MeshFeatureProcessor"
        };
        m_scene = RPI::Scene::CreateScene(scene);
        if (!m_scene || !m_scene->GetFeatureProcessor<Render::TransformServiceFeatureProcessorInterface>())
            return fail("Transform service unavailable in the capture scene");
        m_meshProcessor = m_scene->GetFeatureProcessor<Render::MeshFeatureProcessorInterface>();
        if (!m_meshProcessor) return fail("Mesh feature processor unavailable in the capture scene");
        RPI::RenderPipelineDescriptor pipeline; pipeline.m_name=unique; pipeline.m_rootPassTemplate=root->m_name.GetCStr();
        m_pipeline=RPI::RenderPipeline::CreateRenderPipeline(pipeline); if(!m_pipeline) return fail("Failed to create isolated capture pipeline");
        m_scene->AddRenderPipeline(m_pipeline); m_view=RPI::View::CreateView(Name(unique),RPI::View::UsageCamera); m_pipeline->SetDefaultView(m_view);
        m_scene->Activate();
        RPI::RPISystemInterface::Get()->RegisterScene(m_scene);
        m_registered = true;
        Data::Asset<RPI::ModelAsset> model(sourceAsset.GetId(),azrtti_typeid<RPI::ModelAsset>());
        model=Data::Asset<RPI::ModelAsset>(const_cast<RPI::ModelAsset*>(sourceAsset.Get()),Data::AssetLoadBehavior::PreLoad);
        Render::MeshHandleDescriptor mesh(model,materials); mesh.m_isRayTracingEnabled=false;
        m_mesh=m_meshProcessor->AcquireMesh(mesh);
        if (!m_mesh.IsValid()) return fail("Could not acquire the imported model");
        m_meshProcessor->SetTransform(m_mesh,Transform::CreateIdentity());
        RPI::Cullable::LodConfiguration lod;
        lod.m_lodType = RPI::Cullable::LodType::SpecificLod;
        lod.m_lodOverride = captureLod;
        m_meshProcessor->SetMeshLodConfiguration(m_mesh, lod);
        if (settings.IsLightweightGaussian() && settings.m_captureHiddenBranches && !foliageSlots.empty())
        {
            auto hidden = RPI::Material::Create(capture);
            if (!hidden)
                return fail("Could not create branch capture mask material");
            hidden->SetPropertyValue(hidden->FindPropertyIndex(Name("capture.color")), Color(1.f, 1.f, 1.f, 0.f));
            hidden->SetPropertyValue(hidden->FindPropertyIndex(Name("capture.cutoff")), settings.m_alphaCutoff);
            hidden->Compile();
            for (const auto& slot : foliageSlots)
                materials[slot].m_material = hidden;
            Render::MeshHandleDescriptor branchMesh(model, materials);
            branchMesh.m_isRayTracingEnabled = false;
            m_branchMesh = m_meshProcessor->AcquireMesh(branchMesh);
            if (!m_branchMesh.IsValid())
                return fail("Could not acquire mesh for branch capture");
            m_meshProcessor->SetTransform(m_branchMesh, Transform::CreateIdentity());
            m_meshProcessor->SetMeshLodConfiguration(m_branchMesh, lod);
            m_meshProcessor->SetVisible(m_branchMesh, false);
        }
        m_columns=settings.m_method==CaptureMethod::Octahedral?settings.m_grid:3; m_rows=settings.m_method==CaptureMethod::Octahedral?settings.m_grid:2;
        if(settings.IsCornerCapture())
        {
            m_columns=CornerViews::Columns(static_cast<unsigned>(settings.m_captureLayout));m_rows=CornerViews::Rows(static_cast<unsigned>(settings.m_captureLayout));
        }
        if (settings.IsLightweightGaussian())
        {
            m_columns = 8;
            m_rows = (LightweightOrbitViews + (m_branchMesh.IsValid() ? LightweightBranchViews : 0)) / m_columns;
        }
        else if (settings.IsGaussianVolume())
            m_rows *= GaussianDepthBands;
        if (settings.IsVolumetricBillboard())
        {
            m_columns = Math::CapturedSlabCount(settings.CaptureSlabsPerAxis(), settings.m_midpointCapture);
            m_rows = 6;
        }
        const size_t pixels=size_t(m_columns)*m_rows*(settings.m_resolution+4)*(settings.m_resolution+4);
        m_color.assign(pixels*4,0); m_normalDepth.assign(pixels*16,0);
        // Six-view bakes use only the six orthographic cameras. Supplemental
        // capture experiments remain disabled; do not schedule offset views.
        m_wideViews = 0;
        m_peelCapture=false; // Simplified six-view baseline: no extra raster peel/repair pass.
        m_sunCapture=settings.m_type==TierType::SixViewBox && (settings.m_cachedSunShadow||settings.UsesBakedLighting());
        m_totalFrames = m_columns*m_rows+m_wideViews+(m_peelCapture ? 6u : 0u);
        if(settings.IsCornerCapture()) m_totalFrames=CornerViews::CaptureCount(static_cast<unsigned>(settings.m_captureLayout));
        for(auto& patchPixels:m_patchColor) patchPixels.clear();
        for(auto& patchPixels:m_patchDepth) patchPixels.clear();
        if(settings.m_method==CaptureMethod::SixView && !settings.IsCornerCapture() && settings.m_supplementalPatches)
            m_totalFrames+=SupplementalPatches::Count;
        if(m_sunCapture) ++m_totalFrames;
        if(m_peelCapture) { m_peelColor.assign(pixels*4,0);m_peelDepth.assign(pixels*16,0); }
        if (m_wideViews)
            m_fill = std::make_unique<Shell::PerspectiveFill>(settings.m_resolution,m_color.data(),m_normalDepth.data(),settings.m_alphaCutoff);
        if (settings.IsVolume() || settings.UsesBakedLighting() || (m_surfaceCutout&&settings.UsesDynamicFoliageLighting()))
            m_surfaceProperties.assign(pixels * 4, 0);
        const auto outputName = AZStd::string::format("BoxImpostor_%llu_%s", static_cast<unsigned long long>(static_cast<u64>(source)),
            settings.m_tierId.ToFixedString(false, false).c_str());
        m_directory = (IO::Path(project.c_str()) / "user" / unique.c_str()).Native();
        IO::Path productName(AtlasRevision::Names(m_revision).material.c_str());
        productName.ReplaceExtension(".azmaterial");
        m_materialPath = (IO::Path("Assets") / relative / outputName.c_str() / productName).StringAsPosix();
        m_publishDirectory = (IO::Path(project.c_str()) / "Assets" / relative / outputName.c_str()).Native();
        m_previewDirectory.clear();
        if (settings.m_method==CaptureMethod::SixView && !settings.IsVolume())
        {
            m_previewDirectory=(IO::Path(project.c_str())/"user"/"ImpostorCapturePreviews"/outputName.c_str()).Native();
            if (!IO::SystemFile::CreateDir(m_previewDirectory.c_str())) m_previewDirectory.clear();
            if(!m_previewDirectory.empty())
            {
                for(unsigned view=0;view<14;++view)
                    IO::SystemFile::Delete((m_previewDirectory+AZStd::string::format("/CornerLayout_%02u.png",view)).c_str());
                for(unsigned view=0;view<14;++view)
                {
                    constexpr const char* faceLabels[]={"Right","Left","Front","Back","Top","Bottom"};
                    const auto label=view<8 ? AZStd::string::format("Corner_%02u",view) : AZStd::string::format("Face_%s",faceLabels[view-8]);
                    for(const char* extension:{".png",".json"})
                        IO::SystemFile::Delete((m_previewDirectory+"/"+label+extension).c_str());
                    for(const char* extension:{".json",".rgba32f","_Position.png","_Error.png"})
                        IO::SystemFile::Delete((m_previewDirectory+AZStd::string::format("/PositionCheck_%02u",view)+extension).c_str());
                }
                if(settings.IsCornerCapture())
                    for(unsigned view=0;view<6;++view)
                        IO::SystemFile::Delete((m_previewDirectory+AZStd::string::format("/Orthographic_%02u.png",view)).c_str());
            }
            if (!m_previewDirectory.empty() && !m_wideViews)
                for (unsigned view=0;view<24;++view)
                    IO::SystemFile::Delete((m_previewDirectory+AZStd::string::format("/Offset_%02u.png",view)).c_str());
        }
        m_frame=0; m_channel=0; m_wait=12; m_timeout=0; m_busy=true; m_mailbox=AZStd::make_shared<Mailbox>();
        if(TryReuseCapture())
        {
            m_frame=m_totalFrames;
            if(!StartConnectedSurface())return fail("Could not build shared surface from reused captures");
            return true;
        }
        SetView(); m_status="Capturing isolated mesh"; return true;
    }
    Vector3 Baker::FrameDirection(uint32_t frame) const
    {
        if(m_settings.IsCornerCapture())
        {
            const unsigned layout=static_cast<unsigned>(m_settings.m_captureLayout);
            const auto direction=CornerViews::Direction(CornerViews::CaptureSlot(frame,layout),layout);
            return Vector3(direction[0],direction[1],direction[2]);
        }
        if(m_settings.m_method==CaptureMethod::SixView && m_settings.m_supplementalPatches && frame>=6)
        {
            const auto direction=SupplementalPatches::Direction(frame-6);
            return Vector3(direction[0],direction[1],direction[2]);
        }
        if (m_settings.IsLightweightGaussian())
        {
            if (frame >= LightweightOrbitViews)
                frame = (frame - LightweightOrbitViews) * (LightweightOrbitViews / LightweightBranchViews);
            // Fibonacci sphere gives each exterior capture a distinct, nearly uniform direction.
            const float z = 1.f - 2.f * (frame + 0.5f) / LightweightOrbitViews;
            const float azimuth = float(frame) * 2.39996323f;
            const float radial = std::sqrt(AZStd::max(0.f, 1.f - z * z));
            return Vector3(radial * std::cos(azimuth), radial * std::sin(azimuth), z);
        }
        if (m_settings.IsVolumetricBillboard())
        {
            const auto axis = Math::SixDirection(frame / m_columns);
            return Vector3(axis.x, axis.y, axis.z);
        }
        const auto viewRows = m_settings.IsGaussianVolume() ? m_rows / GaussianDepthBands : m_rows;
        const auto n = m_settings.m_method == CaptureMethod::Octahedral ?
            Math::Decode(float(frame % m_columns) / (m_columns - 1), float(frame / m_columns % viewRows) / (viewRows - 1),
                m_settings.m_hemisphere) : Math::SixDirection(frame);
        return Vector3(n.x, n.y, n.z);
    }

    static Vector3 CaptureRight(Vector3 outward)
    {
        const Vector3 up = std::abs(outward.GetZ()) > 0.99f ? Vector3::CreateAxisY() : Vector3::CreateAxisZ();
        return (-outward).Cross(up).GetNormalized();
    }

    void Baker::SetView()
    {
        const bool region=m_settings.IsOctantCapture() && m_frame<8 && !(m_sunCapture && m_frame+1==m_totalFrames);
        const Vector3 signs=region?FrameDirection(m_frame):Vector3::CreateOne();
        for(auto& material:m_captureMaterials)
        {
            material->SetPropertyValue(material->FindPropertyIndex(Name("capture.regionEnabled")),region);
            material->SetPropertyValue(material->FindPropertyIndex(Name("capture.regionCenter")),m_settings.m_center);
            material->SetPropertyValue(material->FindPropertyIndex(Name("capture.regionSigns")),signs);
            material->Compile();
        }
        if(m_sunCapture && m_frame+1==m_totalFrames)
        {
            m_meshProcessor->SetVisible(m_mesh,true);
            if(m_branchMesh.IsValid()) m_meshProcessor->SetVisible(m_branchMesh,false);
            for(auto& material:m_captureMaterials)
            {
                material->SetPropertyValue(material->FindPropertyIndex(Name("capture.peelEnabled")),false);material->Compile();
            }
            const Vector3 outward=m_cachedSunDirection,right=CaptureRight(outward),up=right.Cross(-outward).GetNormalized();
            Matrix3x4 camera=Matrix3x4::CreateIdentity();camera.SetBasisX(right);camera.SetBasisY(-outward);camera.SetBasisZ(up);
            const float radius=m_settings.m_radius;
            camera.SetTranslation(m_settings.m_center+outward*(2*radius));m_view->SetCameraTransform(camera);
            Matrix4x4 projection;MakeOrthographicMatrixRH(projection,-radius,radius,-radius,radius,radius,3*radius,true);
            m_view->SetViewToClipMatrix(projection);return;
        }
        if (m_branchMesh.IsValid() && m_frame == LightweightOrbitViews)
        {
            m_meshProcessor->SetVisible(m_mesh, false);
            m_meshProcessor->SetVisible(m_branchMesh, true);
        }
        const bool wide = m_wideViews && m_frame >= m_columns*m_rows;
        Vector3 outward = FrameDirection(m_frame);
        if (wide)
        {
            const unsigned index=m_frame-m_columns*m_rows;
            const auto direction=Shell::NearAxisDirection(index);
            outward=Vector3(direction[0],direction[1],direction[2]);
        }
        const Vector3 forward = -outward;
        const Vector3 right = CaptureRight(outward);
        const Vector3 up = right.Cross(forward).GetNormalized();
        Matrix3x4 camera=Matrix3x4::CreateIdentity(); camera.SetBasisX(right); camera.SetBasisY(forward); camera.SetBasisZ(up);
        const float radius=m_settings.m_radius;
        camera.SetTranslation(m_settings.m_center+outward*(radius*(wide ? Shell::NearAxisDistance : (m_settings.UsesCaptureCube() && CornerViews::CaptureSlot(m_frame,static_cast<unsigned>(m_settings.m_captureLayout))<8) ? CornerViews::CubeCameraDistance : 2.f))); m_view->SetCameraTransform(camera);
        Matrix4x4 projection;
        if (wide)
            MakePerspectiveFovMatrixRH(projection,DegToRad(Shell::NearAxisFovDegrees),1.f,radius*6.f,radius*10.f,true);
        else if (m_settings.IsVolumetricBillboard())
        {
            const float horizontal = m_sliceHalfExtents.Dot(right.GetAbs());
            const float vertical = m_sliceHalfExtents.Dot(up.GetAbs());
            const float extent = m_sliceHalfExtents.Dot(outward.GetAbs());
            const float thickness = 2.f * extent / m_settings.CaptureSlabsPerAxis();
            const float nearDepth = 2.f * radius - extent + (m_frame % m_columns) * thickness;
            MakeOrthographicMatrixRH(projection, -horizontal, horizontal, -vertical, vertical,
                nearDepth, nearDepth + thickness, true);
        }
        else if (m_settings.IsGaussianVolume())
        {
            const uint32_t bands = m_settings.IsLightweightGaussian() ? 1u : GaussianDepthBands;
            const uint32_t framesPerBand = m_columns * m_rows / bands;
            const float horizontal = m_sliceHalfExtents.Dot(right.GetAbs());
            const float vertical = m_sliceHalfExtents.Dot(up.GetAbs());
            const float extent = m_sliceHalfExtents.Dot(outward.GetAbs());
            const bool midpoint = m_settings.IsLightweightGaussian() && m_settings.m_lightweightMidpoint;
            const float thickness = (midpoint ? extent : 2.f * extent) / bands;
            const float nearDepth = 2.f * radius - extent + (m_frame / framesPerBand) * thickness;
            MakeOrthographicMatrixRH(projection, -horizontal, horizontal, -vertical, vertical, nearDepth, nearDepth + thickness, true);
        }
        else if (m_settings.m_method==CaptureMethod::SixView)
        {
            const float extent=m_settings.IsCornerCapture() || (m_settings.m_supplementalPatches && m_frame>=6) ? radius : radius*m_captureDepthExtents.Dot(outward.GetAbs());
            const float cameraDistance=radius*((m_settings.UsesCaptureCube() && CornerViews::CaptureSlot(m_frame,static_cast<unsigned>(m_settings.m_captureLayout))<8)?CornerViews::CubeCameraDistance:2.f);
            MakeOrthographicMatrixRH(projection,-radius,radius,-radius,radius,cameraDistance-extent,cameraDistance+extent,true);
        }
        else
            MakeOrthographicMatrixRH(projection,-radius,radius,-radius,radius,radius,3*radius,true);
        m_view->SetViewToClipMatrix(projection);
        if (wide)
        {
            const Matrix4x4 localToWorld=Matrix4x4::CreateTranslation(m_settings.m_center)*Matrix4x4::CreateScale(Vector3(radius));
            const Matrix4x4 localToClip=m_view->GetWorldToClipMatrix()*localToWorld;
            const Matrix4x4 clipToLocal=localToClip.GetInverseFull();
            for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
            {
                m_wideLocalToClip[4*row+column]=localToClip.GetElement(row,column);
                m_wideClipToLocal[4*row+column]=clipToLocal.GetElement(row,column);
            }
            const auto position=(camera.GetTranslation()-m_settings.m_center)/radius;
            m_wideCamera={position.GetX(),position.GetY(),position.GetZ()};
        }
    }
    void Baker::RequestReadback()
    {
        auto mailbox=m_mailbox;
        Render::FrameCaptureOutcome outcome;
        Render::FrameCaptureRequestBus::BroadcastResult(outcome,&Render::FrameCaptureRequests::CapturePassAttachmentWithCallback,
            [mailbox](const RPI::AttachmentReadback::ReadbackResult& result)
            { AZStd::lock_guard<AZStd::mutex> lock(mailbox->m_mutex); mailbox->m_result=result; mailbox->m_ready=true; },
            AZStd::vector<AZStd::string>{m_pipeline->GetId().GetCStr(),"Capture"},
            AZStd::string(m_channel == 0 ? "Color" : (m_channel == 1 ? "NormalDepth" : (m_channel==3 ? "SurfacePosition" : "SurfaceProperties"))),
            RPI::PassAttachmentReadbackOption::Output);
        if(!outcome.IsSuccess()) { m_status=outcome.GetError().m_errorMessage; m_materialPath.clear(); StopScene(); return; }
        m_pending=true; m_timeout=0;
    }
    bool Baker::SavePositionCheck(const RPI::AttachmentReadback::ReadbackResult& result)
    {
        // Compare raw GPU outputs before Save changes smoothing, depth or ownership.
        const unsigned size=m_settings.m_resolution,pitch=size+4,width=m_columns*pitch;
        PositionCaptureDiagnostic::Statistics stats;
        QImage positions(int(size),int(size),QImage::Format_ARGB32);
        QImage errors(int(size),int(size),QImage::Format_ARGB32);
        const Shell::Point center={m_settings.m_center.GetX(),m_settings.m_center.GetY(),m_settings.m_center.GetZ()};
        const unsigned layout=static_cast<unsigned>(m_settings.m_captureLayout),slot=CornerViews::CaptureSlot(m_frame,layout);
        for(unsigned y=0;y<size;++y)for(unsigned x=0;x<size;++x)
        {
            float source[4],depth[4];
            memcpy(source,result.m_dataBuffer->data()+(size_t(y)*size+x)*16,16);
            const size_t at=size_t((slot/m_columns)*pitch+y+2)*width+(slot%m_columns)*pitch+x+2;
            memcpy(depth,m_normalDepth.data()+at*16,16);
            if(source[3]<.5f)
            {positions.setPixel(x,y,qRgba(0,0,0,0));errors.setPixel(x,y,qRgba(0,0,0,0));continue;}
            const auto reconstructed=PositionCaptureDiagnostic::Reconstruct(slot,layout,x,y,size,depth[3]);
            const double error=PositionCaptureDiagnostic::ErrorTexels(reconstructed,{source[0],source[1],source[2]},center,m_settings.m_radius,size);
            stats.Add(error);
            int encoded[3];for(unsigned a=0;a<3;++a)
            {
                const float v=(source[a]-center[a])/m_settings.m_radius;
                encoded[a]=std::isfinite(v)?int(AZStd::clamp(v*.5f+.5f,0.f,1.f)*255.f+.5f):0;
            }
            positions.setPixel(x,y,qRgba(encoded[0],encoded[1],encoded[2],255));
            const int red=std::isfinite(error)?int(std::clamp(error/.05,0.,1.)*255):255;
            errors.setPixel(x,y,qRgba(red,255-red,0,255));
        }
        const auto base=m_previewDirectory+AZStd::string::format("/PositionCheck_%02u",slot);
        IO::SystemFile raw;
        if(!raw.Open((base+".rgba32f").c_str(),IO::SystemFile::SF_OPEN_CREATE|IO::SystemFile::SF_OPEN_WRITE_ONLY) ||
            raw.Write(result.m_dataBuffer->data(),result.m_dataBuffer->size())!=result.m_dataBuffer->size())return false;
        raw.Close();
        if(!positions.save(QString::fromUtf8((base+"_Position.png").c_str()),"PNG") ||
            !errors.save(QString::fromUtf8((base+"_Error.png").c_str()),"PNG"))return false;
        return WriteText(base+".json",AZStd::string::format(
            R"({"view":%u,"layout":%u,"width":%u,"height":%u,"format":"little-endian float32 RGBA, row-major top-down; RGB=object-local XYZ, A=valid","center":[%.9g,%.9g,%.9g],"radius":%.9g,"samples":%llu,"nonFinite":%llu,"over005Texels":%llu,"rmsErrorTexels":%.9g,"maxErrorTexels":%.9g,"heatmap":"green=zero error; red=0.05 texels or greater; transparent=no source surface","stage":"raw GPU capture before depth smoothing and ownership"})",
            slot,layout,size,size,center[0],center[1],center[2],m_settings.m_radius,
            static_cast<unsigned long long>(stats.samples),static_cast<unsigned long long>(stats.invalid),
            static_cast<unsigned long long>(stats.overTolerance),stats.Rms(),stats.maximum));
    }
    bool Baker::StoreTile(const RPI::AttachmentReadback::ReadbackResult& result)
    {
        const uint32_t size=m_settings.m_resolution,bpp=(m_channel==1 || m_channel==3)?16:4,pitch=size+4,width=m_columns*pitch;
        const auto expected=m_channel == 0 ? RHI::Format::R8G8B8A8_UNORM_SRGB :
            ((m_channel == 1 || m_channel==3) ? RHI::Format::R32G32B32A32_FLOAT : RHI::Format::R8G8B8A8_UNORM);
        if(result.m_state!=RPI::AttachmentReadback::ReadbackState::Success || !result.m_dataBuffer ||
            result.m_imageDescriptor.m_format!=expected || result.m_dataBuffer->size()!=size_t(size)*size*bpp) return false;
        if(m_channel==3)return SavePositionCheck(result);
        if(m_sunCapture && m_frame+1==m_totalFrames)
        {
            if(m_channel==0) m_wideColor.assign(result.m_dataBuffer->begin(),result.m_dataBuffer->end());
            if(m_channel==1)
            {
                m_sunShadow.assign(size_t(128)*128*4,0.f);
                for(uint32_t y=0;y<128;++y) for(uint32_t x=0;x<128;++x)
                {
                    float height=-2.f;
                    const uint32_t x0=x*size/128,x1=AZStd::max(x0+1,(x+1)*size/128);
                    const uint32_t y0=y*size/128,y1=AZStd::max(y0+1,(y+1)*size/128);
                    for(uint32_t sy=y0;sy<AZStd::min(size,y1);++sy) for(uint32_t sx=x0;sx<AZStd::min(size,x1);++sx)
                    {
                        const size_t sample=size_t(sy)*size+sx;
                        if(m_wideColor[sample*4+3]/255.f<m_settings.m_alphaCutoff) continue;
                        float values[4];memcpy(values,result.m_dataBuffer->data()+sample*16,16);
                        if(std::isfinite(values[3])) height=AZStd::max(height,1.f-2.f*values[3]);
                    }
                    const size_t pixel=(size_t(y)*128+x)*4;m_sunShadow[pixel]=height;m_sunShadow[pixel+3]=1.f;
                }
            }
            return true;
        }
        if (m_channel==0 && !m_previewDirectory.empty())
        {
            const bool offset=m_frame>=m_columns*m_rows;
            const auto name=AZStd::string::format("/%s_%02u.png",m_settings.IsCornerCapture() ? "CornerLayout" : (offset ? (m_settings.m_supplementalPatches ? "Patch" : (m_peelCapture ? "Peeled" : "Offset")) : "Orthographic"),
                offset ? m_frame-m_columns*m_rows : m_frame);
            if(m_settings.IsOrderedCornerCapture() || m_settings.UsesCaptureCube())
            {
                constexpr const char* faceLabels[]={"Right","Left","Front","Back","Top","Bottom"};
                const unsigned slot=CornerViews::CaptureSlot(m_frame,static_cast<unsigned>(m_settings.m_captureLayout));
                const auto label=slot<8 ? AZStd::string::format("Corner_%02u",slot) :
                    AZStd::string::format("Face_%s",faceLabels[slot-8]);
                const auto direction=FrameDirection(m_frame);
                const QImage preview(result.m_dataBuffer->data(),int(size),int(size),int(size*4),QImage::Format_RGBA8888);
                preview.save(QString::fromUtf8((m_previewDirectory+"/"+label+".png").c_str()),"PNG");
                WriteText(m_previewDirectory+"/"+label+".json",AZStd::string::format(
                    "{\"captureOrder\":%u,\"group\":\"%s\",\"outwardDirection\":[%.9g,%.9g,%.9g],\"orthographic\":true,\"nearRadii\":%.9g,\"farRadii\":%.9g,\"cameraDistanceRadii\":%.9g,\"cubeHalfExtent\":%.9g}",
                    m_frame,slot<8?"primary corner":"axis face",direction.GetX(),direction.GetY(),direction.GetZ(),
                    (m_settings.UsesCaptureCube() && CornerViews::CaptureSlot(m_frame,static_cast<unsigned>(m_settings.m_captureLayout))<8)?CornerViews::CubeCameraDistance-1.f:1.f,
                    (m_settings.UsesCaptureCube() && CornerViews::CaptureSlot(m_frame,static_cast<unsigned>(m_settings.m_captureLayout))<8)?CornerViews::CubeCameraDistance+1.f:3.f,
                    (m_settings.UsesCaptureCube() && CornerViews::CaptureSlot(m_frame,static_cast<unsigned>(m_settings.m_captureLayout))<8)?CornerViews::CubeCameraDistance:2.f,
                    m_settings.UsesCaptureCube()?m_settings.m_radius:0.f));
            }
            const QImage image(result.m_dataBuffer->data(),int(size),int(size),int(size*4),QImage::Format_RGBA8888);
            if(!m_settings.IsOrderedCornerCapture() && !m_settings.UsesCaptureCube()) image.save(QString::fromUtf8((m_previewDirectory+name).c_str()),"PNG");
        }
        if(m_settings.m_method==CaptureMethod::SixView && !m_settings.IsCornerCapture() && m_settings.m_supplementalPatches && m_frame>=6)
        {
            auto& data=m_channel==0 ? m_patchColor[m_frame-6] : m_patchDepth[m_frame-6];
            data.assign(result.m_dataBuffer->begin(),result.m_dataBuffer->end());
            return true;
        }
        if (m_wideViews && m_frame>=m_columns*m_rows)
        {
            auto& data=m_channel==0 ? m_wideColor : m_wideDepth;
            data.assign(result.m_dataBuffer->begin(),result.m_dataBuffer->end());
            if (m_channel==1)
                m_fill->Add(m_wideColor.data(),m_wideDepth.data(),m_wideClipToLocal,m_wideLocalToClip,m_wideCamera);
            return true;
        }
        const bool peeled=m_peelCapture && m_frame>=6;
        auto& atlas=peeled ? (m_channel==0 ? m_peelColor : m_peelDepth) :
            (m_channel==0?m_color:(m_channel==1?m_normalDepth:m_surfaceProperties));
        const auto tile=peeled ? m_frame%6 : (m_settings.IsCornerCapture()?CornerViews::CaptureSlot(m_frame,static_cast<unsigned>(m_settings.m_captureLayout)):m_frame);
        const uint32_t ox=(tile%m_columns)*pitch,oy=(tile/m_columns)*pitch;
        for(uint32_t y=0;y<pitch;++y) for(uint32_t x=0;x<pitch;++x)
        {
            uint32_t sx=uint32_t(std::clamp(int(x)-2,0,int(size)-1)),sy=uint32_t(std::clamp(int(y)-2,0,int(size)-1));
            memcpy(atlas.data()+((oy+y)*width+ox+x)*bpp,result.m_dataBuffer->data()+(sy*size+sx)*bpp,bpp);
        }
        return true;
    }
    void Baker::RememberCapture()
    {
        if(!m_reuseCapture||m_cachedCapture.resolution||m_settings.m_captureLayout!=BoxCaptureLayout::SourceConnectedAtlas)return;
        m_cachedCapture.resolution=m_settings.m_resolution;m_cachedCapture.sourceModel=m_settings.m_sourceModel;
        m_cachedCapture.center=m_settings.m_center;m_cachedCapture.radius=m_settings.m_radius;m_cachedCapture.cutoff=m_settings.m_alphaCutoff;
        m_cachedCapture.cutout=m_surfaceCutout;m_cachedCapture.sunDirection=m_cachedSunDirection;m_cachedCapture.sunRgb=m_bakedSunRgb;
        m_cachedCapture.color=m_color;m_cachedCapture.depth=m_normalDepth;m_cachedCapture.properties=m_surfaceProperties;m_cachedCapture.sun=m_sunShadow;
    }
    bool Baker::TryReuseCapture()
    {
        const auto& c=m_cachedCapture;
        if(!m_reuseCapture||!c.resolution||!m_settings.IsSourceConnectedCapture()||c.sourceModel!=m_settings.m_sourceModel||
            c.center!=m_settings.m_center||c.radius!=m_settings.m_radius||c.cutoff!=m_settings.m_alphaCutoff||c.cutout!=m_surfaceCutout)
            return false;
        const bool needsProperties=m_settings.UsesBakedLighting()||(m_surfaceCutout&&m_settings.UsesDynamicFoliageLighting());
        if(needsProperties&&c.properties.empty())return false;
        if(m_sunCapture&&(c.sun.size()!=size_t(128)*128*4||!c.sunDirection.IsClose(m_cachedSunDirection,1e-5f)||
            (m_settings.UsesBakedLighting()&&!c.sunRgb.IsClose(m_bakedSunRgb,1e-5f))))return false;
        if(!AutoLod::ReduceCapture(c.resolution,m_settings.m_resolution,static_cast<unsigned>(m_settings.m_captureLayout),m_settings.m_alphaCutoff,
            c.color,c.depth,c.properties,m_color,m_normalDepth,m_surfaceProperties,m_surfaceCutout))return false;
        if(!needsProperties)m_surfaceProperties.clear();
        if(m_sunCapture)m_sunShadow=c.sun;
        if(!m_previewDirectory.empty())WriteText(m_previewDirectory+"/ReusedCapture.json",AZStd::string::format(
            "{\"sourceResolution\":%u,\"targetResolution\":%u,\"sourceViews\":14,\"targetViews\":%u}",c.resolution,m_settings.m_resolution,
            CornerViews::CaptureCount(static_cast<unsigned>(m_settings.m_captureLayout))));
        return true;
    }
    bool Baker::StartConnectedSurface()
    {
        if(m_settings.IsSourceConnectedCapture()&&m_surfaceCutout)
        {
            m_connectedSourceRepair={};
            m_connectedWork=1;m_connectedCancel=std::make_shared<std::atomic<bool>>(false);
            m_connectedProgress=std::make_shared<std::atomic<uint32_t>>(0);
            auto cancel=m_connectedCancel;auto progress=m_connectedProgress;
            const unsigned n=m_settings.m_resolution,layout=static_cast<unsigned>(m_settings.m_captureLayout);const float cutoff=m_settings.m_alphaCutoff;
            const unsigned budget=AutoLod::SectionBudget(true,m_settings.m_connectedDetailPercent);
            const bool foliageCoverage=m_settings.m_foliageCoverage;
            const bool dynamicLighting=m_settings.UsesDynamicFoliageLighting();
            const bool volumeLighting=dynamicLighting&&m_settings.m_foliageVolumeLighting;
            m_status=foliageCoverage?"Building enhanced foliage coverage (CPU bake)":"Building alpha-aware shared foliage atlas (CPU bake)";
            m_connectedFuture=std::async(std::launch::async,[this,cancel,progress,n,layout,cutoff,foliageCoverage,dynamicLighting,volumeLighting,budget]()
            {
                auto surface=std::make_shared<ConnectedSurfaceAtlas::Surface>(FoliageSurfaceAtlas::Build(n,layout,m_color.data(),m_normalDepth.data(),cutoff,cancel.get(),budget,foliageCoverage,dynamicLighting?m_surfaceProperties.data():nullptr));
                if(volumeLighting&&surface->valid)
                {
                    const auto report=FoliageVolumeLighting::Bake(*surface,n,layout,m_color.data(),m_normalDepth.data(),cutoff,cancel.get());
                    if(cancel->load())*surface=ConnectedSurfaceAtlas::Failed("Cancelled");
                    else {surface->lightTransferSections=report.sections;surface->lightVolumeBytes=report.gridBytes;surface->lightMeanVisibility=report.meanVisibility;}
                }
                progress->store(1);return surface;
            });return true;
        }
        if(m_settings.IsSourceConnectedCapture())
        {
            m_connectedSourceRepair={};
            auto mesh=std::make_shared<SourceSurfaceBake::Mesh>();MeshDistanceField unused;
            if(!BuildSourceTriangles(unused,mesh.get())){m_status="Could not read source mesh for shared atlas";return false;}
            m_connectedWork=1;m_connectedCancel=std::make_shared<std::atomic<bool>>(false);
            m_connectedProgress=std::make_shared<std::atomic<uint32_t>>(0);
            auto cancel=m_connectedCancel;auto progress=m_connectedProgress;
            m_status="Building source-connected atlas (CPU bake)";
            const unsigned budget=AutoLod::SectionBudget(false,m_settings.m_connectedDetailPercent);
            const float maxError=.002f+(100u-AZStd::clamp(m_settings.m_connectedDetailPercent,10u,100u))*.00012f;
            m_connectedFuture=std::async(std::launch::async,[mesh,cancel,progress,budget,maxError]()
            {
                float error=0;auto surface=std::make_shared<ConnectedSurfaceAtlas::Surface>(SourceConnectedAtlas::Build(*mesh,budget,error,true,maxError,true));
                if(cancel->load())*surface=ConnectedSurfaceAtlas::Failed("Cancelled");
                progress->store(1);return surface;
            });return true;
        }
        m_status="Retired capture layout; select a shared surface atlas";return false;
    }
    void Baker::FinishCapture()
    {
        const AZStd::string captureStatus = m_status;
        const bool saved = Save() && Publish();
        IO::SystemFile::FindFiles((m_directory + "/*").c_str(), [this](const char* name, bool isFile)
        {
            if (isFile)
                IO::SystemFile::Delete((IO::Path(m_directory.c_str()) / name).c_str());
            return true;
        });
        IO::SystemFile::DeleteDir(m_directory.c_str());
        if (saved)
            m_status = "Capture saved; waiting for Asset Processor";
        else if (m_status == captureStatus)
            m_status = "Failed writing baked assets";
        if(!saved)m_materialPath.clear();
        StopScene();
    }
    void Baker::Tick()
    {
        if(!m_busy) return;
        if(m_connectedFuture.valid())
        {
            if(m_connectedFuture.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
            m_connectedSurface=m_connectedFuture.get();
            if(!m_connectedSurface||!m_connectedSurface->valid)
            {
                m_status=m_connectedSurface?m_connectedSurface->error:"Connected surface build failed";
                m_materialPath.clear();StopScene();return;
            }
            FinishCapture();return;
        }
        if(++m_timeout>3600) { m_status="Capture timed out; previous assets retained"; m_materialPath.clear(); StopScene(); return; }
        if(m_pending)
        {
            RPI::AttachmentReadback::ReadbackResult result;
            { AZStd::lock_guard<AZStd::mutex> lock(m_mailbox->m_mutex); if(!m_mailbox->m_ready) return;
              result=m_mailbox->m_result; m_mailbox->m_ready=false; }
            m_pending=false;
            if(!StoreTile(result)) { m_status="Readback failed or returned an unexpected pixel format"; m_materialPath.clear(); StopScene(); return; }
            if(m_channel < ((m_settings.IsVolume() || ((m_settings.UsesBakedLighting() || (m_surfaceCutout&&m_settings.UsesDynamicFoliageLighting())) && !(m_sunCapture && m_frame+1==m_totalFrames))) ? 2u : 1u)) { ++m_channel; RequestReadback(); return; }
            if(m_channel==1 && m_settings.IsCornerCapture() && !m_previewDirectory.empty() &&
                !(m_sunCapture && m_frame+1==m_totalFrames))
            {m_channel=3;RequestReadback();return;}
            m_channel=0; ++m_frame;
            if(m_frame==m_totalFrames)
            {
                if(m_settings.IsConnectedSurfaceCapture())
                {
                    RememberCapture();
                    if(!StartConnectedSurface()){m_materialPath.clear();StopScene();}
                    return;
                }
                FinishCapture();return;
            }
            SetView(); m_wait=4; m_timeout=0;
            m_status=AZStd::string::format("Capturing %u / %u",m_frame+1,m_totalFrames);
        }
        if(m_wait) { --m_wait; return; }
        const auto& captureMesh = m_branchMesh.IsValid() && m_frame >= LightweightOrbitViews ? m_branchMesh : m_mesh;
        if(!m_meshProcessor->GetModel(captureMesh)) return;
        RequestReadback();
    }
    bool Baker::Publish()
    {
        if (!IO::SystemFile::Exists(m_publishDirectory.c_str()) && !IO::SystemFile::CreateDir(m_publishDirectory.c_str()))
            return false;

        AZStd::vector<AZStd::string> files;
        const auto materialName=AtlasRevision::Names(m_revision).material;
        IO::SystemFile::FindFiles((m_directory + "/*").c_str(), [&files,&materialName](const char* name, bool isFile)
        {
            if (isFile && std::string_view(name) != materialName)
                files.emplace_back(name);
            return true;
        });
        // Publish the material last, once all of its source textures are in place.
        files.emplace_back(materialName.c_str());
        for (const auto& file : files)
        {
            if (!IO::SystemFile::Rename((IO::Path(m_directory.c_str()) / file.c_str()).c_str(),
                    (IO::Path(m_publishDirectory.c_str()) / file.c_str()).c_str(), true))
                return false;
        }

        // Revisioned capture dependencies remain available until the editor
        // confirms the replacement material and all of its images are ready.
        // Volumes use stable file names and retain their existing cleanup path.
        if(m_revision==0)
        IO::SystemFile::FindFiles((m_publishDirectory + "/*").c_str(), [&](const char* name, bool isFile)
        {
            const AZStd::string_view filename(name);
            const bool generated = AtlasRevision::IsGeneratedFile(std::string_view(name)) || filename.ends_with(".voltex");
            if (isFile && generated && AZStd::find(files.begin(), files.end(), filename) == files.end())
                IO::SystemFile::Delete((IO::Path(m_publishDirectory.c_str()) / name).c_str());
            return true;
        });
        return true;
    }

    bool Baker::BuildSourceTriangles(MeshDistanceField& triangles, SourceSurfaceBake::Mesh* reference)
    {
        auto source=Data::AssetManager::Instance().GetAsset<RPI::ModelAsset>(m_settings.m_sourceModel,Data::AssetLoadBehavior::PreLoad);
        if(!source.IsReady() || source->GetLodAssets().empty()) return false;
        struct BufferHold
        {
            RPI::ModelAsset* model;
            explicit BufferHold(RPI::ModelAsset* asset):model(asset) { model->AddRefBufferAssets(); }
            ~BufferHold() { model->ReleaseRefBufferAssets(); }
        } hold(source.Get());
        for(const auto& mesh:source->GetLodAssets().front()->GetMeshes())
        {
            const auto* view=mesh.GetSemanticBufferAssetView(Name("POSITION"));
            if(!view || view->GetBufferViewDescriptor().m_elementSize!=3*sizeof(float)) return false;
            const auto vertices=mesh.GetSemanticBufferTyped<float>(Name("POSITION"));
            const auto* normalView=mesh.GetSemanticBufferAssetView(Name("NORMAL"));
            AZStd::span<const float> sourceNormals;
            if(reference&&m_settings.IsSourceConnectedCapture()&&normalView&&normalView->GetBufferViewDescriptor().m_elementSize==3*sizeof(float))
                sourceNormals=mesh.GetSemanticBufferTyped<float>(Name("NORMAL"));
            const auto ingest=[&](const auto& indices)
            {
                if(vertices.size()!=size_t(mesh.GetVertexCount())*3 || indices.size()%3) return false;
                for(size_t i=0;i<indices.size();i+=3)
                {
                    Vector3 p[3];
                    for(unsigned j=0;j<3;++j)
                    {
                        if(indices[i+j]>=mesh.GetVertexCount()) return false;
                        p[j]=(Vector3::CreateFromFloat3(vertices.data()+size_t(indices[i+j])*3)-m_settings.m_center)/m_settings.m_radius;
                        if(!p[j].IsFinite()) return false;
                    }
                    if(reference)
                    {
                        const size_t before=reference->triangles.size();
                        reference->Add({p[0].GetX(),p[0].GetY(),p[0].GetZ()},
                            {p[1].GetX(),p[1].GetY(),p[1].GetZ()},{p[2].GetX(),p[2].GetY(),p[2].GetZ()},m_settings.IsSourceConnectedCapture());
                        if(reference->triangles.size()>before&&sourceNormals.size()==size_t(mesh.GetVertexCount())*3)
                            for(unsigned j=0;j<3;++j)
                            {const auto n=Vector3::CreateFromFloat3(sourceNormals.data()+size_t(indices[i+j])*3);if(n.IsFinite())reference->triangles.back().shading[j]={n.GetX(),n.GetY(),n.GetZ()};}
                    }
                    else triangles.AddTriangle(p[0],p[1],p[2]);
                }
                return true;
            };
            const unsigned bytes=mesh.GetIndexBufferAssetView().GetBufferViewDescriptor().m_elementSize;
            if(bytes==4) { if(!ingest(mesh.GetIndexBufferTyped<uint32_t>())) return false; }
            else if(bytes==2) { if(!ingest(mesh.GetIndexBufferTyped<uint16_t>())) return false; }
            else return false;
        }
        return reference ? reference->Build() : triangles.Build();
    }
    bool Baker::BuildSunShadow()
    {
        if(m_sunShadow.size()!=size_t(128)*128*4) {m_status="Sun depth capture is missing; rebake required";return false;}
        const auto report=AZStd::string::format("{\"resolution\":128,\"logicalTextureBytes\":131072,\"localDirectionToSun\":[%.9g,%.9g,%.9g],\"updates\":\"manual rebake; direction mismatch fades out\",\"alphaTestedCapture\":true}",
            m_cachedSunDirection.GetX(),m_cachedSunDirection.GetY(),m_cachedSunDirection.GetZ());
        if(!WriteText(m_directory+"/CachedSunShadow.json",report)) return false;
        if(!m_previewDirectory.empty())
        {
            if(!WriteText(m_previewDirectory+"/CachedSunShadow.json",report)) return false;
            QImage preview(128,128,QImage::Format_ARGB32);
            for(unsigned y=0;y<128;++y) for(unsigned x=0;x<128;++x)
            {
                const float height=m_sunShadow[(size_t(y)*128+x)*4];
                const int gray=int(AZStd::clamp((height+1)*.5f,0.f,1.f)*255);
                preview.setPixel(int(x),int(y),qRgba(gray,gray,gray,height>=-1 ? 255 : 0));
            }
            preview.save(QString::fromUtf8((m_previewDirectory+"/CachedSunShadow_Depth.png").c_str()),"PNG");
        }
        return true;
    }
    bool Baker::BakeSourceLighting(float& range)
    {
        if(m_surfaceProperties.size()!=m_color.size() || m_sunShadow.size()!=size_t(128)*128*4)
        {m_status="Baked lighting capture inputs are incomplete";return false;}
        const unsigned n=m_settings.m_resolution,pitch=n+4,width=m_columns*pitch;
        const unsigned layout=static_cast<unsigned>(m_settings.m_captureLayout);
        const auto sun=m_cachedSunDirection,right=CaptureRight(sun),up=right.Cross(-sun).GetNormalized();
        const CachedSunShadow::Basis basis{{sun.GetX(),sun.GetY(),sun.GetZ()},{right.GetX(),right.GetY(),right.GetZ()},{up.GetX(),up.GetY(),up.GetZ()}};
        const auto process=[&](bool write)
        {
            for(unsigned view=0;view<CornerViews::Count(layout);++view)
            for(unsigned y=0;y<pitch;++y)for(unsigned x=0;x<pitch;++x)
            {
                const size_t p=(size_t(view/m_columns)*pitch+y)*width+view%m_columns*pitch+x;
                if(m_color[4*p+3]/255.f<m_settings.m_alphaCutoff)continue;
                float depth;std::memcpy(&depth,m_normalDepth.data()+16*p+12,4);
                if(!std::isfinite(depth)||depth<0||depth>1)continue;
                const float u=2*(std::clamp(int(x)-2,0,int(n)-1)+.5f)/n-1;
                const float v=1-2*(std::clamp(int(y)-2,0,int(n)-1)+.5f)/n;
                const auto point=CornerViews::Position(view,u,v,depth,layout);
                const float shadow=CachedSunShadow::Visibility(basis,m_sunShadow.data(),point,m_settings.m_shadowStrength,m_settings.m_shadowBias);
                for(unsigned c=0;c<3;++c)
                {
                    const float lit=CachedSunShadow::BakedChannel(m_color[4*p+c],m_surfaceProperties[4*p+c],
                        m_surfaceProperties[4*p+3],m_bakedSunRgb.GetElement(c),shadow);
                    if(write)m_color[4*p+c]=CachedSunShadow::SrgbFromLinear(lit/range);
                    else range=std::max(range,lit);
                }
            }
        };
        range=1.f;process(false);
        if(!std::isfinite(range))return false;
        process(true);
        return WriteText(m_directory+"/BakedLighting.json",AZStd::string::format(
            "{\"sourceLighting\":true,\"encodingScale\":%.9g,\"runtimeShadowTexture\":false,\"model\":\"source diffuse IBL and selected sun; two-sided leaves; temporary alpha-tested shadow\"}",range));
    }

    bool Baker::Save()
    {
        if(!IO::SystemFile::CreateDir(m_directory.c_str())) return false;
        if(!m_settings.IsSourceConnectedCapture()){m_status="Only source-connected bakes are supported";return false;}
        const auto atlasFiles = AtlasRevision::Names(m_revision);
        const bool bakedLighting=m_settings.UsesBakedLighting();
        const bool cachedShadow=m_settings.m_type==TierType::SixViewBox && m_settings.m_cachedSunShadow && !bakedLighting;
        float bakedLightingScale=1.f;
        if((cachedShadow||bakedLighting) && !BuildSunShadow()) return false;
        if(bakedLighting && !BakeSourceLighting(bakedLightingScale))return false;
        if(!cachedShadow && !m_previewDirectory.empty())
        {
            IO::SystemFile::Delete((m_previewDirectory+"/CachedSunShadow.json").c_str());
            IO::SystemFile::Delete((m_previewDirectory+"/CachedSunShadow_Depth.png").c_str());
        }
        const bool packed=false;
        const AZStd::string colorPath = m_directory + "/" + atlasFiles.color.c_str();
        const AZStd::string depthPath = m_directory + "/" + atlasFiles.depth.c_str();
        if(m_settings.IsFootprintCapture() || (m_settings.IsCornerCapture() && m_settings.m_sourceSurfaceCoverage))
        {
            // Coverage and page addresses require the original pixel grid and
            // exact alpha; texture reduction/block compression may change both.
            constexpr const char* colorSettings=R"xml(<ObjectStream version="3">
    <Class name="TextureSettings" version="1" type="{980132FF-C450-425D-8AE0-BD96A8486177}">
        <Class name="AZ::Uuid" field="PresetID" value="{83003128-F63E-422B-AEC2-68F0A947225F}" type="{E152C105-A133-4D03-BBF8-3D4B2FBA3E2A}"/>
        <Class name="bool" field="EnableMipmap" value="false" type="{A0CA880C-AFE4-43CB-926C-59AC48496112}"/>
    </Class>
</ObjectStream>)xml";
            AZStd::string settings=colorSettings;
            if(m_settings.IsSourceConnectedCapture())
            {
                const auto closing=settings.find("    </Class>");
                settings.insert(closing,R"xml(        <Class name="ImageProcessingAtom::MipGenType" field="MipMapGenType" value="0" type="{8524F650-1417-44DA-BBB0-C707A7A1A709}"/>
        <Class name="bool" field="EngineReduce" value="true" type="{A0CA880C-AFE4-43CB-926C-59AC48496112}"/>
)xml");
            }
            if(!WriteText(colorPath+".assetinfo",settings))return false;
        }
        const bool hasFill=false,surfaceShell=false;
        const unsigned repairSize=m_settings.m_resolution;
        uint32_t width=m_columns*(m_settings.m_resolution+4),height=m_rows*(m_settings.m_resolution+4);
        const std::array<float,6> faceDepths={-2.f,-2.f,-2.f,-2.f,-2.f,-2.f};
        Shell::Result shell;
        SurfaceProxyResult surface;
        const size_t smoothedTexels=0;
        if(!m_connectedSurface||!m_connectedSurface->valid){m_status="Connected reference surface is not ready";return false;}
        const auto stripBounds=StripBounds::FromSurface(*m_connectedSurface);
        const auto angleBounds=StripBounds::FromViewingAngles(*m_connectedSurface);
        const bool angleBoundsReady = std::any_of(angleBounds[0].begin(), angleBounds[0].end(),
            [](unsigned value) { return value != 0; });
        {
            const auto report=AZStd::string::format("{\"bands\":8,\"capturedSamples\":%zu,\"boundsBytes\":256,\"extraTextureBytes\":0,\"sharedSurfaceBounds\":true}",stripBounds.samples);
            if(!WriteText(m_directory+"/ProxyStrips.json",report))return false;
            if(!m_previewDirectory.empty()&&!WriteText(m_previewDirectory+"/ProxyStrips.json",report))return false;
        }
        const SupplementalPatches::Result patchLayout{};
        const bool compactCaptures=false;
        if(!m_previewDirectory.empty())
        {
            const QImage primary(m_color.data(),int(width),int(height),int(width*4),QImage::Format_RGBA8888);
            primary.save(QString::fromUtf8((m_previewDirectory+"/Final_Primary.png").c_str()),"PNG");
            WriteDepthPreview(m_previewDirectory+"/Final_PrimaryDepth.png",m_normalDepth.data(),m_color.data(),width,height);
            IO::SystemFile::Delete((m_previewDirectory+"/Final_Supplemental.png").c_str());
            IO::SystemFile::Delete((m_previewDirectory+"/Final_SupplementalDepth.png").c_str());
            IO::SystemFile::Delete((m_previewDirectory+"/IslandCapture.json").c_str());
            IO::SystemFile::Delete((m_previewDirectory+"/SurfaceAlignedColor.json").c_str());
        }

        ConnectedColorPacking::Result packedColor;
        if(m_settings.IsSourceConnectedCapture())packedColor=ConnectedColorPacking::Pack(m_settings.m_resolution,m_color.data());
        const unsigned colorWidth=packedColor.packed?packedColor.width:width,colorHeight=packedColor.packed?packedColor.height:height;
        // TGA is a supported source image for the atlas material. Preserve the
        // sRGB bytes and alpha from the capture without recompression.
        const uint8_t header[] = {
            0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            uint8_t(colorWidth), uint8_t(colorWidth >> 8), uint8_t(colorHeight), uint8_t(colorHeight >> 8), 32, 0x28
        };
        for (size_t pixel = 0; pixel < m_color.size(); pixel += 4)
        {
            AZStd::swap(m_color[pixel], m_color[pixel + 2]);
        }
        if(packedColor.packed)for(size_t i=0;i<packedColor.pixels.size();i+=4)std::swap(packedColor.pixels[i],packedColor.pixels[i+2]);
        {
            const auto* bytes=packedColor.packed?packedColor.pixels.data():m_color.data();
            const size_t byteCount=packedColor.packed?packedColor.pixels.size():m_color.size();
            IO::SystemFile colorFile;
            if (!colorFile.Open(colorPath.c_str(),
                    IO::SystemFile::SF_OPEN_CREATE_NEW | IO::SystemFile::SF_OPEN_WRITE_ONLY) ||
                colorFile.Write(header, sizeof(header)) != sizeof(header) ||
                colorFile.Write(bytes, byteCount) != byteCount)
            {
                return false;
            }
        }
        uint32_t fusedTextureBytes=0;
        {
            CaptureOwnership::Result ownership;
            unsigned auxiliaryWidth=width,auxiliaryHeight=height;
            {

                    if(!m_connectedSurface||!m_connectedSurface->valid){m_status="Connected reference surface is not ready";return false;}
                    auto& connected=*m_connectedSurface;
                    if(!connected.foliage&&!ConnectedSurfaceAtlas::AssignAppearance(connected,m_settings.m_resolution,
                        static_cast<unsigned>(m_settings.m_captureLayout),m_color.data(),m_normalDepth.data(),m_settings.m_alphaCutoff,m_settings.IsSourceConnectedCapture()))
                    {m_status=connected.error;return false;}
                    const size_t normalSplits=m_settings.IsSourceConnectedCapture()?SourceConnectedAtlas::ApplySourceNormals(connected):0;
                    if(!connected.foliage&&m_settings.IsSourceConnectedCapture())
                    {
                        const auto coverage=SourceConnectedAtlas::AuditCoverage(connected,m_settings.m_resolution,static_cast<unsigned>(m_settings.m_captureLayout),m_color.data(),m_settings.m_alphaCutoff);
                        const auto topology=AZStd::string::format(
                            R"({"surfaceIslands":%zu,"weldedBoundaryPairs":%zu,"duplicateFacesRemoved":%zu,"correctedWindingFaces":%zu,"preservedIrregularEdges":%zu,"coveredSamples":%zu,"interiorSamples":%zu,"interiorMisses":%zu,"silhouetteMisses":%zu,"runtimeTextureOverheadBytes":0})",
                            connected.sourceIslands,connected.weldedBoundaryPairs,connected.duplicateSourceFaces,connected.correctedWindingFaces,connected.sourceBoundaryEdges,coverage.covered,coverage.interior,coverage.interiorMisses,coverage.silhouetteMisses);
                        if(!WriteText(m_directory+"/SourceTopology.json",topology))return false;
                        if(!m_previewDirectory.empty())WriteText(m_previewDirectory+"/SourceTopology.json",topology);
                    }
                    if(connected.lightTransferSections)
                    {
                        const auto report=AZStd::string::format("{\"gridResolution\":64,\"sections\":%zu,\"meanVisibility\":%.6f,\"temporaryGridBytes\":%zu,\"extraRuntimeTextureBytes\":0}",connected.lightTransferSections,connected.lightMeanVisibility,connected.lightVolumeBytes);
                        if(!WriteText(m_directory+"/FoliageVolumeLighting.json",report))return false;
                        if(!m_previewDirectory.empty())WriteText(m_previewDirectory+"/FoliageVolumeLighting.json",report);
                    }
                    if(!ConnectedSurfaceAtlas::Pack(connected,true,true)){m_status="Connected surface exceeds the texture address limit; lower Surface grid resolution";return false;}
                    ConnectedColorPacking::Append(connected,packedColor);
                    auxiliaryWidth=connected.width;auxiliaryHeight=connected.height;
                    fusedTextureBytes=uint32_t(size_t(colorWidth)*colorHeight*(m_settings.IsSourceConnectedCapture()?4:12)+connected.texture.size()*2);
                    const auto report=AZStd::string::format(
                        R"({"schema":2,"gridResolution":%u,"sharedPositions":%zu,"connectedSections":%zu,"searchNodes":%zu,"borrowedColorSections":%zu,"conformedPositions":%zu,"sharpNormalSplits":%zu,"temporaryGridBytes":%zu,"textureBytes":%u,"sourceWatertight":%s,"sourceOpenEdges":%zu,"runtimeGrid":false,"runtimeMeshAsset":false,"surfaceData":"connected positions and topology encoded in a 2D texture","sourceGeometry":"%s","opaqueOnly":%s,"foliageCoverageMask":%s})",
                        connected.resolution,connected.vertices.size(),connected.quads.size(),connected.nodes.size(),
                        connected.borrowedColors,connected.conformedPositions,normalSplits,connected.temporaryGridBytes,fusedTextureBytes,
                        m_connectedSourceRepair.m_watertight?"true":"false",m_connectedSourceRepair.m_openEdges,connected.foliage?"alpha-tested captured depth charts; bake only":m_settings.IsSourceConnectedCapture()?"simplified source connectivity; bake only":"reference signed-distance field; bake only",connected.foliage?"false":"true",connected.foliage?"true":"false");
                    if(!WriteText(m_directory+"/ConnectedSurfaceAtlas.json",report)||
                        (!m_previewDirectory.empty()&&!WriteText(m_previewDirectory+"/ConnectedSurfaceAtlas.json",report)))return false;
                    ownership.pixels=AZStd::move(connected.texture);
            }
            RPI::AttachmentReadback::ReadbackResult image; image.m_state=RPI::AttachmentReadback::ReadbackState::Success;
            image.m_attachmentType=RHI::AttachmentType::Image;
            image.m_imageDescriptor=RHI::ImageDescriptor::Create2D(RHI::ImageBindFlags::ShaderRead,width,height,
                RHI::Format::R32G32B32A32_FLOAT);
            image.m_dataBuffer=AZStd::make_shared<AZStd::vector<uint8_t>>(AZStd::move(m_normalDepth));
            // Use Atom's linear RGBA16F preset so encoded normals and depth
            // bypass the default albedo conversion.
            constexpr const char* normalDepthSettings = R"xml(<ObjectStream version="3">
    <Class name="TextureSettings" version="1" type="{980132FF-C450-425D-8AE0-BD96A8486177}">
        <Class name="AZ::Uuid" field="PresetID" value="{6D75F093-C826-437A-AD94-8631A5A4E8A2}" type="{E152C105-A133-4D03-BBF8-3D4B2FBA3E2A}"/>
        <Class name="bool" field="EnableMipmap" value="false" type="{A0CA880C-AFE4-43CB-926C-59AC48496112}"/>
    </Class>
</ObjectStream>)xml";
            if(!ownership.pixels.empty())
            {
                const auto path=m_directory+"/"+atlasFiles.ownership.c_str();
                RPI::AttachmentReadback::ReadbackResult ownershipImage=image;
                ownershipImage.m_imageDescriptor=RHI::ImageDescriptor::Create2D(RHI::ImageBindFlags::ShaderRead,auxiliaryWidth,auxiliaryHeight,RHI::Format::R32G32B32A32_FLOAT);
                const auto* bytes=reinterpret_cast<const uint8_t*>(ownership.pixels.data());
                ownershipImage.m_dataBuffer=AZStd::make_shared<AZStd::vector<uint8_t>>(bytes,bytes+ownership.pixels.size()*sizeof(float));
                const char* importSettings=(m_settings.m_captureLayout==BoxCaptureLayout::FusedSurfaceAtlas||m_settings.IsConnectedSurfaceCapture())?
                    FusedSurfaceAtlas::ImportSettings:normalDepthSettings;
                if(!WriteText(path+".assetinfo",importSettings) ||
                    Render::DdsFrameCaptureOutput(path,ownershipImage).m_result!=Render::FrameCaptureResult::Success) return false;
                auto report=AZStd::string::format(
                    "{\"schema\":3,\"mode\":\"sequential connected surface coverage\",\"candidateTexels\":%zu,\"maskBytes\":%zu,\"connectedVertices\":%zu,\"compacted\":%s,\"claims\":[",
                    ownership.assigned,ownership.pixels.size()*2,ownership.connectedVertices,compactCaptures?"true":"false");
                for(unsigned view=0;view<CornerViews::Count(static_cast<unsigned>(m_settings.m_captureLayout));++view)
                    report+=AZStd::string::format("%s%zu",view?",":"",ownership.claimed[view]);
                report+="]}";
                WriteText(m_directory+"/CaptureOwnership.json",m_settings.IsFootprintCapture()?AZStd::string("{\"mode\":\"source-connected atlas; see ConnectedSurfaceAtlas.json\"}"):report);
            }
            if(cachedShadow)
            {
                const auto path=m_directory+"/"+atlasFiles.sunShadow.c_str();
                RPI::AttachmentReadback::ReadbackResult shadowImage=image;
                shadowImage.m_imageDescriptor=RHI::ImageDescriptor::Create2D(RHI::ImageBindFlags::ShaderRead,CachedSunShadow::Resolution,CachedSunShadow::Resolution,RHI::Format::R32G32B32A32_FLOAT);
                const auto* bytes=reinterpret_cast<const uint8_t*>(m_sunShadow.data());
                shadowImage.m_dataBuffer=AZStd::make_shared<AZStd::vector<uint8_t>>(bytes,bytes+m_sunShadow.size()*sizeof(float));
                if(!WriteText(path+".assetinfo",normalDepthSettings) || Render::DdsFrameCaptureOutput(path,shadowImage).m_result!=Render::FrameCaptureResult::Success) return false;
            }
        }
        AZStd::string material=AZStd::string::format(
            "{\"materialType\":\"materials/boximpostor/impostor.materialtype\",\"materialTypeVersion\":6,\"propertyValues\":{"
            "\"impostor.color\":\"%s\",\"impostor.normalDepth\":\"%s\",\"impostor.bakeRevision\":%u,\"impostor.relight\":%s,\"impostor.bakedLightingScale\":%.9g,\"impostor.grid\":%u,"
            "\"impostor.sixViewHasFill\":%s,\"impostor.fillColor\":\"%s\",\"impostor.fillNormalDepth\":\"%s\","
            "\"impostor.packedDepthChannels\":2,\"impostor.hasPackedDepth\":%s,\"impostor.packedDepth\":\"%s\",\"impostor.repairTileSize\":%u,\"impostor.peeledLayer\":%s,\"impostor.surfaceMesh\":%s,\"impostor.surfaceCutout\":%s,"
            "\"impostor.method\":%u,\"impostor.hemisphere\":%s,\"impostor.tileSize\":%u,\"impostor.cutoff\":%.6f,"
            "\"impostor.captureDepthExtents\":[%.9g,%.9g,%.9g],\"impostor.sixViewPixelDepth\":true,\"impostor.sixViewSurfaceShell\":%s,\"impostor.positiveFaceDepths\":[%.9g,%.9g,%.9g],\"impostor.negativeFaceDepths\":[%.9g,%.9g,%.9g]}}",
            atlasFiles.color.c_str(), m_settings.IsSourceConnectedCapture()?"":atlasFiles.depth.c_str(), m_revision, bakedLighting?"false":"true",bakedLightingScale,m_settings.m_grid,
            hasFill ? "true" : "false", hasFill ? atlasFiles.fillColor.c_str() : "", hasFill ? atlasFiles.fillDepth.c_str() : "",
            packed ? "true" : "false",(packed || m_settings.UsesSharedCornerDepth()) ? atlasFiles.packedDepth.c_str() : "",repairSize, m_peelCapture ? "true" : "false", "false", m_surfaceCutout ? "true" : "false",
            static_cast<AZ::u32>(m_settings.m_method),m_settings.m_hemisphere?"true":"false",m_settings.m_resolution,m_settings.m_alphaCutoff,
            surfaceShell ? m_captureDepthExtents.GetX() : 1.f, surfaceShell ? m_captureDepthExtents.GetY() : 1.f,
            surfaceShell ? m_captureDepthExtents.GetZ() : 1.f,
            surfaceShell ? "true" : "false", faceDepths[0], faceDepths[2], faceDepths[4], faceDepths[1], faceDepths[3], faceDepths[5]);
        material.resize(material.size()-2);
        material+=AZStd::string::format(",\"impostor.patchCount\":%u,\"impostor.cornerLayout\":%u",patchLayout.count,m_settings.IsSourceConnectedCapture()?11u:(m_settings.IsCornerCapture() ? static_cast<unsigned>(m_settings.m_captureLayout) : 0u));
        material+=AZStd::string::format(",\"impostor.hasSourceSurfaceCoverage\":%s,\"impostor.hasPackedCaptures\":%s,\"impostor.captureTextureBytes\":%u",
            m_settings.IsCornerCapture() && m_settings.m_sourceSurfaceCoverage?"true":"false",compactCaptures?"true":"false",fusedTextureBytes?fusedTextureBytes:m_settings.IsCornerCapture() && (m_settings.m_sourceSurfaceCoverage || m_settings.IsFootprintCapture()) ? uint32_t(size_t(width)*height*20) : 0u);
        material+=AZStd::string::format(",\"impostor.dynamicFoliageLighting\":%s,\"impostor.foliageTransmission\":%.6f,\"impostor.foliageSkyFill\":%.6f",
            m_surfaceCutout&&m_settings.UsesDynamicFoliageLighting()?"true":"false",m_settings.m_foliageTransmission,m_settings.m_foliageSkyFill);
        material+=AZStd::string::format(",\"impostor.foliageVolumeLighting\":%s,\"impostor.foliageVolumeStrength\":%.6f",m_surfaceCutout&&m_settings.UsesDynamicFoliageLighting()&&m_settings.m_foliageVolumeLighting?"true":"false",m_settings.m_foliageVolumeStrength);
        material+=AZStd::string::format(",\"impostor.sharedCornerDepth\":%s",m_settings.UsesSharedCornerDepth()?"true":"false");
        const bool hasOwnership=m_settings.IsCornerCapture() && (m_settings.m_captureOwnership || m_settings.m_sourceSurfaceCoverage || m_settings.IsClamshellCapture() || m_settings.IsFootprintCapture());
        material+=AZStd::string::format(",\"impostor.hasCaptureOwnership\":%s,\"impostor.useCaptureOwnership\":%s,\"impostor.captureOwnership\":\"%s\"",
            hasOwnership?"true":"false",hasOwnership && !m_settings.IsFootprintCapture()?"true":"false",hasOwnership?atlasFiles.ownership.c_str():"");

        for(unsigned i=0;i<patchLayout.count;++i)
        {
            const auto& p=patchLayout.patches[i];
            material+=AZStd::string::format(",\"impostor.patchAtlas%u\":[%.9g,%.9g,%.9g,%.9g],\"impostor.patchCapture%u\":[%.9g,%.9g,%.9g,%.9g],\"impostor.patchRange%u\":[%.9g,%.9g,%.9g,0]",
                i,p.atlas[0],p.atlas[1],p.atlas[2],p.atlas[3],i,p.capture[0],p.capture[1],p.capture[2],p.capture[3],i,p.range[0],p.range[1],p.range[2]);
        }
        material+=AZStd::string::format(",\"impostor.stripBoundsReady\":%s,\"impostor.fitProxyStrips\":%s",stripBounds.samples ? "true" : "false",m_settings.m_fitProxyStrips ? "true" : "false");
        material+=AZStd::string::format(",\"impostor.sharedSurfaceBoundsReady\":%s,\"impostor.sharedSurfaceEarlyDepth\":%s",
            m_settings.IsSourceConnectedCapture()&&stripBounds.samples?"true":"false",m_settings.m_sharedSurfaceEarlyDepth?"true":"false");
        for(unsigned band=0;band<8;++band)
        {
            const auto& b=stripBounds.bands[band];
            material+=AZStd::string::format(",\"impostor.stripLow%u\":[%.9g,%.9g,%.9g,%u],\"impostor.stripHigh%u\":[%.9g,%.9g,%.9g,0]",
                band,b.low[0],b.low[1],b.low[2],b.valid ? 1u : 0u,band,b.high[0],b.high[1],b.high[2]);
        }
        if (angleBoundsReady)
        {
            material += ",\"impostor.angleStripsReady\":true";
            for (unsigned angle = 0; angle < angleBounds.size(); ++angle)
                for (unsigned group = 0; group < 4; ++group)
                {
                    const auto* values = &angleBounds[angle][4*group];
                    material += AZStd::string::format(",\"impostor.angleStrips%u_%u\":[%u,%u,%u,%u]",
                        angle,group,values[0],values[1],values[2],values[3]);
                }
        }
        if (m_settings.IsSourceConnectedCapture())
        {
            for (unsigned face = 0; face < 6; ++face)
            {
                const auto bands = StripBounds::FarFace(m_color.data(), m_settings.m_resolution, face);
                material += AZStd::string::format(",\"impostor.farStrips%u\":[%u,%u,%u,%u]",
                    face, bands[0], bands[1], bands[2], bands[3]);
            }
        }
        material+=AZStd::string::format(",\"impostor.hasSunShadow\":%s,\"impostor.useSunShadow\":%s,\"impostor.sunShadow\":\"%s\",\"impostor.sunShadowDirection\":[%.9g,%.9g,%.9g]",
            cachedShadow ? "true" : "false",cachedShadow ? "true" : "false",cachedShadow ? atlasFiles.sunShadow.c_str() : "",
            m_cachedSunDirection.GetX(),m_cachedSunDirection.GetY(),m_cachedSunDirection.GetZ());
        material+="}}";
        AZStd::string metadata=AZStd::string::format(
            "{\"schema\":1,\"owner\":\"BoxImpostor\",\"method\":%u,\"grid\":%u,\"hemisphere\":%s,\"tileSize\":%u,\"gutter\":2,"
            "\"center\":[%.9g,%.9g,%.9g],\"radius\":%.9g,\"near\":%.9g,\"far\":%.9g,\"depth\":\"linear normalized near-to-far\","
            "\"normals\":\"object space encoded xyz*0.5+0.5\",\"sourceModel\":\"%s\","
            "\"captureDepthExtents\":[%.9g,%.9g,%.9g],"
            "\"bakeRevision\":%u,\"colorFile\":\"%s\",\"normalDepthFile\":\"%s\","
            "\"wideAngleViews\":%u,\"wideAngleFov\":16,\"captureAxisOffsetDegrees\":6,\"captureDistanceRadii\":8,\"fillSamples\":%u,"
            "\"packedDepthMode\":\"outside-inside-pair\",\"packedMidpointDepths\":%s,\"packedStoredHits\":%zu,\"packedOverflowRays\":%zu,\"secondDepthLayer\":%s,\"secondDepthSize\":%u,\"peelSeparationTexels\":%.6f,\"sourceTriangles\":%zu,\"proxyTriangles\":%zu,\"unseenProxyTriangles\":%zu,"
            "\"surfaceShell\":%s,\"shellPrimaryAxis\":%u,\"shellRemovedSamples\":%u,\"shellKeptSamples\":[%u,%u,%u,%u,%u,%u]}",
            static_cast<AZ::u32>(m_settings.m_method),m_settings.m_grid,m_settings.m_hemisphere?"true":"false",m_settings.m_resolution,
            m_settings.m_center.GetX(),m_settings.m_center.GetY(),m_settings.m_center.GetZ(),m_settings.m_radius,
            m_settings.m_radius*(m_settings.UsesCaptureCube()?CornerViews::CubeCameraDistance-1.f:1.f),
            m_settings.m_radius*(m_settings.UsesCaptureCube()?CornerViews::CubeCameraDistance+1.f:3.f),
            m_settings.m_sourceModel.ToString<AZStd::string>().c_str(),
            surfaceShell ? m_captureDepthExtents.GetX() : 1.f, surfaceShell ? m_captureDepthExtents.GetY() : 1.f,
            surfaceShell ? m_captureDepthExtents.GetZ() : 1.f, m_revision, atlasFiles.color.c_str(), m_settings.IsSourceConnectedCapture()?"":atlasFiles.depth.c_str(),
            m_wideViews, m_fill ? m_fill->Samples() : 0,
            packed ? "true" : "false",m_packedHits,m_packedOverflow,
            m_peelCapture ? "true" : "false",repairSize,m_settings.m_peelSeparation,
            surface.sourceTriangles,surface.triangles,surface.unseenTriangles,
            surfaceShell ? "true" : "false",
            shell.order[0]/2, shell.removed, shell.kept[0],shell.kept[1],shell.kept[2],shell.kept[3],shell.kept[4],shell.kept[5]);
        metadata.resize(metadata.size()-1);
        metadata+=AZStd::string::format(",\"cornerLayout\":%u,\"captureViews\":%u,\"atlasColumns\":%u,\"atlasRows\":%u,\"depthSmoothing\":%.9g,\"smoothedDepthTexels\":%zu}",
            m_settings.IsCornerCapture() ? static_cast<unsigned>(m_settings.m_captureLayout) : 0u,
            m_settings.IsCornerCapture() ? CornerViews::CaptureCount(static_cast<unsigned>(m_settings.m_captureLayout)) : m_totalFrames,m_columns,m_rows,m_settings.m_depthSmoothing,smoothedTexels);
        metadata.resize(metadata.size()-1);
        metadata+=AZStd::string::format(",\"cachedSunShadow\":%s,\"sunShadowFile\":\"%s\"}",cachedShadow ? "true" : "false",cachedShadow ? atlasFiles.sunShadow.c_str() : "");
        metadata.resize(metadata.size()-1);
        metadata+=AZStd::string::format(",\"sourceSurfaceCoverage\":%s,\"packedCaptures\":%s,\"storedAtlasWidth\":%u,\"storedAtlasHeight\":%u}",
            m_settings.IsCornerCapture() && m_settings.m_sourceSurfaceCoverage?"true":"false",compactCaptures?"true":"false",colorWidth,colorHeight);
        if(m_settings.UsesCaptureCube())
        {
            metadata.resize(metadata.size()-1);
            metadata+=AZStd::string::format(",\"regionBounds\":\"cube\",\"cubeHalfExtent\":%.9g,\"cubeSideLength\":%.9g,\"cameraDistance\":%.9g}",
                m_settings.m_radius,2*m_settings.m_radius,CornerViews::CubeCameraDistance*m_settings.m_radius);
        }
        return WriteText(m_directory+"/"+atlasFiles.material.c_str(),material)&&WriteText(m_directory+"/Bake.json",metadata);
    }

    bool Baker::PrepareVolumeShape(const RPI::ModelAsset& source)
    {
        (void)source;
        return false;
    }

    bool Baker::SaveVolume()
    {
        m_status = "Volume baking is not included in this gem";
        return false;
    }
}
