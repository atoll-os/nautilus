/*
 * Copyright (C) 2026 The Atoll contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "nautilus-rename-file-popover.h"

#include <adwaita.h>

#define NAUTILUS_TYPE_RENAME_DIALOG (nautilus_rename_dialog_get_type ())
G_DECLARE_FINAL_TYPE (NautilusRenameDialog, nautilus_rename_dialog, NAUTILUS, RENAME_DIALOG, AdwDialog)

NautilusRenameDialog *nautilus_rename_dialog_new (NautilusFile           *target_file,
                                                  NautilusRenameCallback  callback,
                                                  gpointer                callback_data);
