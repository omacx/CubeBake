/*
 * Copyright (c) Contributors to the Open 3D Engine Project.
 * For complete copyright and license terms please see the LICENSE at the root of this distribution.
 *
 * SPDX-License-Identifier: Apache-2.0 OR MIT
 *
 */

#pragma once

#include <AzCore/Component/Component.h>
#include <AzCore/Component/TickBus.h>
#include <Atom/RPI.Public/Pass/PassSystemInterface.h>
#include <BoxImpostor/BoxImpostorBus.h>

namespace BoxImpostor
{
    class BoxImpostorSystemComponent
        : public AZ::Component
        , protected BoxImpostorRequestBus::Handler
        , public AZ::TickBus::Handler
    {
    public:
        AZ_COMPONENT_DECL(BoxImpostorSystemComponent);

        static void Reflect(AZ::ReflectContext* context);

        static void GetProvidedServices(AZ::ComponentDescriptor::DependencyArrayType& provided);
        static void GetIncompatibleServices(AZ::ComponentDescriptor::DependencyArrayType& incompatible);
        static void GetRequiredServices(AZ::ComponentDescriptor::DependencyArrayType& required);
        static void GetDependentServices(AZ::ComponentDescriptor::DependencyArrayType& dependent);

        BoxImpostorSystemComponent();
        ~BoxImpostorSystemComponent();

    protected:
        ////////////////////////////////////////////////////////////////////////
        // BoxImpostorRequestBus interface implementation

        ////////////////////////////////////////////////////////////////////////

        ////////////////////////////////////////////////////////////////////////
        // AZ::Component interface implementation
        void Init() override;
        void Activate() override;
        void Deactivate() override;
        ////////////////////////////////////////////////////////////////////////

        ////////////////////////////////////////////////////////////////////////
        // AZTickBus interface implementation
        void OnTick(float deltaTime, AZ::ScriptTimePoint time) override;
        void ConfigureSharedDepthInput();
        AZ::RPI::PassSystemInterface::OnReadyLoadTemplatesEvent::Handler m_sharedDepthEvent{[this](){ConfigureSharedDepthInput();}};
        bool m_sharedDepthConfigured=false;
        ////////////////////////////////////////////////////////////////////////
    };

} // namespace BoxImpostor
