/*
 * Copyright (c) Contributors to the Open 3D Engine Project.
 * For complete copyright and license terms please see the LICENSE at the root of this distribution.
 *
 * SPDX-License-Identifier: Apache-2.0 OR MIT
 *
 */

#pragma once

namespace BoxImpostor
{
    // System Component TypeIds
    inline constexpr const char* BoxImpostorSystemComponentTypeId = "{56443AF1-04F6-5A79-83B5-B457C2558165}";
    inline constexpr const char* BoxImpostorEditorSystemComponentTypeId = "{2911812F-0969-5665-8E77-62257888150A}";

    // Module derived classes TypeIds
    inline constexpr const char* BoxImpostorModuleInterfaceTypeId = "{D32BC884-2119-5657-8665-9BAC484DE278}";
    inline constexpr const char* BoxImpostorModuleTypeId = "{A57EFEA7-3B99-5E8A-A0F6-3719DDEEEB4A}";
    // The Editor Module by default is mutually exclusive with the Client Module
    // so they use the Same TypeId
    inline constexpr const char* BoxImpostorEditorModuleTypeId = BoxImpostorModuleTypeId;

    // Interface TypeIds
    inline constexpr const char* BoxImpostorRequestsTypeId = "{E90EA600-AD2F-58BA-BEA0-F312AA6DC0BA}";
} // namespace BoxImpostor
