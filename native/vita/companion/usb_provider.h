// Public USB subset of devnoname120/VitaCompanion 1.13's user API.
// See VitaCompanion-LICENSE. No generic file, command or input interface.
#pragma once

enum { usb_active = 1, usb_connected = 2 };
#define USB_IDLE ((int)0x80AA0002)
int vitaCompanionKernelUsbStart(void);
int vitaCompanionKernelUsbStop(void);
int vitaCompanionKernelUsbState(void);
int vitaCompanionKernelUsbRead(void *data, unsigned int size, unsigned int timeout_us);
int vitaCompanionKernelUsbWrite(const void *data, unsigned int size, unsigned int timeout_us);
