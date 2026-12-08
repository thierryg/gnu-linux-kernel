/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * sdkhid_desc.h - HID report descriptor of the "SDK macro pad" (1209:0005),
 * shared by the uhid emulator and the f_hid gadget setup (written as a
 * binary file into the gadget's report_desc attribute).
 * The dial's Logical Minimum (0) at offset 32 is a deliberate device bug
 * that the sdkhid driver fixes in report_fixup().
 */
#ifndef SDKHID_DESC_H
#define SDKHID_DESC_H

static const unsigned char sdkhid_rdesc[] = {
	0x05, 0x01,		/* Usage Page (Generic Desktop)         0 */
	0x09, 0x07,		/* Usage (Keypad)                       2 */
	0xa1, 0x01,		/* Collection (Application)             4 */
	0x85, 0x01,		/*  Report ID (1): buttons + dial       6 */
	0x05, 0x09,		/*  Usage Page (Button)                 8 */
	0x19, 0x01,		/*  Usage Minimum (1)                  10 */
	0x29, 0x04,		/*  Usage Maximum (4)                  12 */
	0x15, 0x00,		/*  Logical Minimum (0)                14 */
	0x25, 0x01,		/*  Logical Maximum (1)                16 */
	0x75, 0x01,		/*  Report Size (1)                    18 */
	0x95, 0x04,		/*  Report Count (4)                   20 */
	0x81, 0x02,		/*  Input (Data,Var,Abs)               22 */
	0x95, 0x04,		/*  Report Count (4)                   24 */
	0x81, 0x03,		/*  Input (Const): padding             26 */
	0x05, 0x01,		/*  Usage Page (Generic Desktop)       28 */
	0x09, 0x37,		/*  Usage (Dial)                       30 */
	0x15, 0x00,		/*  Logical Minimum (0) <- BUG: -127   32 */
	0x25, 0x7f,		/*  Logical Maximum (127)              34 */
	0x75, 0x08,		/*  Report Size (8)                    36 */
	0x95, 0x01,		/*  Report Count (1)                   38 */
	0x81, 0x06,		/*  Input (Data,Var,Rel)               40 */
	0x85, 0x02,		/*  Report ID (2): LEDs                42 */
	0x06, 0x00, 0xff,	/*  Usage Page (Vendor 0xff00)         44 */
	0x09, 0x01,		/*  Usage (1)                          47 */
	0x15, 0x00,		/*  Logical Minimum (0)                49 */
	0x26, 0xff, 0x00,	/*  Logical Maximum (255)              51 */
	0x91, 0x02,		/*  Output (Data,Var,Abs): 1 byte      54 */
	0x85, 0x03,		/*  Report ID (3): mode                56 */
	0x09, 0x02,		/*  Usage (2)                          58 */
	0xb1, 0x02,		/*  Feature (Data,Var,Abs): 1 byte     60 */
	0x85, 0x04,		/*  Report ID (4): sensor              62 */
	0x09, 0x03,		/*  Usage (3)                          64 */
	0x27, 0xff, 0xff, 0x00, 0x00, /* Logical Maximum (65535)   66 */
	0x75, 0x10,		/*  Report Size (16)                   71 */
	0x95, 0x02,		/*  Report Count (2)                   73 */
	0x81, 0x02,		/*  Input (Data,Var,Abs): 2 x u16      75 */
	0xc0,			/* End Collection                      77 */
};

#endif
