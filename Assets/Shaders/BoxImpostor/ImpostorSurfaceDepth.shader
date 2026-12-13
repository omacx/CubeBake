{
    "Source": "ImpostorSurface.azsl",
    "DrawList": "depth",
    "DepthStencilState": {
        "Depth": {
            "Enable": true,
            "WriteMask": "All",
            "CompareFunc": "GreaterEqual"
        }
    },
    "RasterState": {
        "CullMode": "None"
    },
    "ProgramSettings": {
        "EntryPoints": [
            {
                "name": "MainVS",
                "type": "Vertex"
            },
            {
                "name": "DepthPS",
                "type": "Fragment"
            }
        ]
    }
}
