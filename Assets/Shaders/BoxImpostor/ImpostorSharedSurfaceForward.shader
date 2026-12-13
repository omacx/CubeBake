{
    "Source": "ImpostorSharedSurfaceDepth.azsl",
    "DrawList": "forward",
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
            { "name": "MainVS", "type": "Vertex" },
            { "name": "MainPS", "type": "Fragment" }
        ]
    }
}
