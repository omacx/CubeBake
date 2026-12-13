/*
 * Copyright (c) Contributors to the Open 3D Engine Project.
 * For complete copyright and license terms please see the LICENSE at the root of this distribution.
 *
 * SPDX-License-Identifier: Apache-2.0 OR MIT
 *
 */

#pragma once

#include <AzToolsFramework/API/ToolsApplicationAPI.h>

#include <Clients/BoxImpostorSystemComponent.h>

namespace BoxImpostor
{
    /// System component for BoxImpostor editor
    class BoxImpostorEditorSystemComponent
        : public BoxImpostorSystemComponent
        , protected AzToolsFramework::EditorEvents::Bus::Handler
    {
        using BaseSystemComponent = BoxImpostorSystemComponent;
    public:
        AZ_COMPONENT_DECL(BoxImpostorEditorSystemComponent);

        static void Reflect(AZ::ReflectContext* context);

        BoxImpostorEditorSystemComponent();
        ~BoxImpostorEditorSystemComponent();

    private:
        static void GetProvidedServices(AZ::ComponentDescriptor::DependencyArrayType& provided);
        static void GetIncompatibleServices(AZ::ComponentDescriptor::DependencyArrayType& incompatible);
        static void GetRequiredServices(AZ::ComponentDescriptor::DependencyArrayType& required);
        static void GetDependentServices(AZ::ComponentDescriptor::DependencyArrayType& dependent);

        // AZ::Component
        void Activate() override;
        void Deactivate() override;
    };
} // namespace BoxImpostor
