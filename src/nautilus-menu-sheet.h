/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <adwaita.h>

G_BEGIN_DECLS

gboolean   nautilus_menu_sheet_is_supported     (void);
AdwDialog *nautilus_menu_sheet_new              (const char   *title,
                                                 GMenuModel   *model);
void       nautilus_menu_sheet_add_action_group (AdwDialog    *sheet,
                                                 const char   *prefix,
                                                 GActionGroup *action_group);
void       nautilus_menu_sheet_set_custom_child (AdwDialog    *sheet,
                                                 const char   *id,
                                                 GtkWidget    *child);

GMenu     *nautilus_menu_sheet_copy_model       (GMenuModel         *model,
                                                 const char * const *left_out);

G_END_DECLS
