#pragma once
#include "../fs/ramfs.h"

/* Full-screen modal text editor (Nothing style): black canvas,
 * off-white text, red top/bottom status bars. Ctrl+S saves to
 * ramfs (creating the file if needed), Ctrl+Q exits without
 * saving unsaved changes. `existing` may be NULL for a new file. */
void editor_edit(struct ramfs_node *cwd, const char *path,
                 struct ramfs_node *existing);
