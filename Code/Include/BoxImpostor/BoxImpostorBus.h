/*
 * Copyright (c) Contributors to the Open 3D Engine Project.
 * For complete copyright and license terms please see the LICENSE at the root of this distribution.
 *
 * SPDX-License-Identifier: Apache-2.0 OR MIT
 *
 */

#pragma once

#include <BoxImpostor/BoxImpostorTypeIds.h>

#include <AzCore/EBus/EBus.h>
#include <AzCore/Interface/Interface.h>

namespace BoxImpostor
{
    class BoxImpostorRequests
    {
    public:
        AZ_RTTI(BoxImpostorRequests, BoxImpostorRequestsTypeId);
        virtual ~BoxImpostorRequests() = default;
        // Put your public methods here
    };

    class BoxImpostorBusTraits
        : public AZ::EBusTraits
    {
    public:
        //////////////////////////////////////////////////////////////////////////
        // EBusTraits overrides
        static constexpr AZ::EBusHandlerPolicy HandlerPolicy = AZ::EBusHandlerPolicy::Single;
        static constexpr AZ::EBusAddressPolicy AddressPolicy = AZ::EBusAddressPolicy::Single;
        //////////////////////////////////////////////////////////////////////////
    };

    using BoxImpostorRequestBus = AZ::EBus<BoxImpostorRequests, BoxImpostorBusTraits>;
    using BoxImpostorInterface = AZ::Interface<BoxImpostorRequests>;

} // namespace BoxImpostor
