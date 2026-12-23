/*
 * Copyright (C) 2026 The GNOME project contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <adwaita.h>

G_BEGIN_DECLS

#define NAUTILUS_TYPE_MENU_SHEET (nautilus_menu_sheet_get_type ())

G_DECLARE_FINAL_TYPE (NautilusMenuSheet, nautilus_menu_sheet, NAUTILUS, MENU_SHEET, AdwDialog)

NautilusMenuSheet *nautilus_menu_sheet_new (const char   *title,
                                            GMenuModel   *model,
                                            const char   *prefix,
                                            GActionGroup *action_group);

GMenu *nautilus_menu_sheet_copy_model (GMenuModel         *model,
                                       const char * const *left_out);

G_END_DECLS
