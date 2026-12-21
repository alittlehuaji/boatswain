/*
 * mirabox-m18.h
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "../elgato/elgato-stream-deck.h"

G_BEGIN_DECLS

#define MIRABOX_TYPE_M18 (mirabox_m18_get_type())
G_DECLARE_FINAL_TYPE (MiraBoxM18, mirabox_m18, MIRABOX, M18, ElgatoStreamDeck)

G_END_DECLS
