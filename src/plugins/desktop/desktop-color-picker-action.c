/*
 * desktop-color-picker-action.c
 *
 * Copyright 2026 Georges Basile Stavracas Neto <georges.stavracas@gmail.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "desktop-color-picker-action.h"

#include <adwaita.h>
#include <glib/gi18n.h>

struct _DesktopColorPickerAction
{
  BsAction parent_instance;

  GdkRGBA *rgba;
  gboolean copy_to_clipboard;

  GCancellable *cancellable;
};

G_DEFINE_FINAL_TYPE (DesktopColorPickerAction, desktop_color_picker_action, BS_TYPE_ACTION)


/*
 * Auxiliary methods
 */

static void
set_color (DesktopColorPickerAction *self,
           GdkRGBA                  *rgba)
{
  g_autofree char *text = NULL;
  BsIcon *icon;

  g_assert (DESKTOP_IS_COLOR_PICKER_ACTION (self));
  g_assert (rgba != NULL);

  text = g_strdup_printf ("#%.2X%.2X%.2X",
                          (int) (rgba->red * 255),
                          (int) (rgba->green * 255),
                          (int) (rgba->blue * 255));

  icon = bs_action_get_icon (BS_ACTION (self));
  bs_icon_set_text (bs_action_get_icon (BS_ACTION (self)), text);
  bs_icon_set_background_color (icon, rgba);

  if (self->copy_to_clipboard)
    {
      GdkClipboard *clipboard = gdk_display_get_clipboard (gdk_display_get_default ());

      gdk_clipboard_set_text (clipboard, text);
    }

  g_clear_pointer (&self->rgba, gdk_rgba_free);
  self->rgba = g_steal_pointer (&rgba);
}


/*
 * Callbacks
 */

static void
on_color_picked_cb (GObject      *source_object,
                    GAsyncResult *result,
                    gpointer      user_data)
{
  DesktopColorPickerAction *self = user_data;
  g_autoptr (GdkRGBA) rgba = NULL;
  g_autoptr (GError) error = NULL;

  g_assert (DESKTOP_IS_COLOR_PICKER_ACTION (self));

  rgba = bs_desktop_controller_pick_color_finish (BS_DESKTOP_CONTROLLER (source_object), result, &error);
  if (error)
    {
      if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
        g_warning ("Error picking color: %s", error->message);
      return;
    }

  set_color (self, g_steal_pointer (&rgba));
  bs_action_changed (BS_ACTION (self));
}

static void
on_switch_row_active_changed_cb (AdwSwitchRow             *row,
                                 GParamSpec               *pspec,
                                 DesktopColorPickerAction *self)
{
  self->copy_to_clipboard = adw_switch_row_get_active (row);

  bs_action_changed (BS_ACTION (self));
}


/*
 * BsAction overrides
 */

static void
desktop_color_picker_action_handle_event (BsAction *action,
                                          BsEvent  *event)
{

  DesktopColorPickerAction *self = DESKTOP_COLOR_PICKER_ACTION (action);

  switch (bs_event_get_event_type (event))
    {
    case BS_TOUCHSCREEN_SHORT_PRESS:
    case BS_TOUCHSCREEN_LONG_PRESS:
    case BS_BUTTON_PRESS:
    case BS_DIAL_PRESS:
      {
        BsDesktopController *desktop_controller;
        BsContext *context;

        context = bs_context_get_default ();
        desktop_controller = bs_context_get_desktop_controller (context);

        bs_desktop_controller_pick_color (desktop_controller,
                                          self->cancellable,
                                          on_color_picked_cb,
                                          self);
      }
      break;

    case BS_BUTTON_RELEASE:
    case BS_DIAL_RELEASE:
    case BS_DIAL_ROTATE:
    case BS_TOUCHSCREEN_SWIPE:
    case BS_CURSOR_DOUBLE_CLICK:
      break;
    }
}

static JsonNode *
desktop_color_picker_action_serialize_settings (BsAction *action)
{
  DesktopColorPickerAction *self = DESKTOP_COLOR_PICKER_ACTION (action);
  g_autoptr (JsonBuilder) builder = NULL;

  builder = json_builder_new ();

  json_builder_begin_object (builder);

  json_builder_set_member_name (builder, "copy-to-clipboard");
  json_builder_add_boolean_value (builder, self->copy_to_clipboard);

  if (self->rgba)
    {
      g_autofree char *text = gdk_rgba_to_string (self->rgba);

      json_builder_set_member_name (builder, "last-color");
      json_builder_add_string_value (builder, text);
    }

  json_builder_end_object (builder);

  return json_builder_get_root (builder);
}

static void
desktop_color_picker_action_deserialize_settings (BsAction   *action,
                                                  JsonObject *settings)
{
  DesktopColorPickerAction *self = DESKTOP_COLOR_PICKER_ACTION (action);

  self->copy_to_clipboard = json_object_get_boolean_member_with_default (settings, "copy-to-clipboard", FALSE);

  if (json_object_has_member (settings, "last-color"))
    {
      const char *str = json_object_get_string_member (settings, "last-color");
      GdkRGBA rgba;

      if (gdk_rgba_parse (&rgba, str))
        set_color (self, gdk_rgba_copy (&rgba));
    }
}

static GtkWidget *
desktop_color_picker_action_get_preferences (BsAction *action)
{
  DesktopColorPickerAction *self = DESKTOP_COLOR_PICKER_ACTION (action);
  GtkWidget *row;

  row = adw_switch_row_new ();
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (row), _("Copy to Clipboard"));
  adw_switch_row_set_active (ADW_SWITCH_ROW (row), self->copy_to_clipboard);
  g_signal_connect (row, "notify::active", G_CALLBACK (on_switch_row_active_changed_cb), self);

  return row;
}


/*
 * GObject overrides
 */

static void
desktop_color_picker_action_dispose (GObject *object)
{
  DesktopColorPickerAction *self = DESKTOP_COLOR_PICKER_ACTION (object);

  g_cancellable_cancel (self->cancellable);

  g_clear_object (&self->cancellable);

  G_OBJECT_CLASS (desktop_color_picker_action_parent_class)->dispose (object);
}

static void
desktop_color_picker_action_class_init (DesktopColorPickerActionClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  BsActionClass *action_class = BS_ACTION_CLASS (klass);

  object_class->dispose = desktop_color_picker_action_dispose;

  action_class->handle_event = desktop_color_picker_action_handle_event;
  action_class->serialize_settings = desktop_color_picker_action_serialize_settings;
  action_class->deserialize_settings = desktop_color_picker_action_deserialize_settings;
  action_class->get_preferences = desktop_color_picker_action_get_preferences;
}

static void
desktop_color_picker_action_init (DesktopColorPickerAction *self)
{
  self->cancellable = g_cancellable_new ();

  bs_icon_set_icon_name (bs_action_get_icon (BS_ACTION (self)), "pipette-symbolic");
}

BsAction *
desktop_color_picker_action_new (void)
{
  return g_object_new (DESKTOP_TYPE_COLOR_PICKER_ACTION, NULL);
}
