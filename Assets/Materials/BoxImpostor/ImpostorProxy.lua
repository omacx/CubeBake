function GetMaterialPropertyDependencies()
    return { "impostor.tightProxy", "impostor.blendFoliage", "impostor.method", "impostor.sixViewPixelDepth", "impostor.surfaceMesh", "impostor.cornerLayout", "impostor.sharedSurfaceBoundsReady", "impostor.sharedSurfaceEarlyDepth", "impostor.sharedSceneDepthReady", "impostor.castSceneShadows" }
end

function Process(context)
    local surface = context:GetMaterialPropertyValue_bool("impostor.surfaceMesh")
    context:GetShaderByTag("SurfaceForward"):SetEnabled(surface)
    context:GetShaderByTag("SurfaceDepth"):SetEnabled(surface)
    local tight = context:GetMaterialPropertyValue_bool("impostor.tightProxy")
    local foliage = context:GetMaterialPropertyValue_bool("impostor.blendFoliage")
    -- The box color pass writes reconstructed depth, but Atom also needs it
    -- in the early depth pass for depth resolve and screen-space effects.
    local depthBox = context:GetMaterialPropertyValue_uint("impostor.method") == 1 and
        context:GetMaterialPropertyValue_bool("impostor.sixViewPixelDepth")
    local boxPass = depthBox and not tight and not foliage
    local shared = not surface and boxPass and context:GetMaterialPropertyValue_uint("impostor.cornerLayout") == 11 and
        context:GetMaterialPropertyValue_bool("impostor.sharedSurfaceBoundsReady") and
        context:GetMaterialPropertyValue_bool("impostor.sharedSurfaceEarlyDepth")
    -- Disabled shadow shaders generate no shadow draw item, not even a
    -- fragment discard pass. Only connected surface assets can use this.
    local castSceneShadows = not surface and boxPass and
        context:GetMaterialPropertyValue_uint("impostor.cornerLayout") == 11 and
        context:GetMaterialPropertyValue_bool("impostor.castSceneShadows")
    context:GetShaderByTag("SharedSurfaceShadow"):SetEnabled(castSceneShadows)
    local sceneDepth = shared and context:GetMaterialPropertyValue_bool("impostor.sharedSceneDepthReady")
    context:GetShaderByTag("SharedSceneForward"):SetEnabled(sceneDepth)
    context:GetShaderByTag("SharedSurfaceForward"):SetEnabled(shared and not sceneDepth)
    context:GetShaderByTag("SharedSurfaceDepth"):SetEnabled(shared)
    context:GetShaderByTag("BoxForwardDepth"):SetEnabled(not surface and boxPass and not shared)
    context:GetShaderByTag("CardForward"):SetEnabled(not surface and (not tight and not foliage and not boxPass))
    context:GetShaderByTag("CardDepth"):SetEnabled(not surface and not shared and (not tight and not foliage))
    context:GetShaderByTag("BoundsForward"):SetEnabled(not surface and (tight and not foliage))
    context:GetShaderByTag("BoundsDepth"):SetEnabled(not surface and (tight and not foliage))
    context:GetShaderByTag("Foliage"):SetEnabled(not surface and (foliage))
end
