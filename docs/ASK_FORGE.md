# Ask Forge

Select a Forge project, then open **Ask Forge** from the top bar. The **Project:** label tells you which project the panel is using. With no Forge project selected, the panel offers general help.

## Editing source

Use **Edit Source** on the project card or inside Ask Forge. It opens the selected project and its entry script in VS Code, if available. If VS Code cannot be opened, use the source folder to choose a Lua editor. Save your Lua edits and use **Run** to test them. Use **Build .exe** when you want a new distributable build. Edit the project source, not the existing executable.

## Offline Help

Search for a Forge Builder topic, click a starter card, or open the complete Forge Lua guide. When a project is selected, Ask Forge can explain common startup errors using its latest run log locally. Offline Help never needs an account or internet connection.

## Project Check

Select a Forge project in the Hub, then open **Ask Forge > Project check > Scan project**. It looks for Lua syntax errors, missing files named in project.lua (entry script, icon and font), and common errors in the last run log. Findings include a file and line when available, plus a suggested next step. Refresh the Hub first if you changed the paths in project.lua.

The scan runs locally without starting the project, editing its files, or sending results to AI chat. It skips generated, vendor, hidden and asset folders when looking for Lua scripts, and reports when scan limits are reached. A clean check is not proof the project will run or behave correctly.

## Optional OpenAI chat (Windows)

1. Create an API key in your own [OpenAI API account](https://platform.openai.com/api-keys). API usage is billed separately from ChatGPT subscriptions.
2. From the Windows Start menu, open **Edit environment variables for your account**. Under **User variables**, select **New** and name the variable OPENAI_API_KEY. Paste the key there, not into your project or the chat.
3. Close and reopen Forge Hub, then open **Ask Forge > AI chat**. If your launcher still has the old environment after relaunching, sign out and back in to refresh it.

AI chat sends nothing until you select **Review request**, inspect the question, selected project name/type/entry script, and included Forge guide excerpts, then select **Send to OpenAI**. The selected project's run-log excerpt is excluded by default; if you turn it on, review it for paths, credentials, or private details before sending. The assistant suggests changes and never edits your project. To disable AI chat, remove the user variable and reopen the Hub.

The optional FORGE_OPENAI_MODEL user variable overrides the default model, gpt-4.1-mini.