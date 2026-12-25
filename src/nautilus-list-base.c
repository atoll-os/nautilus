/*
 * Copyright (C) 2022 The GNOME project contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "nautilus-list-base.h"
#include "nautilus-list-base-private.h"

#include "nautilus-application.h"
#include "nautilus-directory.h"
#include "nautilus-dnd.h"
#include "nautilus-view-cell.h"
#include "nautilus-view-item.h"
#include "nautilus-view-model.h"
#include "nautilus-enum-types.h"
#include "nautilus-file.h"
#include "nautilus-file-operations.h"
#include "nautilus-metadata.h"
#include "nautilus-global-preferences.h"
#include "nautilus-thumbnails.h"

#ifdef GDK_WINDOWING_X11
#include <gdk/x11/gdkx.h>
#endif

/* 1 page worth of scroll in 100ms zooms in or out when the ctrl key is held */
#define SCROLL_TO_ZOOM_INTERVAL 100

/**
 * NautilusListBase:
 *
 * Abstract class containing shared code for #NautilusFilesView implementations
 * using a #GtkListBase-derived widget (e.g. GtkGridView, GtkColumnView) which
 * takes a #NautilusViewModel instance as its model and and a #NautilusViewCell
 * instance as #GtkListItem:child.
 *
 * It has been has been created to avoid code duplication in implementations,
 * while keeping #NautilusFilesView implementation-agnostic (should the need for
 * non-#GtkListBase views arise).
 */

typedef struct _NautilusListBasePrivate NautilusListBasePrivate;
struct _NautilusListBasePrivate
{
    NautilusViewModel *model;
    NautilusFile *directory_as_file;

    GtkWidget *overlay;
    GtkWidget *scrolled_window;

    gboolean dnd_disabled;
    gboolean single_click_mode;

    gboolean activate_on_release;
    gboolean toggle_on_release;
    gboolean ignore_release;
    gboolean deny_background_click;
    gboolean touches_background;
    NautilusFile *pressed_file;

    gboolean narrow;
    gboolean selection_mode;
    NautilusMode mode;

    /* Selecting a range by dragging a finger over the items */
    GtkGesture *touch_long_press;
    GtkGesture *touch_drag;
    NautilusFile *touch_file;
    GtkBitset *drag_base;
    guint drag_anchor;
    guint drag_current;
    gboolean drag_selects;
    graphene_point_t drag_point;
    guint drag_scroll_tick_id;
    gint64 drag_scroll_time;

    GdkDragAction drag_item_action;
    GdkDragAction drag_view_action;
    graphene_point_t hover_start_point;
    guint hover_timer_id;
    GtkDropTarget *view_drop_target;

    gdouble amount_scrolled_for_zoom;
    guint scroll_timeout_id;
};

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE (NautilusListBase, nautilus_list_base, ADW_TYPE_BIN)

enum
{
    ACTIVATE_SELECTION,
    PERFORM_DROP,
    POPUP_BACKGROUND_CONTEXT_MENU,
    POPUP_SELECTION_CONTEXT_MENU,
    LAST_SIGNAL
};

static guint signals[LAST_SIGNAL];

enum
{
    PROP_0,
    PROP_ICON_SIZE,
    PROP_MODEL,
    PROP_NARROW,
    PROP_SELECTION_MODE,
    PROP_SORT_STATE,
    N_PROPS
};

static GParamSpec *properties[N_PROPS] = { NULL, };

static inline NautilusViewItem *
get_view_item (GListModel *model,
               guint       position)
{
    g_autoptr (GtkTreeListRow) row = g_list_model_get_item (model, position);

    g_return_val_if_fail (GTK_IS_TREE_LIST_ROW (row), NULL);
    return NAUTILUS_VIEW_ITEM (gtk_tree_list_row_get_item (row));
}

static inline void
internal_scroll_to (NautilusListBase   *self,
                    guint               position,
                    GtkListScrollFlags  flags,
                    GtkScrollInfo      *scroll)
{
    NAUTILUS_LIST_BASE_CLASS (G_OBJECT_GET_CLASS (self))->scroll_to (self, position, flags, scroll);
}

static guint
nautilus_list_base_get_icon_size (NautilusListBase *self)
{
    return NAUTILUS_LIST_BASE_CLASS (G_OBJECT_GET_CLASS (self))->get_icon_size (self);
}

GVariant *
nautilus_list_base_get_sort_state (NautilusListBase *self)
{
    return NAUTILUS_LIST_BASE_CLASS (G_OBJECT_GET_CLASS (self))->get_sort_state (self);
}

void
nautilus_list_base_set_model (NautilusListBase  *self,
                              NautilusViewModel *model)
{
    g_object_set (self, "model", model, NULL);
}

void
nautilus_list_base_set_sort_state (NautilusListBase *self,
                                   GVariant         *sort_state)
{
    NAUTILUS_LIST_BASE_CLASS (G_OBJECT_GET_CLASS (self))->set_sort_state (self, sort_state);

    g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SORT_STATE]);
}

void
nautilus_list_base_set_cursor (NautilusListBase *self,
                               guint             position,
                               gboolean          select,
                               gboolean          scroll_to)
{
    GtkScrollInfo *info = gtk_scroll_info_new ();
    GtkListScrollFlags flags = (select ?
                                GTK_LIST_SCROLL_FOCUS | GTK_LIST_SCROLL_SELECT :
                                GTK_LIST_SCROLL_FOCUS);

    gtk_scroll_info_set_enable_vertical (info, scroll_to);
    gtk_scroll_info_set_enable_horizontal (info, scroll_to);

    internal_scroll_to (self, position, flags, info);
}

/* GtkListBase changes selection only with the primary button, and only after
 * release. But we need to anticipate selection earlier if we are to activate it
 * or open its context menu. This helper should be used in these situations if
 * it's desirable to act on a multi-item selection, because it preserves it. */
static void
select_single_item_if_not_selected (NautilusListBase *self,
                                    NautilusViewCell *cell)
{
    NautilusViewModel *model;
    guint position = nautilus_view_cell_get_position (cell);

    model = nautilus_list_base_get_model (self);
    if (!gtk_selection_model_is_selected (GTK_SELECTION_MODEL (model), position))
    {
        nautilus_list_base_set_cursor (self, position, TRUE, FALSE);
    }
}

void
nautilus_list_base_activate_selection (NautilusListBase *self,
                                       gboolean          open_in_new_tab)
{
    NautilusOpenFlags flags = 0;

    if (open_in_new_tab)
    {
        flags |= NAUTILUS_OPEN_FLAG_NEW_TAB;
        flags |= NAUTILUS_OPEN_FLAG_DONT_MAKE_ACTIVE;
    }

    g_signal_emit (self, signals[ACTIVATE_SELECTION], 0, flags);
}

static void
open_context_menu_on_press (NautilusListBase *self,
                            NautilusViewCell *cell,
                            gdouble           x,
                            gdouble           y)
{
    /* Antecipate selection, if necessary. */
    select_single_item_if_not_selected (self, cell);

    g_signal_emit (self, signals[POPUP_SELECTION_CONTEXT_MENU], 0, x, y, GTK_WIDGET (cell));
}

static void
rubberband_set_state (NautilusListBase *self,
                      gboolean          enabled)
{
    /* This is a temporary workaround to deal with the rubberbanding issues
     * during a drag and drop. Disable rubberband on item press and enable
     * rubberband on item release/stop. See:
     * https://gitlab.gnome.org/GNOME/gtk/-/issues/5670 */

    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    if (priv->model != NULL && nautilus_view_model_get_single_selection (priv->model))
    {
        /* Rubberband is always disabled in this case. Do nothing. */
        return;
    }

    NAUTILUS_LIST_BASE_CLASS (G_OBJECT_GET_CLASS (self))->set_enable_rubberband (self, enabled);
}

/**
 * nautilus_list_base_add_overlay:
 * @self: a `NautilusListBase` instance
 * @widget: a `GtkWidget` to be added
 *
 * Adds @widget as an overlay to the view. This allows the view event handling,
 * such as secondary clicks and drops, to work as expected even if the pointer
 * is on the overlay.
 *
 * The primary use case is the empty status page.
 */
void
nautilus_list_base_add_overlay (NautilusListBase *self,
                                GtkWidget        *widget)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    gtk_overlay_add_overlay (GTK_OVERLAY (priv->overlay), widget);
}

static gboolean
is_touch_event (GtkEventController *controller)
{
    GdkDevice *device = gtk_event_controller_get_current_event_device (controller);

    return device != NULL && gdk_device_get_source (device) == GDK_SOURCE_TOUCHSCREEN;
}

static NautilusFile *
get_cell_file (NautilusViewCell *cell)
{
    g_autoptr (NautilusViewItem) item = nautilus_view_cell_get_item (cell);

    return item != NULL ? nautilus_view_item_get_file (item) : NULL;
}

static gboolean
can_select_many (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    return priv->model != NULL &&
           !nautilus_view_model_get_single_selection (priv->model) &&
           nautilus_list_base_get_view_info (self).view_id != NAUTILUS_VIEW_NETWORK_ID;
}

/**
 * nautilus_list_base_can_select_file:
 * @self: a `NautilusListBase` instance
 * @file: a file in the view
 *
 * Returns: whether @file can be among several selected files. An app which asks
 * for files can't take a folder, and the other way round.
 */
gboolean
nautilus_list_base_can_select_file (NautilusListBase *self,
                                    NautilusFile     *file)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    switch (priv->mode)
    {
        case NAUTILUS_MODE_OPEN_FILES:
        {
            return !nautilus_file_opens_in_view (file);
        }

        case NAUTILUS_MODE_OPEN_FOLDERS:
        {
            return nautilus_file_opens_in_view (file);
        }

        default:
        {
            return TRUE;
        }
    }
}

/**
 * nautilus_list_base_is_available:
 * @self: a `NautilusListBase` instance
 * @file: a file in the view
 *
 * Returns: whether anything can be done with @file. When an app asks for a
 * folder, files are only there to recognize the folder.
 */
gboolean
nautilus_list_base_is_available (NautilusListBase *self,
                                 NautilusFile     *file)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    return (priv->mode != NAUTILUS_MODE_OPEN_FOLDER &&
            priv->mode != NAUTILUS_MODE_OPEN_FOLDERS) ||
           nautilus_file_opens_in_view (file);
}

/**
 * nautilus_list_base_get_tap_action:
 * @self: a `NautilusListBase` instance
 * @file: the file which was tapped
 *
 * Returns: what a tap on @file does in a narrow window
 */
NautilusTapAction
nautilus_list_base_get_tap_action (NautilusListBase *self,
                                   NautilusFile     *file)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    if (!nautilus_list_base_is_available (self, file))
    {
        return NAUTILUS_TAP_NONE;
    }

    if (priv->selection_mode && nautilus_list_base_can_select_file (self, file))
    {
        return NAUTILUS_TAP_TOGGLE;
    }

    if (nautilus_file_opens_in_view (file))
    {
        return NAUTILUS_TAP_OPEN;
    }

    switch (priv->mode)
    {
        case NAUTILUS_MODE_OPEN_FILES:
        {
            /* The app takes several files, so the first one doesn't end it. */
            return NAUTILUS_TAP_TOGGLE;
        }

        case NAUTILUS_MODE_SAVE_FILE:
        {
            /* This only takes over the name, without asking to replace. */
            return NAUTILUS_TAP_SELECT;
        }

        default:
        {
            return NAUTILUS_TAP_OPEN;
        }
    }
}

static guint
find_position_of_file (NautilusListBase *self,
                       NautilusFile     *file)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    guint n_items = g_list_model_get_n_items (G_LIST_MODEL (priv->model));

    for (guint i = 0; i < n_items; i++)
    {
        g_autoptr (NautilusViewItem) item = get_view_item (G_LIST_MODEL (priv->model), i);

        if (nautilus_view_item_get_file (item) == file)
        {
            return i;
        }
    }

    return GTK_INVALID_LIST_POSITION;
}

static gboolean
selection_is_empty (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    g_autoptr (GtkBitset) selection = gtk_selection_model_get_selection (GTK_SELECTION_MODEL (priv->model));

    return gtk_bitset_is_empty (selection);
}

static void
stop_drag_scroll (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    if (priv->drag_scroll_tick_id != 0)
    {
        gtk_widget_remove_tick_callback (GTK_WIDGET (self), priv->drag_scroll_tick_id);
        priv->drag_scroll_tick_id = 0;
    }
}

/**
 * nautilus_list_base_drag_select_begin:
 * @self: a `NautilusListBase` instance
 * @file: the file which was touched
 *
 * Start selecting a range of items at @file, in selection mode. The range
 * deselects if selection mode was already on and @file was selected.
 *
 * Views reuse their cells, and files come and go, so this takes the touched file
 * and not a position or a cell.
 *
 * Returns: %FALSE if @file is not in the view anymore. Nothing changes then.
 */
gboolean
nautilus_list_base_drag_select_begin (NautilusListBase *self,
                                      NautilusFile     *file)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    guint position;
    g_autoptr (GtkBitset) selection = NULL;

    if (!can_select_many (self) || !nautilus_list_base_can_select_file (self, file))
    {
        return FALSE;
    }

    position = find_position_of_file (self, file);
    if (position == GTK_INVALID_LIST_POSITION)
    {
        return FALSE;
    }

    g_clear_pointer (&priv->drag_base, gtk_bitset_unref);

    if (priv->selection_mode)
    {
        selection = gtk_selection_model_get_selection (GTK_SELECTION_MODEL (priv->model));
        priv->drag_base = gtk_bitset_copy (selection);
        priv->drag_selects = !gtk_bitset_contains (selection, position);
    }
    else
    {
        priv->drag_base = gtk_bitset_new_empty ();
        priv->drag_selects = TRUE;
    }

    priv->drag_anchor = position;
    priv->drag_current = GTK_INVALID_LIST_POSITION;
    nautilus_list_base_drag_select_update (self, position);
    nautilus_list_base_set_selection_mode (self, TRUE);

    return TRUE;
}

/**
 * nautilus_list_base_drag_select_update:
 * @self: a `NautilusListBase` instance
 * @position: the position the finger is at now
 *
 * Extend the range to @position. Items which are not in the range anymore go
 * back to what they were before.
 */
void
nautilus_list_base_drag_select_update (NautilusListBase *self,
                                       guint             position)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    g_autoptr (GtkBitset) selected = NULL;
    g_autoptr (GtkBitset) mask = NULL;
    guint first, last;

    if (priv->drag_base == NULL || position == priv->drag_current)
    {
        return;
    }

    priv->drag_current = position;
    first = MIN (priv->drag_anchor, position);
    last = MAX (priv->drag_anchor, position);

    selected = gtk_bitset_copy (priv->drag_base);
    if (priv->drag_selects)
    {
        for (guint i = first; i <= last; i++)
        {
            g_autoptr (NautilusViewItem) item = get_view_item (G_LIST_MODEL (priv->model), i);

            if (nautilus_list_base_can_select_file (self, nautilus_view_item_get_file (item)))
            {
                gtk_bitset_add (selected, i);
            }
        }
    }
    else
    {
        gtk_bitset_remove_range_closed (selected, first, last);
    }

    mask = gtk_bitset_new_range (0, g_list_model_get_n_items (G_LIST_MODEL (priv->model)));
    gtk_selection_model_set_selection (GTK_SELECTION_MODEL (priv->model), selected, mask);
}

/**
 * nautilus_list_base_drag_select_end:
 * @self: a `NautilusListBase` instance
 *
 * Keep the selection as it is. Selection mode ends if nothing is left selected.
 */
void
nautilus_list_base_drag_select_end (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    stop_drag_scroll (self);

    if (priv->drag_base == NULL)
    {
        return;
    }

    g_clear_pointer (&priv->drag_base, gtk_bitset_unref);

    if (selection_is_empty (self))
    {
        nautilus_list_base_set_selection_mode (self, FALSE);
    }
}

/**
 * nautilus_list_base_press_file:
 * @self: a `NautilusListBase` instance
 * @file: (nullable): the file which was pressed
 *
 * Remember what the press was on, until nautilus_list_base_release_file().
 */
void
nautilus_list_base_press_file (NautilusListBase *self,
                               NautilusFile     *file)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    g_set_object (&priv->pressed_file, file);
}

/**
 * nautilus_list_base_release_file:
 * @self: a `NautilusListBase` instance
 * @file: (nullable): the file under the pointer now
 *
 * Returns: whether a click ends on the same file it started on. The cell may
 * show another file by now, for example because a new one was sorted before it.
 */
gboolean
nautilus_list_base_release_file (NautilusListBase *self,
                                 NautilusFile     *file)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    g_autoptr (NautilusFile) pressed_file = g_steal_pointer (&priv->pressed_file);

    return file != NULL && file == pressed_file;
}

static void
toggle_position (NautilusListBase *self,
                 guint             position)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    GtkSelectionModel *model = GTK_SELECTION_MODEL (priv->model);

    if (!priv->selection_mode)
    {
        /* The first of several files */
        gtk_selection_model_select_item (model, position, TRUE);
        nautilus_list_base_set_selection_mode (self, TRUE);
        return;
    }

    if (!gtk_selection_model_is_selected (model, position))
    {
        gtk_selection_model_select_item (model, position, FALSE);
        return;
    }

    gtk_selection_model_unselect_item (model, position);
    if (selection_is_empty (self))
    {
        nautilus_list_base_set_selection_mode (self, FALSE);
    }
}

static void
on_model_items_changed (NautilusListBase *self,
                        guint             position,
                        guint             removed,
                        guint             added)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    gboolean was_dragging = (priv->drag_base != NULL);

    /* The range is made of positions, which mean other files now. */
    nautilus_list_base_drag_select_end (self);

    /* The last selected file was moved away or put into the trash */
    if (priv->selection_mode && !was_dragging && removed > 0 && selection_is_empty (self))
    {
        nautilus_list_base_set_selection_mode (self, FALSE);
    }
}

static NautilusViewCell *
pick_cell (NautilusListBase *self,
           double            x,
           double            y)
{
    GtkWidget *widget = gtk_widget_pick (GTK_WIDGET (self), x, y, GTK_PICK_DEFAULT);

    while (widget != NULL && widget != GTK_WIDGET (self))
    {
        if (NAUTILUS_IS_VIEW_CELL (widget))
        {
            return NAUTILUS_VIEW_CELL (widget);
        }
        widget = gtk_widget_get_parent (widget);
    }

    return NULL;
}

static void
drag_select_at_point (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    double height = gtk_widget_get_height (GTK_WIDGET (self));
    NautilusViewCell *cell = pick_cell (self, priv->drag_point.x,
                                        CLAMP (priv->drag_point.y, 0, height - 1));

    if (cell != NULL)
    {
        nautilus_list_base_drag_select_update (self, nautilus_view_cell_get_position (cell));
    }
}

#define TOUCH_GAP 16.0
#define DRAG_SCROLL_EDGE 64.0
#define DRAG_SCROLL_SPEED 900.0 /* px/s, right at the edge and beyond */

static double
get_drag_scroll_speed (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    double height = gtk_widget_get_height (GTK_WIDGET (self));
    double y = priv->drag_point.y;

    if (y < DRAG_SCROLL_EDGE)
    {
        return -DRAG_SCROLL_SPEED * MIN (1.0, (DRAG_SCROLL_EDGE - y) / DRAG_SCROLL_EDGE);
    }
    else if (y > height - DRAG_SCROLL_EDGE)
    {
        return DRAG_SCROLL_SPEED * MIN (1.0, (y - height + DRAG_SCROLL_EDGE) / DRAG_SCROLL_EDGE);
    }

    return 0.0;
}

static gboolean
drag_scroll_tick (GtkWidget     *widget,
                  GdkFrameClock *clock,
                  gpointer       user_data)
{
    NautilusListBase *self = NAUTILUS_LIST_BASE (widget);
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    GtkAdjustment *adjustment = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (priv->scrolled_window));
    gint64 now = gdk_frame_clock_get_frame_time (clock);
    double seconds = (now - priv->drag_scroll_time) / (double) G_USEC_PER_SEC;

    priv->drag_scroll_time = now;
    gtk_adjustment_set_value (adjustment,
                              gtk_adjustment_get_value (adjustment) +
                              get_drag_scroll_speed (self) * MIN (seconds, 0.1));
    drag_select_at_point (self);

    return G_SOURCE_CONTINUE;
}

/* A finger which lands in the gap between two items means one of them. */
static NautilusViewCell *
pick_cell_near (NautilusListBase *self,
                double            x,
                double            y)
{
    const double offsets[][2] =
    {
        { 0, 0 }, { 0, -TOUCH_GAP }, { 0, TOUCH_GAP }, { -TOUCH_GAP, 0 }, { TOUCH_GAP, 0 },
    };

    for (guint i = 0; i < G_N_ELEMENTS (offsets); i++)
    {
        NautilusViewCell *cell = pick_cell (self, x + offsets[i][0], y + offsets[i][1]);

        if (cell != NULL)
        {
            return cell;
        }
    }

    return NULL;
}

static void
on_touch_drag_begin (GtkGestureDrag *gesture,
                     double          x,
                     double          y,
                     gpointer        user_data)
{
    NautilusListBase *self = user_data;
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    NautilusViewCell *cell = priv->narrow ? pick_cell_near (self, x, y) : NULL;
    NautilusFile *file = cell != NULL ? get_cell_file (cell) : NULL;

    g_set_object (&priv->touch_file, file);
    graphene_point_init (&priv->drag_point, x, y);
}

static void
on_touch_long_press (GtkGestureLongPress *gesture,
                     double               x,
                     double               y,
                     gpointer             user_data)
{
    NautilusListBase *self = user_data;
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    if (priv->touch_file != NULL &&
        nautilus_list_base_drag_select_begin (self, priv->touch_file))
    {
        /* From here on the finger selects, it doesn't scroll. */
        gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    }
}

static void
on_touch_drag_update (GtkGestureDrag *gesture,
                      double          offset_x,
                      double          offset_y,
                      gpointer        user_data)
{
    NautilusListBase *self = user_data;
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    double start_x, start_y;

    if (priv->drag_base == NULL)
    {
        return;
    }

    gtk_gesture_drag_get_start_point (gesture, &start_x, &start_y);
    graphene_point_init (&priv->drag_point, start_x + offset_x, start_y + offset_y);
    drag_select_at_point (self);

    if (get_drag_scroll_speed (self) == 0.0)
    {
        stop_drag_scroll (self);
    }
    else if (priv->drag_scroll_tick_id == 0 &&
             gtk_drag_check_threshold (GTK_WIDGET (self), start_x, start_y,
                                       priv->drag_point.x, priv->drag_point.y))
    {
        priv->drag_scroll_time = gdk_frame_clock_get_frame_time (gtk_widget_get_frame_clock (GTK_WIDGET (self)));
        priv->drag_scroll_tick_id = gtk_widget_add_tick_callback (GTK_WIDGET (self), drag_scroll_tick,
                                                                  NULL, NULL);
    }
}

static void
on_touch_drag_end (GtkGestureDrag *gesture,
                   double          offset_x,
                   double          offset_y,
                   gpointer        user_data)
{
    NautilusListBase *self = user_data;
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    g_clear_object (&priv->touch_file);
    nautilus_list_base_drag_select_end (self);
}

static void
on_touch_drag_cancel (GtkGesture       *gesture,
                      GdkEventSequence *sequence,
                      gpointer          user_data)
{
    on_touch_drag_end (GTK_GESTURE_DRAG (gesture), 0, 0, user_data);
}

static void
on_item_click_pressed (GtkGestureClick *gesture,
                       gint             n_press,
                       gdouble          x,
                       gdouble          y,
                       gpointer         user_data)
{
    NautilusViewCell *cell = user_data;
    NautilusListBase *self = nautilus_view_cell_get_view (cell);

    /* In a UI interaction, assure cell is bound to a listbase. */
    g_return_if_fail (self != NULL);

    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    guint button;
    GdkModifierType modifiers;
    gboolean selection_mode;
    gboolean single_click;
    gboolean tap;
    NautilusTapAction tap_action = NAUTILUS_TAP_OPEN;

    button = gtk_gesture_single_get_current_button (GTK_GESTURE_SINGLE (gesture));
    modifiers = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (gesture));
    selection_mode = (modifiers & (GDK_CONTROL_MASK | GDK_SHIFT_MASK));

    /* There is no hover and no double tap habit on a phone, a tap opens. */
    tap = priv->narrow && is_touch_event (GTK_EVENT_CONTROLLER (gesture));
    single_click = priv->single_click_mode || tap;

    if (tap || priv->selection_mode)
    {
        tap_action = nautilus_list_base_get_tap_action (self, get_cell_file (cell));
    }

    /* Before anything else, store event state to be read by other handlers. */
    nautilus_list_base_press_file (self, get_cell_file (cell));
    priv->deny_background_click = TRUE;
    priv->toggle_on_release = (tap_action == NAUTILUS_TAP_TOGGLE &&
                               button == GDK_BUTTON_PRIMARY &&
                               !selection_mode);
    priv->ignore_release = (tap_action == NAUTILUS_TAP_NONE &&
                            button == GDK_BUTTON_PRIMARY);
    priv->activate_on_release = (single_click &&
                                 tap_action == NAUTILUS_TAP_OPEN &&
                                 button == GDK_BUTTON_PRIMARY &&
                                 n_press == 1 &&
                                 !selection_mode);

    rubberband_set_state (self, FALSE);

    if (priv->toggle_on_release || priv->ignore_release)
    {
        return;
    }

    /* It's safe to claim event sequence on press in the following cases because
     * they don't interfere with touch scrolling. */
    if (button == GDK_BUTTON_PRIMARY && n_press == 2 && !single_click)
    {
        /* If Ctrl + Shift are held, we don't want to activate selection. But
         * we still need to claim the event, otherwise GtkListBase's default
         * gesture is going to trigger activation. */
        if (!selection_mode)
        {
            nautilus_list_base_activate_selection (self, FALSE);
        }
        gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    }
    else if (button == GDK_BUTTON_PRIMARY && n_press == 2 && !priv->single_click_mode)
    {
        /* The first tap has opened the item already. Keep GtkListBase from
         * opening it again. */
        gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    }
    else if (button == GDK_BUTTON_MIDDLE && n_press == 1)
    {
        /* Anticipate selection, if necessary, to activate it. */
        select_single_item_if_not_selected (self, cell);
        nautilus_list_base_activate_selection (self, TRUE);
        gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    }
    else if (button == GDK_BUTTON_SECONDARY && n_press == 1)
    {
        open_context_menu_on_press (self, cell, x, y);
        gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    }
}

static void
on_item_click_released (GtkGestureClick *gesture,
                        gint             n_press,
                        gdouble          x,
                        gdouble          y,
                        gpointer         user_data)
{
    NautilusViewCell *cell = user_data;
    NautilusListBase *self = nautilus_view_cell_get_view (cell);

    /* In a UI interaction, assure cell is bound to a listbase. */
    g_return_if_fail (self != NULL);

    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    gboolean same_file = nautilus_list_base_release_file (self, get_cell_file (cell));

    if (priv->ignore_release)
    {
        /* GtkListBase would select this item. */
        gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    }
    else if (priv->toggle_on_release)
    {
        if (same_file)
        {
            toggle_position (self, nautilus_view_cell_get_position (cell));
        }
        /* GtkListBase would select this item only. */
        gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    }
    else if (priv->activate_on_release && same_file)
    {
        NautilusViewModel *model;
        guint i = nautilus_view_cell_get_position (cell);

        model = nautilus_list_base_get_model (self);

        /* Anticipate selection, enforcing single selection of target item. */
        gtk_selection_model_select_item (GTK_SELECTION_MODEL (model), i, TRUE);

        nautilus_list_base_activate_selection (self, FALSE);
    }

    rubberband_set_state (self, TRUE);
    priv->activate_on_release = FALSE;
    priv->deny_background_click = FALSE;
}

static void
on_item_click_stopped (GtkGestureClick *gesture,
                       gpointer         user_data)
{
    NautilusViewCell *cell = user_data;
    NautilusListBase *self = nautilus_view_cell_get_view (cell);

    /* In a UI interaction, assure cell is bound to a listbase. */
    g_return_if_fail (self != NULL);

    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    rubberband_set_state (self, TRUE);
    priv->activate_on_release = FALSE;
    priv->deny_background_click = FALSE;
}

static void
on_view_click_pressed (GtkGestureClick *gesture,
                       gint             n_press,
                       gdouble          x,
                       gdouble          y,
                       gpointer         user_data)
{
    NautilusListBase *self = user_data;
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    guint button;
    GdkModifierType modifiers;
    gboolean selection_mode;

    if (priv->deny_background_click)
    {
        /* Item was clicked. */
        gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_DENIED);
        return;
    }

    if (is_touch_event (GTK_EVENT_CONTROLLER (gesture)))
    {
        /* A finger scrolls. A long press selects several files. */
        priv->touches_background = TRUE;
        rubberband_set_state (self, FALSE);
    }

    /* We are overriding many of the gestures for the views so let's make sure to
     * grab the focus in order to make rubberbanding and background click work */
    gtk_widget_grab_focus (GTK_WIDGET (self));

    /* Don't interfere with GtkListBase default selection handling when
     * holding Ctrl and Shift. Also, don't unselect when right clicking. */
    modifiers = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (gesture));
    button = gtk_gesture_single_get_current_button (GTK_GESTURE_SINGLE (gesture));
    selection_mode = (modifiers & (GDK_CONTROL_MASK | GDK_SHIFT_MASK));
    if (!selection_mode && !priv->selection_mode && button != GDK_BUTTON_SECONDARY)
    {
        gtk_selection_model_unselect_all (GTK_SELECTION_MODEL (priv->model));
    }

    if (button == GDK_BUTTON_SECONDARY)
    {
        g_signal_emit (self, signals[POPUP_BACKGROUND_CONTEXT_MENU], 0, x, y);
    }
}

static void
on_view_click_end (GtkGesture       *gesture,
                   GdkEventSequence *sequence,
                   gpointer          user_data)
{
    NautilusListBase *self = user_data;
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    if (priv->touches_background)
    {
        priv->touches_background = FALSE;
        rubberband_set_state (self, TRUE);
    }
}

static void
on_item_longpress_pressed (GtkGestureLongPress *gesture,
                           gdouble              x,
                           gdouble              y,
                           gpointer             user_data)
{
    NautilusViewCell *cell = user_data;
    NautilusListBase *self = nautilus_view_cell_get_view (cell);

    /* In a UI interaction, assure cell is bound to a listbase. */
    g_return_if_fail (self != NULL);

    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    if (priv->narrow && can_select_many (self))
    {
        /* See on_touch_long_press() */
        return;
    }

    if (priv->narrow && !nautilus_list_base_is_available (self, get_cell_file (cell)))
    {
        gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        return;
    }

    open_context_menu_on_press (self, cell, x, y);
    gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
}

static GdkContentProvider *
on_item_drag_prepare (GtkDragSource *source,
                      double         x,
                      double         y,
                      gpointer       user_data)
{
    NautilusViewCell *cell = user_data;
    NautilusListBase *self = nautilus_view_cell_get_view (cell);

    if (self == NULL)
    {
        /* Not bound to a listbase. */
        return NULL;
    }

    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    if (priv->narrow && is_touch_event (GTK_EVENT_CONTROLLER (source)))
    {
        /* There is hardly a place to drop on, and dragging selects. */
        return NULL;
    }

    g_autoptr (GtkBitset) selection = NULL;
    g_autolist (NautilusFile) selected_files = NULL;
    g_autoslist (GFile) file_list = NULL;
    g_autoptr (GdkPaintable) paintable = NULL;
    GdkDragAction actions;
    gint scale_factor;
    GtkBitsetIter iter;
    guint i;

    if (priv->dnd_disabled)
    {
        return NULL;
    }

    /* Anticipate selection, if necessary, for dragging the clicked item. */
    select_single_item_if_not_selected (self, cell);

    selection = gtk_selection_model_get_selection (GTK_SELECTION_MODEL (priv->model));
    g_return_val_if_fail (!gtk_bitset_is_empty (selection), NULL);

    gtk_gesture_set_state (GTK_GESTURE (source), GTK_EVENT_SEQUENCE_CLAIMED);

    actions = GDK_ACTION_ALL | GDK_ACTION_ASK;

    for (gtk_bitset_iter_init_last (&iter, selection, &i);
         gtk_bitset_iter_is_valid (&iter);
         gtk_bitset_iter_previous (&iter, &i))
    {
        g_autoptr (NautilusViewItem) item = get_view_item (G_LIST_MODEL (priv->model), i);
        NautilusFile *file = nautilus_view_item_get_file (item);

        selected_files = g_list_prepend (selected_files, g_object_ref (file));

        /* Convert to GTK_TYPE_FILE_LIST, which is assumed to be a GSList<GFile>. */
        file_list = g_slist_prepend (file_list, nautilus_file_get_activation_location (file));

        if (!nautilus_file_can_delete (file))
        {
            actions &= ~GDK_ACTION_MOVE;
        }
    }

    gtk_drag_source_set_actions (source, actions);

    scale_factor = gtk_widget_get_scale_factor (GTK_WIDGET (self));
    paintable = get_paintable_for_drag_selection (selected_files,
                                                  GTK_WIDGET (self),
                                                  scale_factor);

    gtk_drag_source_set_icon (source, paintable, 0, 0);

    return gdk_content_provider_new_typed (GDK_TYPE_FILE_LIST, file_list);
}

static void
hover_timer (gpointer user_data)
{
    NautilusViewCell *cell = user_data;
    NautilusListBase *self = nautilus_view_cell_get_view (cell);
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    g_autoptr (NautilusViewItem) item = nautilus_view_cell_get_item (cell);

    priv->hover_timer_id = 0;

    if (priv->drag_item_action == 0)
    {
        /* If we aren't able to dropped don't change the location. This stops
         * drops onto themselves, and another unnecessary drops. */
        return;
    }

    NautilusFile *file = nautilus_view_item_get_file (item);

    if (file == priv->directory_as_file ||
        !nautilus_file_is_directory (file) ||
        !g_settings_get_boolean (nautilus_preferences,
                                 NAUTILUS_PREFERENCES_OPEN_FOLDER_ON_DND_HOVER))
    {
        return;
    }

    NautilusViewModel *model = nautilus_list_base_get_model (self);
    guint i = nautilus_view_cell_get_position (cell);

    gtk_selection_model_select_item (GTK_SELECTION_MODEL (model), i, TRUE);
    nautilus_list_base_activate_selection (self, FALSE);
}

static void
on_item_drag_hover_enter (GtkDropControllerMotion *controller,
                          gdouble                  x,
                          gdouble                  y,
                          gpointer                 user_data)
{
    NautilusViewCell *cell = user_data;
    NautilusListBase *self = nautilus_view_cell_get_view (cell);

    /* In a UI interaction, assure cell is bound to a listbase. */
    g_return_if_fail (self != NULL);

    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    priv->hover_start_point.x = x;
    priv->hover_start_point.y = y;
}

static void
on_item_drag_hover_leave (GtkDropControllerMotion *controller,
                          gpointer                 user_data)
{
    NautilusViewCell *cell = user_data;
    NautilusListBase *self = nautilus_view_cell_get_view (cell);

    /* In a UI interaction, assure cell is bound to a listbase. */
    g_return_if_fail (self != NULL);

    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    g_clear_handle_id (&priv->hover_timer_id, g_source_remove);
}

static void
on_item_drag_hover_motion (GtkDropControllerMotion *controller,
                           gdouble                  x,
                           gdouble                  y,
                           gpointer                 user_data)
{
    NautilusViewCell *cell = user_data;
    NautilusListBase *self = nautilus_view_cell_get_view (cell);

    /* In a UI interaction, assure cell is bound to a listbase. */
    g_return_if_fail (self != NULL);

    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    graphene_point_t start = priv->hover_start_point;

    /* This condition doubles in two roles:
     *   - If the timeout hasn't started yet, to ensure the pointer has entered
     *     deep enough into the cell before starting the timeout to switch;
     *   - If the timeout has already started, to reset it if the pointer is
     *     moving a lot.
     * Both serve to prevent accidental triggering of switch-on-hover. */
    if (gtk_drag_check_threshold (GTK_WIDGET (cell), start.x, start.y, x, y))
    {
        g_clear_handle_id (&priv->hover_timer_id, g_source_remove);
        priv->hover_timer_id = g_timeout_add_once (HOVER_TIMEOUT, hover_timer, cell);
        priv->hover_start_point.x = x;
        priv->hover_start_point.y = y;
    }
}

static GdkDragAction
get_preferred_action (NautilusFile *target_file,
                      const GValue *value)
{
    GdkDragAction action = 0;

    if (value == NULL)
    {
        action = nautilus_dnd_get_preferred_action (target_file, NULL);
    }
    else if (G_VALUE_HOLDS (value, GDK_TYPE_FILE_LIST))
    {
        GSList *source_file_list = g_value_get_boxed (value);
        if (source_file_list != NULL)
        {
            action = nautilus_dnd_get_preferred_action (target_file, source_file_list->data);
        }
        else
        {
            action = nautilus_dnd_get_preferred_action (target_file, NULL);
        }
    }
    else if (G_VALUE_HOLDS (value, G_TYPE_STRING) || G_VALUE_HOLDS (value, GDK_TYPE_TEXTURE))
    {
        action = GDK_ACTION_COPY;
    }

    return action;
}

static GdkDragAction
on_item_drag_enter (GtkDropTarget *target,
                    double         x,
                    double         y,
                    gpointer       user_data)
{
    NautilusViewCell *cell = user_data;
    NautilusListBase *self = nautilus_view_cell_get_view (cell);

    /* In a UI interaction, assure cell is bound to a listbase. */
    g_return_val_if_fail (self != NULL, GDK_ACTION_NONE);

    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    g_autoptr (NautilusViewItem) item = NULL;
    const GValue *value;
    g_autoptr (NautilusFile) dest_file = NULL;

    /* Reset action cache. */
    priv->drag_item_action = 0;

    if (priv->dnd_disabled)
    {
        gtk_drop_target_reject (target);
        return 0;
    }

    item = nautilus_view_cell_get_item (cell);
    if (item == NULL)
    {
        gtk_drop_target_reject (target);
        return 0;
    }

    dest_file = nautilus_file_ref (nautilus_view_item_get_file (item));

    if (!nautilus_file_is_archive (dest_file) && !nautilus_file_is_directory (dest_file))
    {
        gtk_drop_target_reject (target);
        return 0;
    }

    value = gtk_drop_target_get_value (target);
    priv->drag_item_action = get_preferred_action (dest_file, value);
    if (priv->drag_item_action == 0)
    {
        gtk_drop_target_reject (target);
        return 0;
    }

    nautilus_view_item_set_drag_accept (item, TRUE);
    return priv->drag_item_action;
}

static void
on_item_drag_value_notify (GObject    *object,
                           GParamSpec *pspec,
                           gpointer    user_data)
{
    GtkDropTarget *target = GTK_DROP_TARGET (object);
    NautilusViewCell *cell = user_data;
    NautilusListBase *self = nautilus_view_cell_get_view (cell);

    /* In a UI interaction, assure cell is bound to a listbase. */
    g_return_if_fail (self != NULL);

    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    const GValue *value;
    g_autoptr (NautilusViewItem) item = NULL;

    value = gtk_drop_target_get_value (target);
    if (value == NULL)
    {
        return;
    }

    item = nautilus_view_cell_get_item (cell);
    g_return_if_fail (NAUTILUS_IS_VIEW_ITEM (item));

    priv->drag_item_action = get_preferred_action (nautilus_view_item_get_file (item), value);
}

static GdkDragAction
on_item_drag_motion (GtkDropTarget *target,
                     double         x,
                     double         y,
                     gpointer       user_data)
{
    NautilusViewCell *cell = user_data;
    NautilusListBase *self = nautilus_view_cell_get_view (cell);

    /* In a UI interaction, assure cell is bound to a listbase. */
    g_return_val_if_fail (self != NULL, GDK_ACTION_NONE);

    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    /* There's a bug in GtkDropTarget where motion overrides enter
     * so until we fix that let's just return the action that we already
     * received from enter*/

    return priv->drag_item_action;
}

static void
on_item_drag_leave (GtkDropTarget *dest,
                    gpointer       user_data)
{
    NautilusViewCell *cell = user_data;
    g_autoptr (NautilusViewItem) item = nautilus_view_cell_get_item (cell);

    nautilus_view_item_set_drag_accept (item, FALSE);
}

static gboolean
on_item_drop (GtkDropTarget *target,
              const GValue  *value,
              double         x,
              double         y,
              gpointer       user_data)
{
    NautilusViewCell *cell = user_data;
    NautilusListBase *self = nautilus_view_cell_get_view (cell);

    if (self == NULL)
    {
        /* Not bound to a listbase. */
        return FALSE;
    }

    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    g_autoptr (NautilusViewItem) item = nautilus_view_cell_get_item (cell);
    GdkDragAction actions;
    g_autoptr (GFile) target_location = nautilus_file_get_location (nautilus_view_item_get_file (item));
    gboolean accepted = FALSE;

    if (priv->dnd_disabled)
    {
        return FALSE;
    }

    actions = gdk_drop_get_actions (gtk_drop_target_get_current_drop (target));

    #ifdef GDK_WINDOWING_X11
    if (GDK_IS_X11_DISPLAY (gtk_widget_get_display (GTK_WIDGET (self))))
    {
        /* Temporary workaround until the below GTK MR (or equivalend fix)
         * is merged.  Without this fix, the preferred action isn't set correctly.
         * https://gitlab.gnome.org/GNOME/gtk/-/merge_requests/4982 */
        GdkDrag *drag = gdk_drop_get_drag (gtk_drop_target_get_current_drop (target));
        actions = drag != NULL ? gdk_drag_get_selected_action (drag) : GDK_ACTION_COPY;
    }
    #endif

    /* In x11 the leave signal isn't emitted on a drop so we need to clear the timeout */
    g_clear_handle_id (&priv->hover_timer_id, g_source_remove);

    g_signal_emit (self, signals[PERFORM_DROP], 0,
                   value, actions, target_location,
                   &accepted);
    return accepted;
}

static GdkDragAction
on_view_drag_enter (GtkDropTarget *target,
                    double         x,
                    double         y,
                    gpointer       user_data)
{
    NautilusListBase *self = user_data;
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    NautilusFile *dest_file = nautilus_list_base_get_directory_as_file (self);
    const GValue *value;

    if (priv->dnd_disabled)
    {
        gtk_drop_target_reject (target);
        return 0;
    }

    value = gtk_drop_target_get_value (target);
    priv->drag_view_action = get_preferred_action (dest_file, value);
    if (priv->drag_view_action == 0)
    {
        /* Don't summarily reject because the view's location might change on
         * hover, so a DND action may become available. */
        return 0;
    }

    return priv->drag_view_action;
}

static void
on_view_drag_value_notify (GObject    *object,
                           GParamSpec *pspec,
                           gpointer    user_data)
{
    GtkDropTarget *target = GTK_DROP_TARGET (object);
    NautilusListBase *self = user_data;
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    const GValue *value;
    NautilusFile *dest_file = nautilus_list_base_get_directory_as_file (self);

    value = gtk_drop_target_get_value (target);
    if (value == NULL)
    {
        return;
    }

    priv->drag_view_action = get_preferred_action (dest_file, value);
}

static GdkDragAction
on_view_drag_motion (GtkDropTarget *target,
                     double         x,
                     double         y,
                     gpointer       user_data)
{
    NautilusListBase *self = user_data;
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    return priv->drag_view_action;
}

static gboolean
on_view_drop (GtkDropTarget *target,
              const GValue  *value,
              double         x,
              double         y,
              gpointer       user_data)
{
    NautilusListBase *self = user_data;
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    GdkDragAction actions;
    g_autoptr (GFile) target_location = NULL;
    gboolean accepted = FALSE;

    if (priv->drag_view_action == 0 || priv->dnd_disabled)
    {
        /* We didn't reject earlier because the view's location may change and,
         * as a result, a drop action might become available. */
        return FALSE;
    }

    actions = gdk_drop_get_actions (gtk_drop_target_get_current_drop (target));
    target_location = nautilus_file_get_location (priv->directory_as_file);

    #ifdef GDK_WINDOWING_X11
    if (GDK_IS_X11_DISPLAY (gtk_widget_get_display (GTK_WIDGET (self))))
    {
        /* Temporary workaround until the below GTK MR (or equivalend fix)
         * is merged.  Without this fix, the preferred action isn't set correctly.
         * https://gitlab.gnome.org/GNOME/gtk/-/merge_requests/4982 */
        GdkDrag *drag = gdk_drop_get_drag (gtk_drop_target_get_current_drop (target));
        actions = drag != NULL ? gdk_drag_get_selected_action (drag) : GDK_ACTION_COPY;
    }
    #endif

    g_signal_emit (self, signals[PERFORM_DROP], 0,
                   value, actions, target_location,
                   &accepted);
    return accepted;
}

void
setup_cell_common (GObject          *listitem,
                   NautilusViewCell *cell,
                   GtkWidget        *hover_target)
{
    GtkExpression *expression;
    GtkEventController *controller;
    GtkDropTarget *drop_target;

    expression = gtk_property_expression_new (GTK_TYPE_LIST_ITEM, NULL, "item");
    expression = gtk_property_expression_new (GTK_TYPE_TREE_LIST_ROW, expression, "item");
    gtk_expression_bind (expression, cell, "item", listitem);
    g_object_bind_property (listitem, "position", cell, "position", G_BINDING_SYNC_CREATE);
    g_object_bind_property (listitem, "selected", cell, "selected", G_BINDING_SYNC_CREATE);

    controller = GTK_EVENT_CONTROLLER (gtk_gesture_click_new ());
    gtk_widget_add_controller (GTK_WIDGET (cell), controller);
    gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_BUBBLE);
    gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (controller), 0);
    g_signal_connect (controller, "pressed", G_CALLBACK (on_item_click_pressed), cell);
    g_signal_connect (controller, "stopped", G_CALLBACK (on_item_click_stopped), cell);
    g_signal_connect (controller, "released", G_CALLBACK (on_item_click_released), cell);

    controller = GTK_EVENT_CONTROLLER (gtk_gesture_long_press_new ());
    gtk_widget_add_controller (GTK_WIDGET (cell), controller);
    gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_BUBBLE);
    gtk_gesture_single_set_touch_only (GTK_GESTURE_SINGLE (controller), TRUE);
    g_signal_connect (controller, "pressed", G_CALLBACK (on_item_longpress_pressed), cell);

    controller = GTK_EVENT_CONTROLLER (gtk_drag_source_new ());
    gtk_widget_add_controller (GTK_WIDGET (cell), controller);
    gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
    g_signal_connect (controller, "prepare", G_CALLBACK (on_item_drag_prepare), cell);

    /* TODO: Implement GDK_ACTION_ASK */
    drop_target = gtk_drop_target_new (G_TYPE_INVALID, GDK_ACTION_ALL);
    gtk_drop_target_set_preload (drop_target, TRUE);
    /* TODO: Implement GDK_TYPE_STRING */
    gtk_drop_target_set_gtypes (drop_target, (GType[3]) { GDK_TYPE_TEXTURE, GDK_TYPE_FILE_LIST, G_TYPE_STRING }, 3);
    g_signal_connect (drop_target, "enter", G_CALLBACK (on_item_drag_enter), cell);
    g_signal_connect (drop_target, "notify::value", G_CALLBACK (on_item_drag_value_notify), cell);
    g_signal_connect (drop_target, "leave", G_CALLBACK (on_item_drag_leave), cell);
    g_signal_connect (drop_target, "motion", G_CALLBACK (on_item_drag_motion), cell);
    g_signal_connect (drop_target, "drop", G_CALLBACK (on_item_drop), cell);
    gtk_widget_add_controller (GTK_WIDGET (cell), GTK_EVENT_CONTROLLER (drop_target));

    controller = gtk_drop_controller_motion_new ();
    gtk_widget_add_controller (hover_target, controller);
    g_signal_connect (controller, "enter", G_CALLBACK (on_item_drag_hover_enter), cell);
    g_signal_connect (controller, "leave", G_CALLBACK (on_item_drag_hover_leave), cell);
    g_signal_connect (controller, "motion", G_CALLBACK (on_item_drag_hover_motion), cell);
}

static void
nautilus_list_base_scroll_to_item (NautilusListBase *self,
                                   guint             position)
{
    internal_scroll_to (self, position, GTK_LIST_SCROLL_NONE, NULL);
}

typedef struct
{
    NautilusListBase *self;
    GQuark attribute_q;
} NautilusListBaseSortData;

static void
base_setup_directory (NautilusListBase  *self,
                      NautilusDirectory *directory)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    g_autoptr (NautilusFile) old_directory_as_file = g_steal_pointer (&priv->directory_as_file);

    priv->directory_as_file = nautilus_directory_get_corresponding_file (directory);

    if (old_directory_as_file != NULL && old_directory_as_file != priv->directory_as_file)
    {
        nautilus_list_base_set_selection_mode (self, FALSE);
    }

    /* Temporary workaround */
    rubberband_set_state (self, TRUE);

    /* When double clicking on an item this deny_background_click can persist
     * because the new view interrupts the gesture sequence, so lets reset it.*/
    priv->deny_background_click = FALSE;

    /* When DnD is used to navigate between directories, the normal callbacks
     * are ignored. Update DnD variables here upon navigating to a directory*/
    if (gtk_drop_target_get_current_drop (priv->view_drop_target) != NULL)
    {
        priv->drag_view_action = get_preferred_action (nautilus_list_base_get_directory_as_file (self),
                                                       gtk_drop_target_get_value (priv->view_drop_target));
        priv->drag_item_action = 0;
    }

    /* HACK: Fix for https://gitlab.gnome.org/GNOME/nautilus/-/issues/1452 */
    {
        GtkScrolledWindow *content = GTK_SCROLLED_WINDOW (priv->scrolled_window);

        /* If we load a new location while the view is still scrolling due to
         * kinetic deceleration, we get a sudden jump to the same scrolling
         * position as the previous location, as well as residual scrolling
         * movement in the new location.
         *
         * This is both undesirable and unexpected from a user POV, so we want
         * to abort deceleration when switching locations.
         *
         * However, gtk_scrolled_window_cancel_deceleration() is private. So,
         * we make use of an undocumented behavior of ::set_kinetic_scrolling(),
         * which calls ::cancel_deceleration() when set to FALSE.
         */
        gtk_scrolled_window_set_kinetic_scrolling (content, FALSE);
        gtk_scrolled_window_set_kinetic_scrolling (content, TRUE);
    }
}

static void
set_click_mode_from_settings (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    int click_policy;

    click_policy = g_settings_get_enum (nautilus_preferences,
                                        NAUTILUS_PREFERENCES_CLICK_POLICY);

    priv->single_click_mode = (click_policy == NAUTILUS_CLICK_POLICY_SINGLE);
}

static guint
get_first_selected_item (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    g_autoptr (GtkBitset) selection = gtk_selection_model_get_selection (GTK_SELECTION_MODEL (priv->model));

    return gtk_bitset_get_minimum (selection);
}

/**
 * Gets widget to point a popover to. E.g. rename popover, selection menu.
 *
 * If multiple items are selected, we pick the first one.
 *
 * (Ideally it would have been the currently focused item, if it is part of the
 * selection. Sadly, that's not currently possible, because GTK doesn't let us
 * know the focus position: https://gitlab.gnome.org/GNOME/gtk/-/issues/2891 )
 **/
GtkWidget *
nautilus_list_base_get_selected_item_ui (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    g_autoptr (NautilusViewItem) item = NULL;
    guint i = get_first_selected_item (self);

    g_return_val_if_fail (i != G_MAXUINT, NULL);

    /* Make sure the whole item is visible for the popover to point to. */
    nautilus_list_base_scroll_to_item (self, i);

    item = get_view_item (G_LIST_MODEL (priv->model), i);
    return nautilus_view_item_get_item_ui (item);
}

static NautilusViewItem *
default_get_backing_item (NautilusListBase *self)
{
    return NULL;
}

static void
default_preview_selection_event (NautilusListBase *self,
                                 GtkDirectionType  direction)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    guint i;
    gboolean rtl = (gtk_widget_get_direction (GTK_WIDGET (self)) == GTK_TEXT_DIR_RTL);

    i = get_first_selected_item (self);
    if (direction == GTK_DIR_UP ||
        direction == (rtl ? GTK_DIR_RIGHT : GTK_DIR_LEFT))
    {
        if (i == 0)
        {
            return;
        }

        i--;
    }
    else
    {
        i++;

        if (i >= g_list_model_get_n_items (G_LIST_MODEL (priv->model)))
        {
            return;
        }
    }

    nautilus_list_base_set_cursor (self, i, TRUE, TRUE);
}

static void
nautilus_list_base_dispose (GObject *object)
{
    NautilusListBase *self = NAUTILUS_LIST_BASE (object);
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    stop_drag_scroll (self);
    g_clear_pointer (&priv->drag_base, gtk_bitset_unref);
    g_clear_object (&priv->pressed_file);
    g_clear_object (&priv->touch_file);
    g_clear_object (&priv->directory_as_file);
    if (priv->model != NULL)
    {
        g_signal_handlers_disconnect_by_func (priv->model, on_model_items_changed, self);
    }
    g_clear_object (&priv->model);
    g_clear_handle_id (&priv->hover_timer_id, g_source_remove);
    g_clear_handle_id (&priv->scroll_timeout_id, g_source_remove);

    G_OBJECT_CLASS (nautilus_list_base_parent_class)->dispose (object);
}

static void
nautilus_list_base_finalize (GObject *object)
{
    G_OBJECT_CLASS (nautilus_list_base_parent_class)->finalize (object);
}

static void
on_scroll_timeout (gpointer user_data)
{
    NautilusListBase *self = user_data;
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    priv->scroll_timeout_id = 0;
    priv->amount_scrolled_for_zoom = 0;
}

/* handle Ctrl+Scroll, which will cause a zoom-in/out */
static gboolean
on_scroll (GtkEventControllerScroll *scroll,
           gdouble                   dx,
           gdouble                   dy,
           gpointer                  user_data)
{
    NautilusListBase *self = NAUTILUS_LIST_BASE (user_data);
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    GdkModifierType state;

    state = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (scroll));

    if (state & GDK_CONTROL_MASK)
    {
        if (priv->scroll_timeout_id == 0)
        {
            priv->scroll_timeout_id = g_timeout_add_once (SCROLL_TO_ZOOM_INTERVAL,
                                                          on_scroll_timeout, self);
        }

        priv->amount_scrolled_for_zoom += dy;
        if (priv->amount_scrolled_for_zoom <= -1)
        {
            gtk_widget_activate_action (GTK_WIDGET (self), "view.zoom-in", NULL);
            priv->amount_scrolled_for_zoom = 0;
        }
        else if (priv->amount_scrolled_for_zoom >= 1)
        {
            gtk_widget_activate_action (GTK_WIDGET (self), "view.zoom-out", NULL);
            priv->amount_scrolled_for_zoom = 0;
        }

        return GDK_EVENT_STOP;
    }

    return GDK_EVENT_PROPAGATE;
}

static gboolean
nautilus_list_base_focus (GtkWidget        *widget,
                          GtkDirectionType  direction)
{
    NautilusListBase *self = NAUTILUS_LIST_BASE (widget);
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    g_autoptr (GtkBitset) selection = gtk_selection_model_get_selection (GTK_SELECTION_MODEL (priv->model));
    gboolean no_selection = gtk_bitset_is_empty (selection);
    gboolean handled;

    handled = GTK_WIDGET_CLASS (nautilus_list_base_parent_class)->focus (widget, direction);

    /* With touch nobody asked for the first item to be selected when a folder
     * opens. */
    if (priv->narrow && !gtk_window_get_focus_visible (GTK_WINDOW (gtk_widget_get_root (widget))))
    {
        return handled;
    }

    if (handled && no_selection)
    {
        GtkWidget *focus_widget = gtk_root_get_focus (gtk_widget_get_root (widget));

        /* Workaround for https://gitlab.gnome.org/GNOME/nautilus/-/issues/2489
         * Also ensures an item gets selected when using <Tab> to focus the view.
         * Ideally to be fixed in GtkListBase instead. */
        if (focus_widget != NULL)
        {
            gtk_widget_activate_action (focus_widget,
                                        "listitem.select",
                                        "(bb)",
                                        FALSE, FALSE);
        }
    }

    return handled;
}

static gboolean
nautilus_list_base_grab_focus (GtkWidget *widget)
{
    /* focus the child of the scrolled window if it exists */
    NautilusListBase *self = NAUTILUS_LIST_BASE (widget);
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    GtkWidget *child = gtk_scrolled_window_get_child (GTK_SCROLLED_WINDOW (priv->scrolled_window));

    if (child != NULL)
    {
        return gtk_widget_grab_focus (child);
    }

    return GTK_WIDGET_CLASS (nautilus_list_base_parent_class)->grab_focus (widget);
}

static void
nautilus_list_base_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
    NautilusListBase *self = NAUTILUS_LIST_BASE (object);

    switch (prop_id)
    {
        case PROP_ICON_SIZE:
        {
            g_value_set_uint (value, nautilus_list_base_get_icon_size (self));
        }
        break;

        case PROP_MODEL:
        {
            g_value_set_object (value, nautilus_list_base_get_model (self));
        }
        break;

        case PROP_NARROW:
        {
            g_value_set_boolean (value, nautilus_list_base_get_narrow (self));
        }
        break;

        case PROP_SELECTION_MODE:
        {
            g_value_set_boolean (value, nautilus_list_base_get_selection_mode (self));
        }
        break;

        case PROP_SORT_STATE:
        {
            g_value_take_variant (value, nautilus_list_base_get_sort_state (self));
        }
        break;

        default:
        {
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        }
    }
}

static void
nautilus_list_base_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
    NautilusListBase *self = NAUTILUS_LIST_BASE (object);
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    switch (prop_id)
    {
        case PROP_MODEL:
        {
            NautilusViewModel *old_model = priv->model;

            if (old_model != NULL)
            {
                g_signal_handlers_disconnect_by_func (old_model, on_model_items_changed, self);
            }
            g_set_object (&priv->model, g_value_get_object (value));
            if (priv->model != NULL)
            {
                g_signal_connect_object (priv->model, "items-changed",
                                         G_CALLBACK (on_model_items_changed), self,
                                         G_CONNECT_SWAPPED);
            }
        }
        break;

        case PROP_NARROW:
        {
            nautilus_list_base_set_narrow (self, g_value_get_boolean (value));
        }
        break;

        case PROP_SELECTION_MODE:
        {
            nautilus_list_base_set_selection_mode (self, g_value_get_boolean (value));
        }
        break;

        case PROP_SORT_STATE:
        {
            nautilus_list_base_set_sort_state (self, g_value_get_variant (value));
        }
        break;

        default:
        {
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        }
    }
}

static void
nautilus_list_base_class_init (NautilusListBaseClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

    object_class->dispose = nautilus_list_base_dispose;
    object_class->finalize = nautilus_list_base_finalize;
    object_class->get_property = nautilus_list_base_get_property;
    object_class->set_property = nautilus_list_base_set_property;

    widget_class->focus = nautilus_list_base_focus;
    widget_class->grab_focus = nautilus_list_base_grab_focus;

    klass->get_backing_item = default_get_backing_item;
    klass->preview_selection_event = default_preview_selection_event;
    klass->setup_directory = base_setup_directory;

    properties[PROP_ICON_SIZE] = g_param_spec_uint ("icon-size",
                                                    "", "",
                                                    NAUTILUS_LIST_ICON_SIZE_SMALL,
                                                    NAUTILUS_GRID_ICON_SIZE_EXTRA_LARGE,
                                                    NAUTILUS_GRID_ICON_SIZE_LARGE,
                                                    G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
    properties[PROP_MODEL] = g_param_spec_object ("model", NULL, NULL,
                                                  NAUTILUS_TYPE_VIEW_MODEL,
                                                  G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    /* Whether the view is as narrow as a phone. Touch then works the way it does
     * on phones: a tap opens, a long press starts selection mode. */
    properties[PROP_NARROW] = g_param_spec_boolean ("narrow", NULL, NULL,
                                                    FALSE,
                                                    G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);
    /* Whether clicking an item adds it to the selection or removes it. */
    properties[PROP_SELECTION_MODE] = g_param_spec_boolean ("selection-mode", NULL, NULL,
                                                            FALSE,
                                                            G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);
    properties[PROP_SORT_STATE] = g_param_spec_variant ("sort-state", NULL, NULL,
                                                        G_VARIANT_TYPE ("(sb)"),
                                                        NULL,
                                                        G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);
    g_object_class_install_properties (object_class, N_PROPS, properties);

    signals[ACTIVATE_SELECTION] = g_signal_new ("activate-selection",
                                                G_TYPE_FROM_CLASS (klass),
                                                G_SIGNAL_RUN_LAST,
                                                0,
                                                NULL, NULL,
                                                g_cclosure_marshal_VOID__FLAGS,
                                                G_TYPE_NONE, 1,
                                                NAUTILUS_TYPE_OPEN_FLAGS);
    signals[PERFORM_DROP] = g_signal_new ("perform-drop",
                                          G_TYPE_FROM_CLASS (klass),
                                          G_SIGNAL_RUN_LAST,
                                          0,
                                          NULL, NULL,
                                          NULL,
                                          G_TYPE_BOOLEAN, 3,
                                          G_TYPE_VALUE, GDK_TYPE_DRAG_ACTION, G_TYPE_FILE);
    signals[POPUP_BACKGROUND_CONTEXT_MENU] = g_signal_new ("popup-background-context-menu",
                                                           G_TYPE_FROM_CLASS (klass),
                                                           G_SIGNAL_RUN_FIRST,
                                                           G_STRUCT_OFFSET (NautilusListBaseClass, popup_background_context_menu),
                                                           NULL, NULL,
                                                           NULL,
                                                           G_TYPE_NONE, 2,
                                                           G_TYPE_DOUBLE, G_TYPE_DOUBLE);
    signals[POPUP_SELECTION_CONTEXT_MENU] = g_signal_new ("popup-selection-context-menu",
                                                          G_TYPE_FROM_CLASS (klass),
                                                          G_SIGNAL_RUN_LAST,
                                                          0,
                                                          NULL, NULL,
                                                          NULL,
                                                          G_TYPE_NONE, 3,
                                                          G_TYPE_DOUBLE, G_TYPE_DOUBLE,
                                                          GTK_TYPE_WIDGET);
}

static void
nautilus_list_base_init (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    GtkEventController *controller;

    priv->scrolled_window = gtk_scrolled_window_new ();
    priv->overlay = gtk_overlay_new ();

    gtk_overlay_set_child (GTK_OVERLAY (priv->overlay), priv->scrolled_window);
    adw_bin_set_child (ADW_BIN (self), priv->overlay);

    controller = gtk_event_controller_scroll_new (GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
    gtk_widget_add_controller (priv->scrolled_window, controller);
    gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
    g_signal_connect (controller, "scroll", G_CALLBACK (on_scroll), self);

    g_signal_connect_object (nautilus_preferences,
                             "changed::" NAUTILUS_PREFERENCES_CLICK_POLICY,
                             G_CALLBACK (set_click_mode_from_settings), self,
                             G_CONNECT_SWAPPED);
    set_click_mode_from_settings (self);
}

NautilusFile *
nautilus_list_base_get_directory_as_file (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    return priv->directory_as_file;
}

NautilusViewModel *
nautilus_list_base_get_model (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    return priv->model;
}

GtkWidget *
nautilus_list_base_get_scrolled_window (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    return priv->scrolled_window;
}

void
nautilus_list_base_setup_gestures (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);
    GtkEventController *controller;
    GtkDropTarget *drop_target;

    controller = GTK_EVENT_CONTROLLER (gtk_gesture_click_new ());
    gtk_widget_add_controller (GTK_WIDGET (self), controller);
    gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (controller), 0);
    g_signal_connect (controller, "pressed",
                      G_CALLBACK (on_view_click_pressed), self);
    g_signal_connect (controller, "end", G_CALLBACK (on_view_click_end), self);

    /* These are on the view and not on the cells, because cells go away while
     * the view scrolls under the finger. A long press gesture ends as soon as the
     * finger moves, thus the second gesture in the group. */
    priv->touch_drag = gtk_gesture_drag_new ();
    gtk_gesture_single_set_touch_only (GTK_GESTURE_SINGLE (priv->touch_drag), TRUE);
    gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (priv->touch_drag), GTK_PHASE_CAPTURE);
    g_signal_connect (priv->touch_drag, "drag-begin", G_CALLBACK (on_touch_drag_begin), self);
    g_signal_connect (priv->touch_drag, "drag-update", G_CALLBACK (on_touch_drag_update), self);
    g_signal_connect (priv->touch_drag, "drag-end", G_CALLBACK (on_touch_drag_end), self);
    g_signal_connect (priv->touch_drag, "cancel", G_CALLBACK (on_touch_drag_cancel), self);
    gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (priv->touch_drag));

    priv->touch_long_press = gtk_gesture_long_press_new ();
    gtk_gesture_single_set_touch_only (GTK_GESTURE_SINGLE (priv->touch_long_press), TRUE);
    gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (priv->touch_long_press), GTK_PHASE_CAPTURE);
    g_signal_connect (priv->touch_long_press, "pressed", G_CALLBACK (on_touch_long_press), self);
    gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (priv->touch_long_press));
    gtk_gesture_group (priv->touch_drag, priv->touch_long_press);

    /* TODO: Implement GDK_ACTION_ASK */
    drop_target = gtk_drop_target_new (G_TYPE_INVALID, GDK_ACTION_ALL);
    gtk_drop_target_set_preload (drop_target, TRUE);
    /* TODO: Implement GDK_TYPE_STRING */
    gtk_drop_target_set_gtypes (drop_target, (GType[3]) { GDK_TYPE_TEXTURE, GDK_TYPE_FILE_LIST, G_TYPE_STRING }, 3);
    g_signal_connect (drop_target, "enter", G_CALLBACK (on_view_drag_enter), self);
    g_signal_connect (drop_target, "notify::value", G_CALLBACK (on_view_drag_value_notify), self);
    g_signal_connect (drop_target, "motion", G_CALLBACK (on_view_drag_motion), self);
    g_signal_connect (drop_target, "drop", G_CALLBACK (on_view_drop), self);
    gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (drop_target));
    priv->view_drop_target = drop_target;
}

gboolean
nautilus_list_base_get_narrow (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    return priv->narrow;
}

void
nautilus_list_base_set_narrow (NautilusListBase *self,
                               gboolean          narrow)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    if (priv->narrow == narrow)
    {
        return;
    }

    priv->narrow = narrow;
    if (narrow)
    {
        gtk_widget_add_css_class (GTK_WIDGET (self), "narrow");
    }
    else
    {
        gtk_widget_remove_css_class (GTK_WIDGET (self), "narrow");
    }
    g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_NARROW]);
}

gboolean
nautilus_list_base_get_selection_mode (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    return priv->selection_mode;
}

/**
 * nautilus_list_base_set_selection_mode:
 * @self: a `NautilusListBase` instance
 * @selection_mode: whether to be in selection mode
 *
 * The selection itself doesn't change.
 */
void
nautilus_list_base_set_selection_mode (NautilusListBase *self,
                                       gboolean          selection_mode)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    if (priv->selection_mode == selection_mode)
    {
        return;
    }

    priv->selection_mode = selection_mode;
    if (!selection_mode)
    {
        stop_drag_scroll (self);
        g_clear_pointer (&priv->drag_base, gtk_bitset_unref);
    }
    g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SELECTION_MODE]);
}

/**
 * nautilus_list_base_set_mode:
 * @self: a `NautilusListBase` instance
 * @mode: what the window is for
 *
 * A file chooser reacts to touch differently: see
 * nautilus_list_base_get_tap_action().
 */
void
nautilus_list_base_set_mode (NautilusListBase *self,
                             NautilusMode      mode)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    priv->mode = mode;
}

void
nautilus_list_base_disable_dnd (NautilusListBase *self)
{
    NautilusListBasePrivate *priv = nautilus_list_base_get_instance_private (self);

    priv->dnd_disabled = TRUE;
}

/**
 * nautilus_list_base_get_backing_item:
 *
 * Get a view item representing the subdirectory which, based on user action,
 * should be used in place the view directory when performing file operations
 * such as create new folders, paste from the clipboard, etc.
 *
 * If the view directory should be used, NULL is returned instead.
 *
 * Returns: (transfer full) (nullable): The subdirectory backing file operations.
 */
NautilusViewItem *
nautilus_list_base_get_backing_item (NautilusListBase *self)
{
    return NAUTILUS_LIST_BASE_CLASS (G_OBJECT_GET_CLASS (self))->get_backing_item (self);
}

NautilusViewInfo
nautilus_list_base_get_view_info (NautilusListBase *self)
{
    return NAUTILUS_LIST_BASE_CLASS (G_OBJECT_GET_CLASS (self))->get_view_info (self);
}

int
nautilus_list_base_get_zoom_level (NautilusListBase *self)
{
    return NAUTILUS_LIST_BASE_CLASS (G_OBJECT_GET_CLASS (self))->get_zoom_level (self);
}

void
nautilus_list_base_preview_selection_event (NautilusListBase *self,
                                            GtkDirectionType  direction)
{
    NAUTILUS_LIST_BASE_CLASS (G_OBJECT_GET_CLASS (self))->preview_selection_event (self, direction);
}

void
nautilus_list_base_set_zoom_level (NautilusListBase *self,
                                   int               new_zoom_level)
{
    NAUTILUS_LIST_BASE_CLASS (G_OBJECT_GET_CLASS (self))->set_zoom_level (self, new_zoom_level);
}

/* This should be called when changing view directory, but only once information
 * on the new directory file is ready, because we need it to define sorting,
 * drop action. etc. We defer on NautilusFilesView the responsibility of calling
 * this at the right time, which, at the time of writing, is the default handler
 * of the NautilusFilesView::begin-loading signal. */
void
nautilus_list_base_setup_directory (NautilusListBase  *self,
                                    NautilusDirectory *directory)
{
    NAUTILUS_LIST_BASE_CLASS (G_OBJECT_GET_CLASS (self))->setup_directory (self, directory);
}
