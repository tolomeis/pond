/**
 * @file usb_unused_classes.cpp
 * @brief Keeps the USB features that Pond doesn't use out of the firmware. Saves about 15 KB of RAM.
 *
 * Pond is a USB MIDI device with a serial port. The TinyUSB library that comes with Arduino is built with
 * more device classes: network, disk, and firmware update (DFU). Their buffers take RAM even if they are
 * never used, because TinyUSB's core calls each of them by name.
 *
 * The linker only takes a file from a library to find a function it is missing. Since these are
 * already here, it leaves out the originals, together with their buffers.
 *
 * An `open` that returns 0 tells TinyUSB "this interface is not mine", so the others are never reached.
 * To use one of these classes in the future, delete its block.
 */

#include <tusb.h>

extern "C" {

// Network adapter
void netd_init(void) {}
bool netd_deinit(void) { return true; }
void netd_reset(uint8_t) {}
uint16_t netd_open(uint8_t, tusb_desc_interface_t const*, uint16_t) { return 0; }
bool netd_control_xfer_cb(uint8_t, uint8_t, tusb_control_request_t const*) { return false; }
bool netd_xfer_cb(uint8_t, uint8_t, xfer_result_t, uint32_t) { return false; }

// Disk
void mscd_init(void) {}
bool mscd_deinit(void) { return true; }
void mscd_reset(uint8_t) {}
uint16_t mscd_open(uint8_t, tusb_desc_interface_t const*, uint16_t) { return 0; }
bool mscd_control_xfer_cb(uint8_t, uint8_t, tusb_control_request_t const*) { return false; }
bool mscd_xfer_cb(uint8_t, uint8_t, xfer_result_t, uint32_t) { return false; }

// Firmware update. Not the one `make upload` uses: that is in the chip's ROM
void dfu_moded_init(void) {}
bool dfu_moded_deinit(void) { return true; }
void dfu_moded_reset(uint8_t) {}
uint16_t dfu_moded_open(uint8_t, tusb_desc_interface_t const*, uint16_t) { return 0; }
bool dfu_moded_control_xfer_cb(uint8_t, uint8_t, tusb_control_request_t const*) { return false; }

} // extern "C"
