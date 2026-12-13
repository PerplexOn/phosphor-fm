/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM for the M-VAVE FM-1: the platform unit (from PlayLoop FM). The hardware layer is header-only (felucca-bsp, MPL-2.0);
 * the app (the app directory's .c files) is compiled as units of its own and linked with this.
 * Build options as Felucca's felucca.c and PlayLoop FM. */
#ifndef FELUCCA_ID
#define FELUCCA_ID "FM-1_970"   /* the package identity the installer sees (== the .fwsc marker): MODEL_NUMBER */
#endif
#define FELUCCA_FLASH 1              /* the flash driver (the update writes with it) */
#define FELUCCA_OTA 1                /* the M-UPGRADE update entry: the installer can replace Phosphor FM (back to stock) */
#define FELUCCA_CDC 0                /* no serial console */
#ifndef FELUCCA_UAC
#define FELUCCA_UAC 1                /* USB audio in on the computer: what the FM-1 plays (the input, monitored) */
#endif
#define FELUCCA_UAC_OUT 1            /* USB audio out: the computer plays into the FM-1, the picture listens */
#define FELUCCA_UAC_48K 0
#define FELUCCA_UAC_MIDI_LAST 1      /* audio control, audio streaming, MIDI last: iOS and macOS see both (PlayLoop FM) */
#define FELUCCA_USB_PRODUCT "PHOSPHOR FM"
#define FELUCCA_UAC_RING_ATTR __attribute__((section(".pool"), aligned(4)))
#define FELUCCA_USB_HOST 1           /* ARP: the port hosts a class-compliant audio interface (murmur's patch) */
#define FELUCCA_UAC_STEMS 0
#define FELUCCA_MIRROR 1             /* the screen on another device: SysEx behind the music (fm1_mirror.h) */
#define MRQ 2048u                    /* its ring, bytes (a power of two) */
#define FM1_CRASH_CTX_N 1u
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#define HALF_FRAMES 128u             /* I2S half buffer: 2.9 ms (usb.c sizes its audio ring by it) */

#include <stdint.h>
#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_irq.h"
#include "fm1_guard.h"
#include "fm1_input.h"
#include "fm1_timer.h"
#include "fm1_audio.h"
#include "fm1_adc.h"
#include "fm1_lcd_hw.h"
#include "fm1_flash.h"
#include "../bsp/chip/libc.c"
#include "../bsp/chip/usb.c"
#include "../bsp/chip/ota.c"

#include "pf_app.h"
#include "pf_synth.h"
#include "pl_gfx.h"
#include "pl_port.h"
#include "pl_math.h"
#include "fm1_mirror.h"

extern uint32_t _data_start[], _data_end[], _data_load[], _bss_start[], _bss_end[];
extern uint32_t _pool_start[], _pool_end[], _rt_start[], _rt_end[], _rt_load[];

#include "fm1_main.c"
