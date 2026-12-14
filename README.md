# Forge Builder

A lightweight Windows engine for Lua-powered games, desktop apps, and widgets. The Hub launches and builds projects. Forge Editor has a 3D Scene tab and a native Lua Script tab. Ask Forge provides offline help, local project checks, and optional AI chat.

## Get started

1. Follow the [Windows build guide](docs/BUILDING.md) to install the x64 dependencies and compile the engine.
2. Open the generated bin/ForgeHub.exe and choose **New project**. App, Widget, 3D Scene, UI Demo and Audio Demo starter templates are included.
3. Use **Run** to test a project. Use **Script Editor** to edit Lua, or **Edit scene** for a 3D project. **Build .exe** creates a distributable folder under dist/. Share the whole output folder, not only the executable.

[Lua API](docs/AI_GUIDE.md) · [Script Editor](docs/SCRIPT_EDITOR.md) · [Ask Forge](docs/ASK_FORGE.md) · [MCP setup](docs/AI_SETUP.md)

**Export ZIP** in Forge Hub reviews the files you intend to share and includes the runtime automatically. See [Export ZIP](docs/EXPORT_ZIP.md). This public repository is source-only. No Windows installer or preview ZIP is included.

Dependencies are obtained separately using the Windows build guide. See [asset and dependency notes](docs/ASSETS.md).

## License

Forge Builder is licensed under the [MIT License](LICENSE) for original material that GeoDragon has the right to license. Third-party dependencies and materials remain under their own terms.