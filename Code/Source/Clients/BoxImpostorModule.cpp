/*
 * Copyright (c) Contributors to the Open 3D Engine Project.
 * For complete copyright and license terms please see the LICENSE at the root of this distribution.
 *
 * SPDX-License-Identifier: Apache-2.0 OR MIT
 *
 */

#include <BoxImpostor/BoxImpostorTypeIds.h>
#include <BoxImpostorModuleInterface.h>
#include "BoxImpostorSystemComponent.h"

namespace BoxImpostor
{
    class BoxImpostorModule
        : public BoxImpostorModuleInterface
    {
    public:
        AZ_RTTI(BoxImpostorModule, BoxImpostorModuleTypeId, BoxImpostorModuleInterface);
        AZ_CLASS_ALLOCATOR(BoxImpostorModule, AZ::SystemAllocator);
    };
}// namespace BoxImpostor

#if defined(O3DE_GEM_NAME)
AZ_DECLARE_MODULE_CLASS(AZ_JOIN(Gem_, O3DE_GEM_NAME), BoxImpostor::BoxImpostorModule)
#else
AZ_DECLARE_MODULE_CLASS(Gem_BoxImpostor, BoxImpostor::BoxImpostorModule)
#endif
