{
    "Source": "ImpostorFoliage.azsl",
    "DrawList": "transparent",
    "DepthStencilState": {
        "Depth": {
            "Enable": true,
            "WriteMask": "Zero",
            "CompareFunc": "GreaterEqual"
        }
    },
    "RasterState": {
        "CullMode": "None"
    },
    "GlobalTargetBlendState": {
        "Enable": true,
        "BlendSource": "One",
        "BlendAlphaSource": "One",
        "BlendDest": "AlphaSourceInverse",
        "BlendAlphaDest": "AlphaSourceInverse",
        "BlendOp": "Add",
        "BlendAlphaOp": "Add"
    },
    "ProgramSettings": {
        "EntryPoints": [
            {"name": "MainVS", "type": "Vertex"},
            {"name": "MainPS", "type": "Fragment"}
        ]
    }
}
