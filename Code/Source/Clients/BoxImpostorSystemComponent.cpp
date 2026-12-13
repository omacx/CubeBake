/*
 * Copyright (c) Contributors to the Open 3D Engine Project.
 * For complete copyright and license terms please see the LICENSE at the root of this distribution.
 *
 * SPDX-License-Identifier: Apache-2.0 OR MIT
 *
 */

#include "BoxImpostorSystemComponent.h"

#include <BoxImpostor/BoxImpostorTypeIds.h>

#include <AzCore/Serialization/SerializeContext.h>
#include <Atom/RPI.Reflect/Pass/PassTemplate.h>

namespace BoxImpostor
{
    constexpr bool EnableSharedForwardIntegration = true;
    AZ_COMPONENT_IMPL(BoxImpostorSystemComponent, "BoxImpostorSystemComponent",
        BoxImpostorSystemComponentTypeId);

    void BoxImpostorSystemComponent::Reflect(AZ::ReflectContext* context)
    {
        if (auto serializeContext = azrtti_cast<AZ::SerializeContext*>(context))
        {
            serializeContext->Class<BoxImpostorSystemComponent, AZ::Component>()
                ->Version(0)
                ;
        }
    }

    void BoxImpostorSystemComponent::GetProvidedServices(AZ::ComponentDescriptor::DependencyArrayType& provided)
    {
        provided.push_back(AZ_CRC_CE("BoxImpostorService"));
    }

    void BoxImpostorSystemComponent::GetIncompatibleServices(AZ::ComponentDescriptor::DependencyArrayType& incompatible)
    {
        incompatible.push_back(AZ_CRC_CE("BoxImpostorService"));
    }

    void BoxImpostorSystemComponent::GetRequiredServices(AZ::ComponentDescriptor::DependencyArrayType& required)
    {
        if constexpr(EnableSharedForwardIntegration)required.push_back(AZ_CRC_CE("RPISystem"));
    }

    void BoxImpostorSystemComponent::GetDependentServices([[maybe_unused]] AZ::ComponentDescriptor::DependencyArrayType& dependent)
    {
    }

    BoxImpostorSystemComponent::BoxImpostorSystemComponent()
    {
        if (BoxImpostorInterface::Get() == nullptr)
        {
            BoxImpostorInterface::Register(this);
        }
    }

    BoxImpostorSystemComponent::~BoxImpostorSystemComponent()
    {
        if (BoxImpostorInterface::Get() == this)
        {
            BoxImpostorInterface::Unregister(this);
        }
    }

    void BoxImpostorSystemComponent::Init()
    {
    }

    void BoxImpostorSystemComponent::Activate()
    {
        BoxImpostorRequestBus::Handler::BusConnect();
        AZ::TickBus::Handler::BusConnect();
        if constexpr(EnableSharedForwardIntegration)
            if(auto* passes=AZ::RPI::PassSystemInterface::Get())
            {passes->ConnectEvent(m_sharedDepthEvent);ConfigureSharedDepthInput();}
    }

    void BoxImpostorSystemComponent::Deactivate()
    {
        m_sharedDepthEvent.Disconnect();
        AZ::TickBus::Handler::BusDisconnect();
        BoxImpostorRequestBus::Handler::BusDisconnect();
    }

    void BoxImpostorSystemComponent::ConfigureSharedDepthInput()
    {
        if constexpr(EnableSharedForwardIntegration)
        {
        if(m_sharedDepthConfigured)return;
        using namespace AZ;using namespace RPI;
        auto* passes=PassSystemInterface::Get();if(!passes)return;
        const Name parentName("OpaqueParentTemplate"),forwardName("ForwardPassTemplate"),
            customName("ImpostorSharedForwardDepthTemplate"),slotName("ImpostorSceneDepth");
        if(passes->HasTemplate(customName)){m_sharedDepthConfigured=true;return;}
        if(!passes->HasTemplate(parentName)||!passes->HasTemplate(forwardName))return;
        // Do not replace live templates, nor guess at a custom pipeline.
        if(passes->HasPassesForTemplateName(parentName)){m_sharedDepthConfigured=true;return;}
        const auto parent=passes->GetPassTemplate(parentName),forward=passes->GetPassTemplate(forwardName);
        if(!parent||!forward)return;
        bool hasLinear=false;for(const auto& slot:parent->m_slots)hasLinear|=slot.m_name==Name("DepthLinear")&&slot.m_slotType==PassSlotType::Input;
        if(!hasLinear){m_sharedDepthConfigured=true;return;}
        auto modified=parent->Clone(),child=forward->Clone();
        bool found=false;
        for(auto& request:modified->m_passRequests)
        {
            if(request.m_passName!=Name("Forward")||request.m_templateName!=forwardName)continue;
            bool hasDepth=false;for(const auto& c:request.m_connections)hasDepth|=c.m_localSlot==Name("DepthStencilInputOutput")&&c.m_attachmentRef.m_pass==Name("Parent")&&c.m_attachmentRef.m_attachment==Name("DepthStencil");
            if(!hasDepth)continue;
            request.m_templateName=customName;
            PassConnection connection;connection.m_localSlot=slotName;connection.m_attachmentRef.m_pass=Name("Parent");connection.m_attachmentRef.m_attachment=Name("DepthLinear");
            request.AddInputConnection(connection);found=true;break;
        }
        if(!found){m_sharedDepthConfigured=true;return;}
        child->m_name=customName;
        PassSlot slot;slot.m_name=slotName;slot.m_shaderInputName=Name("m_linearDepthTexture");slot.m_slotType=PassSlotType::Input;
        slot.m_scopeAttachmentUsage=RHI::ScopeAttachmentUsage::Shader;slot.m_scopeAttachmentStage=RHI::ScopeAttachmentStage::FragmentShader;
        child->AddSlot(slot);
        if(!passes->AddPassTemplate(customName,child))return;
        auto backup=parent->Clone();
        passes->RemovePassTemplate(parentName);
        if(!passes->AddPassTemplate(parentName,modified))
        {
            passes->AddPassTemplate(parentName,backup);passes->RemovePassTemplate(customName);return;
        }
        m_sharedDepthConfigured=true;
        AZ_Printf("BoxImpostor","Bound existing opaque linear-depth snapshot to the standard Forward pass; no new image.\n");
        }
    }
    void BoxImpostorSystemComponent::OnTick([[maybe_unused]] float deltaTime, [[maybe_unused]] AZ::ScriptTimePoint time)
    {
        if constexpr(EnableSharedForwardIntegration)
            if(!m_sharedDepthConfigured)ConfigureSharedDepthInput();
    }

} // namespace BoxImpostor
