# Native Script Editor

- In Forge Hub, select a 3D project, choose **Edit scene**, and switch between **Scene** and **Script** at the top. If you just want Lua, use **Script Editor** directly in the Hub for any Forge project.
- Select an existing Lua file from the sidebar. The editor starts on the configured entry script for ordinary literal project settings. Files ending in .scene.lua belong to the visual Scene editor and are intentionally not listed here.
- **Check Lua** checks syntax without running the script. **Save** or **Ctrl+S** writes the active file. **Run project** launches the real project after edits are saved.
- **Ctrl+Z / Ctrl+Y** undo or redo (a typed word or a run of Backspace/Delete counts as one step, up to 200 steps), **Ctrl+A/C/X/V** select all or use the clipboard, and Shift plus an arrow key selects text. Use the wheel to scroll, or Shift+wheel to scroll sideways.
- Unsaved buffers stay open when switching files or tabs. Forge will not close with unsaved scripts. **Reload** lets you deliberately discard the open file's edits. If another editor changed the file, Forge refuses to overwrite it; copy your changes somewhere safe before reloading.
- The **VS Code** shortcut opens the active script externally. Use it for features not built into this first version, such as autocomplete, a debugger, or extensions.
## Build errors

Build .exe and the CLI build command check the configured main script and packaged Lua files before copying output. Validation compiles scripts without running them. It catches syntax errors and a missing entry point, not all runtime issues. A failed preflight leaves earlier exports untouched. In the Hub, click the orange error line or the build error banner to open the Script Editor at the reported line.
