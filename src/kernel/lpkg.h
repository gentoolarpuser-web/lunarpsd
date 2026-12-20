#pragma once
#include <stdint.h>

/* lpkg: native package manager over ramfs.
 * Repo:  /var/repo/INDEX, /var/repo/pkgs/<name>.lpkg (ustar)
 * DB:    /var/db/lpkg/installed.db, /var/db/lpkg/files/<pkg>.list */
void lpkg_init(void);

/* Run `lpkg <args>` from the shell (list/search/install/remove/
 * info/installed). */
void lpkg_execute(const char *args);

uint32_t lpkg_installed_count(void);
uint32_t lpkg_repo_count(void);
