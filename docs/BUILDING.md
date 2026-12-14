# Building on Windows x64

Install Visual Studio 2022 or its Build Tools with the Desktop development with C++ workload and a Windows SDK.

If you have an existing working Forge Builder installation, point at its dependency folder for the current PowerShell session:

    $env:FORGE_DEPENDENCY_ROOT = 'C:\path\to\existing\ForgeBuilder\thirdparty'
    .\build-engine.bat nopause

Alternatively, populate the ignored thirdparty directory. These are the package names and layout expected by the build:

| Directory | Dependency |
| --- | --- |
| SDL3 | [SDL 3.4.22](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.22), Visual C++ development package |
| SDL3_image | [SDL_image 3.4.10](https://github.com/libsdl-org/SDL_image/releases/tag/release-3.4.10), Visual C++ development package |
| SDL3_ttf | [SDL_ttf 3.2.2](https://github.com/libsdl-org/SDL_ttf/releases/tag/release-3.2.2), Visual C++ development package |
| SDL3_mixer | [SDL_mixer 3.2.6](https://github.com/libsdl-org/SDL_mixer/releases/tag/release-3.2.6), Visual C++ development package |
| lua | [Lua 5.4.8](https://www.lua.org/ftp/lua-5.4.8.tar.gz), contents of its src directory |
| filament | [Google Filament](https://github.com/google/filament/releases), matching Windows package with lib/x86_64/mt static libraries and the lightroom_14b IBL and skybox under bin/assets/ibl |
| webview2 | [Microsoft WebView2 SDK](https://www.nuget.org/packages/Microsoft.Web.WebView2), with include/WebView2.h and lib/x64/WebView2LoaderStatic.lib. Web features also need the WebView2 Runtime. |

The build has been exercised with an existing dependency bundle. A from-scratch SDK download workflow is not yet verified. Keep dependency notices with the corresponding packages; do not commit the dependency directory.

After building, open bin/ForgeHub.exe, or create a starter from the command line:

    .\bin\forge.exe new Demo --template app
    .\bin\forge.exe run projects\Demo