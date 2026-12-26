/*
 * QEMU USB XID Devices - In2Games Gametrak
 *
 * Copyright (c) 2026 Florin9doi
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

/*
 * The Gametrak tracks two hands, each attached to a retractable string that
 * leaves the base through a small joystick. It measures the two angles (X, Y)
 * and the extracted length (Z) of both strings, and has a foot pedal.
 *
 * On Xbox it is a regular XID gamepad. Real World Golf recognizes it by
 * D-pad left and right being pressed simultaneously, which is not possible on
 * a gamepad, and then interprets the rest of the input report as follows:
 *
 *   sThumbLX             Left X
 *   sThumbLY             Left Z, inverted (maximum when retracted)
 *   sThumbRX             Right X
 *   sThumbRY             Right Z (minimum when retracted)
 *   X, Y, Black          Left Y, inverted, 12 bits
 *   White, LTrig, RTrig  Right Y, 12 bits
 *   A                    Foot pedal
 *
 * The 12 bit values are split into the low nibbles of three analog buttons,
 * least significant nibble first. The game ignores the high nibbles, but they
 * can't be 0 because XInput treats analog buttons below 0x20 as released.
 */

#include "xid.h"

/*
 * FIXME: The IDs of the Xbox version are not known, so use the ones of the
 * standard Xbox controller. Real World Golf does not check them.
 */
#define USB_VENDOR_MICROSOFT 0x045e
#define USB_PRODUCT_XBOX_CONTROLLER 0x0202

#define GAMETRAK_IN_ENDPOINT_ID 0x02
#define GAMETRAK_OUT_ENDPOINT_ID 0x02

#define USB_XID_GAMETRAK(obj) \
    OBJECT_CHECK(USBXIDGamepadState, (obj), TYPE_USB_XID_GAMETRAK)

static const USBDescStrings gametrak_desc_strings = {
    [STR_MANUFACTURER] = "In2Games Ltd.",
    [STR_PRODUCT]      = "Game-Trak",
};

static const USBDescIface desc_iface_gametrak = {
    .bInterfaceNumber = 0,
    .bNumEndpoints = 2,
    .bInterfaceClass = USB_CLASS_XID,
    .bInterfaceSubClass = 0x42,
    .bInterfaceProtocol = 0x00,
    .eps =
        (USBDescEndpoint[]){
            {
                .bEndpointAddress = USB_DIR_IN | GAMETRAK_IN_ENDPOINT_ID,
                .bmAttributes = USB_ENDPOINT_XFER_INT,
                .wMaxPacketSize = 0x20,
                .bInterval = 4,
            },
            {
                .bEndpointAddress = USB_DIR_OUT | GAMETRAK_OUT_ENDPOINT_ID,
                .bmAttributes = USB_ENDPOINT_XFER_INT,
                .wMaxPacketSize = 0x20,
                .bInterval = 4,
            },
        },
};

static const USBDescDevice desc_device_gametrak = {
    .bcdUSB = 0x0110,
    .bMaxPacketSize0 = 0x40,
    .bNumConfigurations = 1,
    .confs =
        (USBDescConfig[]){
            {
                .bNumInterfaces = 1,
                .bConfigurationValue = 1,
                .bmAttributes = USB_CFG_ATT_ONE,
                .bMaxPower = 50,
                .nif = 1,
                .ifs = &desc_iface_gametrak,
            },
        },
};

static const USBDesc desc_gametrak = {
    .id = {
        .idVendor          = USB_VENDOR_MICROSOFT,
        .idProduct         = USB_PRODUCT_XBOX_CONTROLLER,
        .bcdDevice         = 0x0100,
        .iManufacturer     = STR_MANUFACTURER,
        .iProduct          = STR_PRODUCT,
    },
    .full = &desc_device_gametrak,
    .str  = gametrak_desc_strings,
};

static const XIDDesc desc_xid_gametrak = {
    .bLength = 0x10,
    .bDescriptorType = USB_DT_XID,
    .bcdXid = 0x100,
    .bType = XID_DEVICETYPE_GAMEPAD,
    .bSubType = XID_DEVICESUBTYPE_GAMEPAD,
    .bMaxInputReportSize = 20,
    .bMaxOutputReportSize = 6,
    .wAlternateProductIds = { 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF },
};

static void gametrak_pack_12bit(uint8_t *buttons, uint16_t value)
{
    buttons[0] = 0xf0 | (value & 0xf);
    buttons[1] = 0xf0 | ((value >> 4) & 0xf);
    buttons[2] = 0xf0 | ((value >> 8) & 0xf);
}

/*
 * Each hand is mapped to a stick (X, Y) and a trigger (Z). A released trigger
 * corresponds to a fully retracted string.
 */
static void gametrak_fill_report(XIDGamepadReport *report,
                                 const ControllerState *state)
{
    const int16_t *axis = state->axis;

    report->wButtons =
        BUTTON_MASK(GAMEPAD_DPAD_LEFT) | BUTTON_MASK(GAMEPAD_DPAD_RIGHT);
    report->bAnalogButtons[GAMEPAD_A] =
        (state->buttons & CONTROLLER_BUTTON_A) ? 0xff : 0;

    report->sThumbLX = axis[CONTROLLER_AXIS_LSTICK_X];
    gametrak_pack_12bit(&report->bAnalogButtons[GAMEPAD_X],
                        MIN(0x800 - (axis[CONTROLLER_AXIS_LSTICK_Y] >> 4),
                            0xfff));
    report->sThumbLY = INT16_MAX - axis[CONTROLLER_AXIS_LTRIG] * 2;

    report->sThumbRX = axis[CONTROLLER_AXIS_RSTICK_X];
    gametrak_pack_12bit(&report->bAnalogButtons[GAMEPAD_WHITE],
                        0x800 + (axis[CONTROLLER_AXIS_RSTICK_Y] >> 4));
    report->sThumbRY = INT16_MIN + axis[CONTROLLER_AXIS_RTRIG] * 2;
}

static void gametrak_update_input(USBXIDGamepadState *s)
{
    if (xemu_input_get_test_mode()) {
        // Don't report changes if we are testing the controller while running
        return;
    }

    ControllerState *state = xemu_input_get_bound(s->device_index);
    assert(state);
    xemu_input_update_controller(state);
    gametrak_fill_report(&s->in_state, state);
}

static void usb_gametrak_handle_control(USBDevice *dev, USBPacket *p,
                                        int request, int value, int index,
                                        int length, uint8_t *data)
{
    USBXIDGamepadState *s = USB_XID_GAMETRAK(dev);

    if (request == (ClassInterfaceRequest | HID_GET_REPORT) &&
        value == 0x0100) {
        gametrak_update_input(s);
        length = MIN(length, s->in_state.bLength);
        memcpy(data, &s->in_state, length);
        p->actual_length = length;
        return;
    }

    usb_xid_handle_control(dev, p, request, value, index, length, data);
}

static void usb_gametrak_handle_data(USBDevice *dev, USBPacket *p)
{
    USBXIDGamepadState *s = USB_XID_GAMETRAK(dev);

    if (p->pid == USB_TOKEN_IN && p->ep->nr == GAMETRAK_IN_ENDPOINT_ID) {
        gametrak_update_input(s);
        usb_packet_copy(p, &s->in_state,
                        MIN(p->iov.size, s->in_state.bLength));
    } else if (p->pid == USB_TOKEN_OUT &&
               p->ep->nr == GAMETRAK_OUT_ENDPOINT_ID) {
        // There are no actuators, discard the report
        usb_packet_skip(p, p->iov.size);
    } else {
        p->status = USB_RET_STALL;
    }
}

static void usb_gametrak_realize(USBDevice *dev, Error **errp)
{
    static const ControllerState idle_state;
    USBXIDGamepadState *s = USB_XID_GAMETRAK(dev);

    usb_desc_init(dev);
    s->intr = usb_ep_get(dev, USB_TOKEN_IN, GAMETRAK_IN_ENDPOINT_ID);
    s->xid_desc = &desc_xid_gametrak;

    s->in_state.bLength = sizeof(s->in_state);
    gametrak_fill_report(&s->in_state, &idle_state);

    s->out_state.length = sizeof(s->out_state);

    memset(&s->in_state_capabilities, 0xFF, sizeof(s->in_state_capabilities));
    s->in_state_capabilities.bLength = sizeof(s->in_state_capabilities);
    s->in_state_capabilities.bReportId = 0;

    memset(&s->out_state_capabilities, 0,
           sizeof(s->out_state_capabilities));
    s->out_state_capabilities.length = sizeof(s->out_state_capabilities);
}

static const Property gametrak_properties[] = {
    DEFINE_PROP_UINT8("index", USBXIDGamepadState, device_index, 0),
};

static const VMStateDescription vmstate_usb_gametrak = {
    .name = TYPE_USB_XID_GAMETRAK,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (VMStateField[]){ VMSTATE_USB_DEVICE(dev, USBXIDGamepadState),
                                VMSTATE_END_OF_LIST() },
};

static void usb_gametrak_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    USBDeviceClass *uc = USB_DEVICE_CLASS(klass);

    uc->product_desc = "In2Games Gametrak";
    uc->usb_desc = &desc_gametrak;
    uc->realize = usb_gametrak_realize;
    uc->unrealize = usb_xbox_gamepad_unrealize;
    uc->handle_reset = usb_xid_handle_reset;
    uc->handle_control = usb_gametrak_handle_control;
    uc->handle_data = usb_gametrak_handle_data;
    uc->handle_attach = usb_desc_attach;
    set_bit(DEVICE_CATEGORY_INPUT, dc->categories);
    dc->vmsd = &vmstate_usb_gametrak;
    device_class_set_props(dc, gametrak_properties);
    dc->desc = "In2Games Gametrak";
}

static const TypeInfo usb_gametrak_info = {
    .name = TYPE_USB_XID_GAMETRAK,
    .parent = TYPE_USB_DEVICE,
    .instance_size = sizeof(USBXIDGamepadState),
    .class_init = usb_gametrak_class_init,
};

static void usb_gametrak_register_types(void)
{
    type_register_static(&usb_gametrak_info);
}

type_init(usb_gametrak_register_types)
