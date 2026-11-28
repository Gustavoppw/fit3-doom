/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef FITDOOM_SAVE_H
#define FITDOOM_SAVE_H

#define FITDOOM_SAVE_PREFIX "/user/apps/doom-save-"

int fitdoom_commit_save(const char *temporary, const char *destination);
void fitdoom_discard_save(const char *temporary);

#endif
