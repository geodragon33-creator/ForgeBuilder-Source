# Export ZIP

In Forge Hub, select a project, then select **Export ZIP**. Review the list and uncheck any files you do not want to send. The manifest and configured main script are fixed. Common notes start unchecked; known credential files, hidden items and build/cache folders do not appear. Review the selection before sharing; this is not a secrets scanner.

The package is built from a temporary copy, with no changes to the source or earlier exports. If a selected file changes while you review, use **Refresh** before exporting. The ZIP in dist contains the executable, runtime dependencies, selected project files, and available notices. The recipient should extract the entire ZIP.
