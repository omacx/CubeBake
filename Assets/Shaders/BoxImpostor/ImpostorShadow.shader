{
    "Source": "ImpostorShadow.azsl",
    "DrawList": "shadow",
    "DepthStencilState": {
        "Depth": {
            "Enable": true,
            "WriteMask": "All",
            "CompareFunc": "LessEqual"
        }
    },
    "RasterState": {
        "CullMode": "None",
        "depthBias": "10",
        "depthBiasSlopeScale": "4"
    },
    "ProgramSettings": {
        "EntryPoints": [
            {
                "name": "ShadowVS",
                "type": "Vertex"
            },
            {
                "name": "ShadowPS",
                "type": "Fragment"
            }
        ]
    }
}
