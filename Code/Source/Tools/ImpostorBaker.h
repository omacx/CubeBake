#pragma once
#include "BoxImpostorComponent.h"
#include "MeshDistanceField.h"
#include "PerspectiveFill.h"
#include "SupplementalPatches.h"
#include <memory>
#include <future>
#include <atomic>
#include <Atom/RPI.Public/Scene.h>
#include <Atom/RPI.Public/RenderPipeline.h>
#include <Atom/RPI.Public/View.h>
#include <Atom/RPI.Public/Pass/AttachmentReadback.h>
#include <AzCore/std/parallel/mutex.h>
#include <AzCore/std/smart_ptr/shared_ptr.h>

namespace BoxImpostor
{
    namespace SourceSurfaceBake { class Mesh; }
    namespace ConnectedSurfaceAtlas {struct Surface;}
    class Baker
    {
    public:
        ~Baker();
        bool Start(AZ::EntityId source,Settings settings,AZStd::string& error);
        void Tick();
        void Cancel();
        void BeginCaptureReuse(){m_reuseCapture=true;m_cachedCapture={};}
        void EndCaptureReuse(){m_reuseCapture=false;m_cachedCapture={};}
        bool Busy() const { return m_busy; }
        const AZStd::string& Status() const { return m_status; }
        uint32_t CapturePercent() const
        {
            if(!m_busy||!m_totalFrames)return 0;
            if(m_settings.IsConnectedSurfaceCapture())
            {
                if(m_connectedProgress)return 70+AZStd::min(29u,29u*m_connectedProgress->load(std::memory_order_relaxed)/m_connectedWork);
                return 70*m_frame/m_totalFrames;
            }
            return 100*m_frame/m_totalFrames;
        }
        const AZStd::string& MaterialPath() const { return m_materialPath; }
        const Settings& BakedSettings() const { return m_settings; }
        uint32_t Revision() const { return m_revision; }
    private:
        struct Mailbox
        {
            AZStd::mutex m_mutex;
            bool m_ready=false;
            AZ::RPI::AttachmentReadback::ReadbackResult m_result;
        };
        void StopScene();
        void SetView();
        void RequestReadback();
        bool StoreTile(const AZ::RPI::AttachmentReadback::ReadbackResult& result);
        bool SavePositionCheck(const AZ::RPI::AttachmentReadback::ReadbackResult& result);
        bool Save();
        bool StartConnectedSurface();
        void FinishCapture();

        bool BuildSourceTriangles(MeshDistanceField& triangles, SourceSurfaceBake::Mesh* reference=nullptr);
        bool BuildSunShadow();
        bool BakeSourceLighting(float& range);
        AZ::Vector3 m_bakedSunRgb=AZ::Vector3::CreateZero();
        AZ::Vector3 m_cachedSunDirection=AZ::Vector3::CreateAxisZ();
        AZStd::vector<float> m_sunShadow;
        AZStd::vector<float> m_packedDepth;
        size_t m_packedHits=0,m_packedOverflow=0;
        bool Publish();
        bool SaveVolume();
        bool PrepareVolumeShape(const AZ::RPI::ModelAsset& model);
        AZ::Vector3 FrameDirection(uint32_t frame) const;
        AZ::Vector3 m_sliceHalfExtents = AZ::Vector3::CreateZero();
        Settings m_settings;
        MeshDistanceField m_volumeShape;
        MeshDistanceField::RepairResult m_shapeRepair;
        AZ::RPI::ScenePtr m_scene;
        AZ::RPI::RenderPipelinePtr m_pipeline;
        AZ::RPI::ViewPtr m_view;
        AZ::Render::MeshFeatureProcessorInterface* m_meshProcessor=nullptr;
        AZ::Render::MeshFeatureProcessorInterface::MeshHandle m_mesh;
        AZ::Render::MeshFeatureProcessorInterface::MeshHandle m_branchMesh;
        AZStd::shared_ptr<Mailbox> m_mailbox;
        AZStd::vector<uint8_t> m_color,m_normalDepth,m_surfaceProperties;
        struct CaptureCache
        {
            unsigned resolution=0;
            AZ::Data::AssetId sourceModel;
            AZ::Vector3 center=AZ::Vector3::CreateZero(),sunDirection=AZ::Vector3::CreateAxisZ(),sunRgb=AZ::Vector3::CreateZero();
            float radius=0,cutoff=0;
            bool cutout=false;
            AZStd::vector<uint8_t> color,depth,properties;
            AZStd::vector<float> sun;
        };
        bool m_reuseCapture=false;
        CaptureCache m_cachedCapture;
        bool TryReuseCapture();
        void RememberCapture();
        AZStd::vector<uint8_t> m_wideColor,m_wideDepth;
        std::array<AZStd::vector<uint8_t>,SupplementalPatches::Count> m_patchColor,m_patchDepth;
        AZStd::vector<uint8_t> m_peelColor,m_peelDepth;
        AZStd::vector<AZ::Data::Instance<AZ::RPI::Material>> m_captureMaterials;
        AZ::Data::Instance<AZ::RPI::Image> m_firstDepthImage;
        bool m_peelCapture=false;
        std::unique_ptr<Shell::PerspectiveFill> m_fill;
        Shell::Matrix m_wideClipToLocal{},m_wideLocalToClip{};
        Shell::Point m_wideCamera{};
        AZStd::string m_directory,m_publishDirectory,m_materialPath,m_captureName,m_status="Ready";
        AZStd::string m_previewDirectory;
        uint32_t m_frame=0,m_channel=0,m_wait=0,m_timeout=0,m_columns=0,m_rows=0;
        uint32_t m_revision=0;
        AZ::Vector3 m_captureDepthExtents=AZ::Vector3::CreateOne();
        uint32_t m_totalFrames=0,m_wideViews=0;
        bool m_busy=false,m_pending=false,m_registered=false;
        bool m_surfaceCutout=false;
        bool m_sunCapture=false;
        std::future<std::shared_ptr<ConnectedSurfaceAtlas::Surface>> m_connectedFuture;
        std::shared_ptr<ConnectedSurfaceAtlas::Surface> m_connectedSurface;
        std::shared_ptr<std::atomic<bool>> m_connectedCancel;
        std::shared_ptr<std::atomic<uint32_t>> m_connectedProgress;
        uint32_t m_connectedWork=1;
        MeshDistanceField::RepairResult m_connectedSourceRepair;
    };
}
