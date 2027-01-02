// SPDX-License-Identifier: GPL-3.0-only
#pragma once
enum { USB_NOISE_FULL, USB_NOISE_MIDI, USB_NOISE_PHY, USB_NOISE_POWER, USB_NOISE_COUNT };
static unsigned usb_noise_requested, usb_noise_active;
