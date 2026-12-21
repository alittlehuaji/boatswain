/*
 * mirabox-m18.c
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "MiraBox M18"

#include "mirabox-m18.h"

#include "bs-actionable-private.h"
#include "bs-button.h"
#include "bs-button-grid.h"
#include "bs-debug.h"
#include "bs-device-layout-builder-private.h"
#include "bs-device-region.h"
#include "bs-events-private.h"
#include "bs-renderer-private.h"

#include <glib/gi18n.h>
#include <hidapi.h>
#include <string.h>

#define MIRABOX_M18_INPUT_REPORT_SIZE 513
#define MIRABOX_M18_OUTPUT_REPORT_SIZE 1025
#define MIRABOX_M18_IMAGE_CHUNK_SIZE (MIRABOX_M18_OUTPUT_REPORT_SIZE - 1)
/* The SDK leaves the transport report ID at zero for M18. */
#define MIRABOX_M18_REPORT_ID 0x00

struct _MiraBoxM18
{
  ElgatoStreamDeck parent_instance;

  gint64 last_heartbeat_us;
};

G_DEFINE_FINAL_TYPE (MiraBoxM18, mirabox_m18, ELGATO_TYPE_STREAM_DECK)

static const guint8 m18_raw_key_codes[] = {
  0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
  0x06, 0x07, 0x08, 0x09, 0x0a,
  0x01, 0x02, 0x03, 0x04, 0x05,
  0x25, 0x30, 0x31,
};

static gboolean
m18_send_report (MiraBoxM18   *self,
                 const guint8 *payload,
                 gsize         payload_size)
{
  guint8 report[MIRABOX_M18_OUTPUT_REPORT_SIZE] = { 0 };
  hid_device *hid_device;
  int result;

  g_assert (MIRABOX_IS_M18 (self));
  g_return_val_if_fail (payload_size <= sizeof report - 1, FALSE);

  report[0] = MIRABOX_M18_REPORT_ID;
  memcpy (report + 1, payload, payload_size);

  hid_device = elgato_stream_deck_get_hid_device (ELGATO_STREAM_DECK (self));
  result = hid_write (hid_device, report, sizeof report);
  if (result != (int) sizeof report)
    {
      g_warning ("M18 HID write failed: %d", result);
      return FALSE;
    }

  return TRUE;
}

static gboolean
m18_send_command (MiraBoxM18   *self,
                  const guint8 *command,
                  gsize         command_size)
{
  return m18_send_report (self, command, command_size);
}

static gboolean
m18_send_brightness (MiraBoxM18 *self,
                     double      brightness)
{
  guint8 command[] = {
    'C', 'R', 'T', 0x00, 0x00, 'L', 'I', 'G', 0x00, 0x00,
    (guint8) CLAMP (brightness * 100.0, 0.0, 100.0),
  };

  return m18_send_command (self, command, sizeof command);
}

static gboolean
m18_send_clear_all (MiraBoxM18 *self)
{
  const guint8 command[] = {
    'C', 'R', 'T', 0x00, 0x00, 'C', 'L', 'E', 0x00, 0x00, 0x00, 0xff,
  };

  return m18_send_command (self, command, sizeof command);
}

static gboolean
m18_send_refresh (MiraBoxM18 *self)
{
  const guint8 command[] = { 'C', 'R', 'T', 0x00, 0x00, 'S', 'T', 'P' };

  return m18_send_command (self, command, sizeof command);
}

static gboolean
m18_send_heartbeat (MiraBoxM18 *self)
{
  const guint8 command[] = {
    'C', 'R', 'T', 0x00, 0x00, 'C', 'O', 'N', 'N', 'E', 'C', 'T',
  };

  return m18_send_command (self, command, sizeof command);
}

static gboolean
m18_send_disconnect (MiraBoxM18 *self)
{
  const guint8 command[] = {
    'C', 'R', 'T', 0x00, 0x00, 'C', 'L', 'E', 0x00, 0x00, 'D', 'C',
  };

  return m18_send_command (self, command, sizeof command);
}

static BsButton *
find_button (MiraBoxM18 *self,
            guint       logical_key)
{
  const char *region_id;
  guint position;
  BsButtonGrid *button_grid;
  GListModel *buttons;

  g_assert (logical_key >= 1 && logical_key <= 18);

  if (logical_key <= 15)
    {
      region_id = "image-button-grid";
      /* The hardware numbers image keys from the bottom row upwards, while
       * Boatswain lays out a grid from the top row downwards. */
      position = (2 - ((logical_key - 1) / 5)) * 5 + ((logical_key - 1) % 5);
    }
  else
    {
      region_id = "control-button-grid";
      position = logical_key - 16;
    }

  button_grid = BS_BUTTON_GRID (bs_device_get_region (BS_DEVICE (self), region_id));
  buttons = bs_button_grid_get_buttons (button_grid);

  return g_list_model_get_item (buttons, position);
}

static guint
hardware_key_from_button (BsButton *button)
{
  BsDeviceRegion *region;
  guint position;
  guint row;
  guint column;

  region = bs_button_get_region (button);
  position = bs_button_get_position (button);

  if (g_strcmp0 (bs_device_region_get_id (region), "image-button-grid") != 0)
    return 16 + position;

  row = position / 5;
  column = position % 5;
  return (2 - row) * 5 + column + 1;
}

static guint
logical_key_from_raw_code (guint8 raw_code)
{
  for (guint i = 0; i < G_N_ELEMENTS (m18_raw_key_codes); i++)
    {
      if (m18_raw_key_codes[i] == raw_code)
        return i + 1;
    }

  return 0;
}

static gboolean
mirabox_m18_read_state (ElgatoStreamDeck *stream_deck)
{
  MiraBoxM18 *self = MIRABOX_M18 (stream_deck);
  hid_device *hid_device;
  guint8 report[MIRABOX_M18_INPUT_REPORT_SIZE];
  gint64 now;
  int result;
  gsize offset = 0;

  hid_device = elgato_stream_deck_get_hid_device (stream_deck);
  result = hid_read (hid_device, report, sizeof report);

  now = g_get_monotonic_time ();
  if (now - self->last_heartbeat_us >= 10 * G_TIME_SPAN_SECOND)
    {
      m18_send_heartbeat (self);
      self->last_heartbeat_us = now;
    }

  if (result <= 0)
    return TRUE;

  /* Some HIDAPI builds expose the zero report ID, while the SDK transport
   * strips it. Accept both forms. */
  if (result >= 12 && report[0] == MIRABOX_M18_REPORT_ID && report[1] == 'A')
    offset = 1;

  if ((gsize) result < offset + 11 ||
      report[offset + 0] != 'A' ||
      report[offset + 1] != 'C' ||
      report[offset + 2] != 'K' ||
      report[offset + 5] != 'O' ||
      report[offset + 6] != 'K')
    return TRUE;

  if (report[offset + 9] == 0xff)
    return TRUE;

  if (report[offset + 10] != 0x00 && report[offset + 10] != 0x01)
    return TRUE;

  {
    guint logical_key = logical_key_from_raw_code (report[offset + 9]);
    g_autoptr (BsButton) button = NULL;
    g_autoptr (BsEvent) button_event = NULL;
    BsEventType event_type;

    if (logical_key == 0)
      return TRUE;

    button = find_button (self, logical_key);
    if (!button)
      return TRUE;

    if (bs_button_get_pressed (button) == (report[offset + 10] != 0))
      return TRUE;

    event_type = report[offset + 10] ? BS_BUTTON_PRESS : BS_BUTTON_RELEASE;
    button_event = bs_button_event_new (event_type, BS_DEVICE (self), button);
    bs_actionable_handle_event (BS_ACTIONABLE (button), button_event);
  }

  return TRUE;
}

static gboolean
mirabox_m18_set_button_texture (ElgatoStreamDeck  *stream_deck,
                                BsButton          *button,
                                GdkTexture        *texture,
                                GError           **error)
{
  MiraBoxM18 *self = MIRABOX_M18 (stream_deck);
  BsDeviceRegion *region;
  BsRenderer *renderer;
  g_autoptr (GBytes) bytes = NULL;
  gconstpointer image_data;
  gsize image_size;
  guint8 header[13];
  guint8 report[MIRABOX_M18_OUTPUT_REPORT_SIZE];
  gsize offset;
  guint key;
  hid_device *hid_device;

  region = bs_button_get_region (button);
  if (g_strcmp0 (bs_device_region_get_id (region), "image-button-grid") != 0)
    return TRUE;

  renderer = bs_device_region_get_renderer (region);
  bytes = bs_renderer_convert_texture (renderer, texture, error);
  if (!bytes)
    return FALSE;

  image_data = g_bytes_get_data (bytes, &image_size);
  if (image_size > G_MAXUINT32)
    {
      g_set_error_literal (error,
                           G_IO_ERROR,
                           G_IO_ERROR_INVALID_DATA,
                           "M18 key image is too large");
      return FALSE;
    }

  key = hardware_key_from_button (button);
  header[0] = 'C';
  header[1] = 'R';
  header[2] = 'T';
  header[3] = 0x00;
  header[4] = 0x00;
  header[5] = 'B';
  header[6] = 'A';
  header[7] = 'T';
  header[8] = (image_size >> 24) & 0xff;
  header[9] = (image_size >> 16) & 0xff;
  header[10] = (image_size >> 8) & 0xff;
  header[11] = image_size & 0xff;
  header[12] = key;

  memset (report, 0, sizeof report);
  report[0] = MIRABOX_M18_REPORT_ID;
  memcpy (report + 1, header, sizeof header);

  hid_device = elgato_stream_deck_get_hid_device (stream_deck);
  if (hid_write (hid_device, report, sizeof report) != (int) sizeof report)
    {
      g_set_error_literal (error,
                           G_IO_ERROR,
                           G_IO_ERROR_FAILED,
                           "Failed to send M18 key image header");
      return FALSE;
    }

  for (offset = 0; offset < image_size; offset += MIRABOX_M18_IMAGE_CHUNK_SIZE)
    {
      gsize chunk_size = MIN (image_size - offset, MIRABOX_M18_IMAGE_CHUNK_SIZE);

      memset (report, 0, sizeof report);
      report[0] = MIRABOX_M18_REPORT_ID;
      memcpy (report + 1, (const guint8 *) image_data + offset, chunk_size);

      if (hid_write (hid_device, report, sizeof report) != (int) sizeof report)
        {
          g_set_error_literal (error,
                               G_IO_ERROR,
                               G_IO_ERROR_FAILED,
                               "Failed to send M18 key image data");
          return FALSE;
        }
    }

  return m18_send_refresh (self);
}

static void
mirabox_m18_set_brightness (ElgatoStreamDeck *stream_deck,
                            double            brightness)
{
  m18_send_brightness (MIRABOX_M18 (stream_deck), brightness);
}

static void
mirabox_m18_load (BsDevice *device)
{
  MiraBoxM18 *self = MIRABOX_M18 (device);

  m18_send_command (self,
                    (const guint8[]) { 'C', 'R', 'T', 0x00, 0x00, 'D', 'I', 'S' },
                    8);
  bs_device_set_brightness (device, 1.0);
  m18_send_clear_all (self);
  self->last_heartbeat_us = g_get_monotonic_time ();

  BS_DEVICE_CLASS (mirabox_m18_parent_class)->load (device);
  m18_send_refresh (self);
}

static void
mirabox_m18_reset (BsDevice *device)
{
  m18_send_disconnect (MIRABOX_M18 (device));
}

static GListModel *
mirabox_m18_create_layout (BsDevice *device)
{
  g_autoptr (BsDeviceLayoutBuilder) layout_builder = NULL;
  const BsImageInfo image_info = {
    .width = 64,
    .height = 64,
    .format = BS_IMAGE_FORMAT_JPEG,
    .flags = BS_RENDERER_FLAG_NONE,
  };

  layout_builder = bs_device_layout_builder_new (device);

  bs_device_layout_builder_add_button_grid (layout_builder,
                                            "image-button-grid",
                                            &image_info,
                                            15,
                                            5,
                                            0,
                                            0,
                                            1,
                                            1);
  bs_device_layout_builder_add_button_grid (layout_builder,
                                            "control-button-grid",
                                            &image_info,
                                            3,
                                            3,
                                            0,
                                            1,
                                            1,
                                            1);

  return bs_device_layout_builder_build (layout_builder);
}

static const char *
mirabox_m18_get_name (BsDevice *device)
{
  (void) device;
  return _("MiraBox M18");
}

static char *
mirabox_m18_get_firmware_version (ElgatoStreamDeck *stream_deck)
{
  guint8 report[MIRABOX_M18_INPUT_REPORT_SIZE] = { 0 };
  hid_device *hid_device;
  int result;

  hid_device = elgato_stream_deck_get_hid_device (stream_deck);
  report[0] = MIRABOX_M18_REPORT_ID;
  result = hid_get_input_report (hid_device, report, sizeof report);

  if (result > 0)
    {
      for (int i = 0; i + 3 < result; i++)
        {
          int end;

          if (report[i] != 'V')
            continue;

          end = i;
          while (end < result && report[end] >= 0x20 && report[end] <= 0x7e)
            end++;

          if (end - i >= 3)
            return g_strndup ((const char *) report + i, end - i);
        }
    }

  return g_strdup ("M18");
}

static char *
mirabox_m18_get_serial_number (ElgatoStreamDeck *stream_deck)
{
  wchar_t serial[128] = { 0 };
  hid_device *hid_device;

  hid_device = elgato_stream_deck_get_hid_device (stream_deck);
  if (hid_get_serial_number_string (hid_device, serial, G_N_ELEMENTS (serial)) < 0)
    return g_strdup ("M18-unknown");

  return g_strdup_printf ("%ls", serial);
}

static void
mirabox_m18_class_init (MiraBoxM18Class *klass)
{
  BsDeviceClass *device_class = BS_DEVICE_CLASS (klass);
  ElgatoStreamDeckClass *stream_deck_class = ELGATO_STREAM_DECK_CLASS (klass);

  device_class->create_layout = mirabox_m18_create_layout;
  device_class->get_name = mirabox_m18_get_name;
  device_class->load = mirabox_m18_load;
  device_class->reset = mirabox_m18_reset;

  stream_deck_class->get_serial_number = mirabox_m18_get_serial_number;
  stream_deck_class->get_firmware_version = mirabox_m18_get_firmware_version;
  stream_deck_class->read_state = mirabox_m18_read_state;
  stream_deck_class->set_brightness = mirabox_m18_set_brightness;
  stream_deck_class->set_button_texture = mirabox_m18_set_button_texture;
}

static void
mirabox_m18_init (MiraBoxM18 *self)
{
  (void) self;
}
