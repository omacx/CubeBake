{
    "Source": "ImpostorCapture.azsl",
    "DrawList": "impostorCapture",
    "DepthStencilState": {
        "Depth": {
            "Enable": true,
            "CompareFunc": "GreaterEqual",
            "WriteMask": "All"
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
                "name": "MainPS",
                "type": "Fragment"
            }
        ]
    }
}
