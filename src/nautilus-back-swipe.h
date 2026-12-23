/*
 * Copyright (C) 2026 The Atoll contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "nautilus-types.h"

#include <adwaita.h>

#define NAUTILUS_TYPE_BACK_SWIPE (nautilus_back_swipe_get_type ())
G_DECLARE_FINAL_TYPE (NautilusBackSwipe, nautilus_back_swipe, NAUTILUS, BACK_SWIPE, AdwBin)

NautilusBackSwipe *nautilus_back_swipe_new (AdwOverlaySplitView *split_view);

void     nautilus_back_swipe_set_slot   (NautilusBackSwipe  *self,
                                         NautilusWindowSlot *slot);
gboolean nautilus_back_swipe_begin      (NautilusBackSwipe  *self,
                                         double              x);
gboolean nautilus_back_swipe_update     (NautilusBackSwipe  *self,
                                         double              offset_x,
                                         double              offset_y);
void     nautilus_back_swipe_end        (NautilusBackSwipe  *self);
