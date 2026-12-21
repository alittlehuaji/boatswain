/*
 * mirabox.c
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "bs-device-provider-private.h"
#include "mirabox-device-provider.h"

G_MODULE_EXPORT void
mirabox_plugin_register_types (PeasObjectModule *module)
{
  if (bs_is_emulating_devices ())
    return;

  peas_object_module_register_extension_type (module,
                                              BS_TYPE_DEVICE_PROVIDER,
                                              MIRABOX_TYPE_DEVICE_PROVIDER);
}
