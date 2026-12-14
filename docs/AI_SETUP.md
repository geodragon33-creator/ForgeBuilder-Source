# Connecting AI apps to Forge Builder

Forge Builder includes an MCP server (the same kind of connection Godot and Blender use).
Command: `C:\path\to\ForgeBuilder\bin\forge.exe mcp`

## Tools it gives the AI
| Tool | What it does |
|---|---|
| forge_guide | The full engine guide (the AI should read this first) |
| list_projects / list_templates | See your projects and the starter templates |
| create_project | New project from a template |
| list_files / read_file / write_file | Work on a project's files (only inside project folders) |
| test_project | Runs the project briefly and returns its log + a screenshot |
| run_project | Opens the project on your screen |
| get_log | The last run's log (errors with line numbers) |
| build_exe | Builds the standalone .exe |
| open_editor | Opens a 3D project in Forge Editor |

## Claude desktop app
1. Claude → **Settings** → **Developer** → **Edit Config** (opens `claude_desktop_config.json`).
2. Add the `forge-builder` entry inside `"mcpServers"` (keep any servers already there, e.g. Blender):
```json
{
  "mcpServers": {
    "forge-builder": {
      "command": "C:\\path\\to\\ForgeBuilder\\bin\\forge.exe",
      "args": ["mcp"]
    }
  }
}
```
3. Save the file and fully quit and reopen Claude (right-click the tray icon → Quit).

## Claude Code (terminal)
```
claude mcp add forge-builder -- C:\path\to\ForgeBuilder\bin\forge.exe mcp
```

## Other apps (VS Code Copilot, LM Studio, local AI tools, Lumi)
Any app that supports **local (stdio) MCP servers** can use the same command and argument:
command `C:\path\to\ForgeBuilder\bin\forge.exe`, argument `mcp`.
Apps that only accept **remote (HTTP) MCP servers** need an HTTP bridge - ask to have one added.

## Test it yourself

After building, run the following from Command Prompt in the checkout. It uses the bundled test request file:

    bin\forge.exe mcp < engine\mcp-selftest.jsonl

The first requests should return initialization and the tool list. To exercise the included project request, create TestApp with the App template first. Keep MCP local and connect only an assistant you trust to use your Forge project files.