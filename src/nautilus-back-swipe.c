/*
 * Copyright (C) 2026 The Atoll contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "nautilus-back-swipe.h"

#include "nautilus-window-slot.h"

/* How far from the edge a finger may start, the same as libadwaita's */
#define EDGE_WIDTH 32
/* How far it has to go */
#define BACK_DISTANCE 72
/* How far it has to go to open the sidebar */
#define SIDEBAR_DISTANCE 24
/* Where the arrow ends up */
#define ARROW_MARGIN 18

/**
 * NautilusBackSwipe:
 *
 * What a finger does in a narrow window when it swipes in from the edge where
 * the sidebar is: go back in the history of a slot, or end selection mode. If
 * there is nothing to go back to, the sidebar opens. An arrow follows the
 * finger, and is highlighted as soon as lifting the finger goes back.
 *
 * AdwOverlaySplitView has a gesture for the sidebar too, but the views are
 * faster and select files with a rubberband.
 */
struct _NautilusBackSwipe
{
    AdwBin parent_instance;

    AdwOverlaySplitView *split_view; /* Unowned */
    NautilusWindowSlot *slot; /* Unowned */
    GtkWidget *arrow;

    gboolean swiping;
    double distance;
};

G_DEFINE_FINAL_TYPE (NautilusBackSwipe, nautilus_back_swipe, ADW_TYPE_BIN)

static void
reset (NautilusBackSwipe *self)
{
    self->swiping = FALSE;
    self->distance = 0;
    gtk_widget_set_visible (self->arrow, FALSE);
    gtk_widget_remove_css_class (self->arrow, "ready");
}

static gboolean
has_way_back (NautilusBackSwipe *self)
{
    return self->slot != NULL &&
           (nautilus_window_slot_get_can_go_back (self->slot) ||
            nautilus_window_slot_get_selection_mode (self->slot));
}

/**
 * nautilus_back_swipe_begin:
 * @self: a `NautilusBackSwipe` instance
 * @x: where the finger touched the widget
 *
 * Returns: whether a swipe can start there
 */
gboolean
nautilus_back_swipe_begin (NautilusBackSwipe *self,
                           double             x)
{
    gboolean rtl = gtk_widget_get_direction (GTK_WIDGET (self)) == GTK_TEXT_DIR_RTL;
    double from_edge = rtl ? gtk_widget_get_width (GTK_WIDGET (self)) - x : x;

    reset (self);

    return self->slot != NULL &&
           from_edge <= EDGE_WIDTH &&
           nautilus_window_slot_get_narrow (self->slot);
}

/**
 * nautilus_back_swipe_update:
 * @self: a `NautilusBackSwipe` instance
 * @offset_x: how far the finger moved
 * @offset_y: how far the finger moved
 *
 * Returns: %FALSE if this is no swipe back, but scrolling for example
 */
gboolean
nautilus_back_swipe_update (NautilusBackSwipe *self,
                            double             offset_x,
                            double             offset_y)
{
    gboolean rtl = gtk_widget_get_direction (GTK_WIDGET (self)) == GTK_TEXT_DIR_RTL;
    double distance = rtl ? -offset_x : offset_x;

    if (!self->swiping)
    {
        if (distance <= ABS (offset_y))
        {
            return FALSE;
        }

        self->swiping = TRUE;
    }

    if (!has_way_back (self))
    {
        if (distance >= SIDEBAR_DISTANCE && self->split_view != NULL)
        {
            adw_overlay_split_view_set_show_sidebar (self->split_view, TRUE);
        }

        return TRUE;
    }

    double progress = CLAMP (distance / BACK_DISTANCE, 0, 1);

    self->distance = distance;
    gtk_widget_set_visible (self->arrow, TRUE);
    gtk_widget_set_opacity (self->arrow, progress);
    gtk_widget_set_margin_start (self->arrow, progress * ARROW_MARGIN);

    if (progress >= 1)
    {
        gtk_widget_add_css_class (self->arrow, "ready");
    }
    else
    {
        gtk_widget_remove_css_class (self->arrow, "ready");
    }

    return TRUE;
}

/**
 * nautilus_back_swipe_end:
 * @self: a `NautilusBackSwipe` instance
 *
 * The finger was lifted. Goes back if it went far enough, and didn't return.
 */
void
nautilus_back_swipe_end (NautilusBackSwipe *self)
{
    gboolean go_back = self->swiping && self->distance >= BACK_DISTANCE && has_way_back (self);

    reset (self);

    if (!go_back || self->slot == NULL)
    {
        return;
    }

    if (nautilus_window_slot_get_selection_mode (self->slot))
    {
        nautilus_window_slot_cancel_selection_mode (self->slot);
    }
    else
    {
        gtk_widget_activate_action (GTK_WIDGET (self->slot), "slot.back", NULL);
    }
}

static void
on_drag_begin (GtkGestureDrag    *gesture,
               double             x,
               double             y,
               NautilusBackSwipe *self)
{
    if (!nautilus_back_swipe_begin (self, x))
    {
        gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_DENIED);
    }
}

static void
on_drag_update (GtkGestureDrag    *gesture,
                double             offset_x,
                double             offset_y,
                NautilusBackSwipe *self)
{
    if (!self->swiping &&
        !gtk_drag_check_threshold (GTK_WIDGET (self), 0, 0, offset_x, offset_y))
    {
        return;
    }

    gboolean is_swipe = nautilus_back_swipe_update (self, offset_x, offset_y);

    gtk_gesture_set_state (GTK_GESTURE (gesture),
                           is_swipe ? GTK_EVENT_SEQUENCE_CLAIMED : GTK_EVENT_SEQUENCE_DENIED);
}

static void
on_drag_end (GtkGestureDrag    *gesture,
             double             offset_x,
             double             offset_y,
             NautilusBackSwipe *self)
{
    nautilus_back_swipe_end (self);
}

static void
on_cancel (GtkGesture        *gesture,
           GdkEventSequence  *sequence,
           NautilusBackSwipe *self)
{
    reset (self);
}

/**
 * nautilus_back_swipe_set_slot:
 * @self: a `NautilusBackSwipe` instance
 * @slot: (nullable): the slot whose history to use
 */
void
nautilus_back_swipe_set_slot (NautilusBackSwipe  *self,
                              NautilusWindowSlot *slot)
{
    if (g_set_weak_pointer (&self->slot, slot))
    {
        reset (self);
    }
}

static void
on_child_changed (NautilusBackSwipe *self)
{
    /* The arrow is above the child */
    gtk_widget_insert_before (self->arrow, GTK_WIDGET (self), NULL);
}

static void
nautilus_back_swipe_dispose (GObject *object)
{
    NautilusBackSwipe *self = NAUTILUS_BACK_SWIPE (object);

    g_signal_handlers_disconnect_by_func (self, on_child_changed, NULL);
    g_clear_weak_pointer (&self->slot);
    g_clear_weak_pointer (&self->split_view);
    g_clear_pointer (&self->arrow, gtk_widget_unparent);

    G_OBJECT_CLASS (nautilus_back_swipe_parent_class)->dispose (object);
}

static void
nautilus_back_swipe_init (NautilusBackSwipe *self)
{
    GtkGesture *drag = gtk_gesture_drag_new ();

    self->arrow = gtk_image_new_from_icon_name ("go-previous-symbolic");
    gtk_widget_add_css_class (self->arrow, "nautilus-back-arrow");
    gtk_widget_set_halign (self->arrow, GTK_ALIGN_START);
    gtk_widget_set_valign (self->arrow, GTK_ALIGN_CENTER);
    gtk_widget_set_can_target (self->arrow, FALSE);
    gtk_widget_set_visible (self->arrow, FALSE);
    gtk_widget_set_parent (self->arrow, GTK_WIDGET (self));
    g_signal_connect (self, "notify::child", G_CALLBACK (on_child_changed), NULL);

    /* Before the view starts to scroll */
    gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (drag), GTK_PHASE_CAPTURE);
    gtk_gesture_single_set_touch_only (GTK_GESTURE_SINGLE (drag), TRUE);
    g_signal_connect (drag, "drag-begin", G_CALLBACK (on_drag_begin), self);
    g_signal_connect (drag, "drag-update", G_CALLBACK (on_drag_update), self);
    g_signal_connect (drag, "drag-end", G_CALLBACK (on_drag_end), self);
    g_signal_connect (drag, "cancel", G_CALLBACK (on_cancel), self);
    gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (drag));
}

static void
nautilus_back_swipe_class_init (NautilusBackSwipeClass *klass)
{
    G_OBJECT_CLASS (klass)->dispose = nautilus_back_swipe_dispose;
}

/**
 * nautilus_back_swipe_new:
 * @split_view: the view with the sidebar
 *
 * Puts itself around the content of @split_view.
 */
NautilusBackSwipe *
nautilus_back_swipe_new (AdwOverlaySplitView *split_view)
{
    NautilusBackSwipe *self = g_object_new (NAUTILUS_TYPE_BACK_SWIPE, NULL);
    g_autoptr (GtkWidget) content = g_object_ref (adw_overlay_split_view_get_content (split_view));

    g_set_weak_pointer (&self->split_view, split_view);
    adw_overlay_split_view_set_content (split_view, NULL);
    adw_bin_set_child (ADW_BIN (self), content);
    adw_overlay_split_view_set_content (split_view, GTK_WIDGET (self));

    return self;
}
