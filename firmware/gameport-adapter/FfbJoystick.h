// USB HID PID joystick with Force Feedback for the SideWinder FFB Pro.
// PID handling derived from Adapt-FFB-Joy (Tero Loimuneva et al.).
// GPL-3.0-or-later, like the rest of the GamePort adapter firmware.
#pragma once

#include "FfbDescriptor.h"
#include "Sidewinder.h"
#include <Arduino.h>
#include <HID.h>

extern "C" {
#include "ffb.h"
void FfbOnCreateNewEffect(USB_FFBReport_CreateNewEffect_Feature_Data_t *,
                          USB_FFBReport_PIDBlockLoad_Feature_Data_t *);
}

class FfbJoystick : public PluggableUSBModule {
public:
  explicit FfbJoystick(Sidewinder &joystick)
  : PluggableUSBModule(2, 1, m_epTypes), m_joystick(joystick), m_inits(joystick.initCount()) {
    m_epTypes[0] = EP_TYPE_INTERRUPT_IN;
    m_epTypes[1] = EP_TYPE_INTERRUPT_OUT;
    PluggableUSB().plug(this);
    // The host can enumerate while the joystick motors are being initialised.
    FfbSetDriver(0);
    FfbInitMidi();
    m_lastHostSeen = millis();
  }

  void update() {
    // PID output reports: one report per USB packet.
    const uint8_t out = pluggedEndpoint + 1;
    while (USB_Available(out)) {
      uint8_t data[USB_EP_SIZE];
      const int len = USB_Recv(out, data, sizeof(data));
      if (len <= 0) {
        break;
      }
      FfbOnUsbData(data, len);
      delay(1);
    }

    const bool updated = m_joystick.update();

    // The joystick stopped answering and was re-detected: it may have lost
    // power, so it needs the start-up sequence again.
    if (m_joystick.initCount() != m_inits) {
      m_inits = m_joystick.initCount();
      FfbRestart();
      m_lastHostSeen = millis();
    }

    checkHost();

    if (updated) {
      const Report report = createReport();
      noInterrupts();
      m_report = report;
      interrupts();
      // Never block: USB_Send waits up to 250 ms when the host is not polling,
      // which would delay the force feedback commands.
      if (USB_SendSpace(pluggedEndpoint) >= sizeof(report)) {
        USB_Send(pluggedEndpoint | TRANSFER_RELEASE, &report, sizeof(report));
      }
    }
  }

  /// Time without the host taking input reports before effects are stopped.
  static const uint16_t HOST_TIMEOUT_MS{250};

private:
  /// Fail-safe: if the host stops polling (game or driver gone, USB suspended
  /// or unplugged while the joystick still powers the adapter), stop every
  /// effect and re-enable the centring spring.
  void checkHost() {
    const bool alive = USBDevice.configured() && !USBDevice.isSuspended() &&
                       USB_SendSpace(pluggedEndpoint) >= sizeof(Report);
    const unsigned long now = millis();
    if (alive) {
      m_lastHostSeen = now;
    } else if (gFfbActive && now - m_lastHostSeen > HOST_TIMEOUT_MS) {
      FfbFailSafe();
    }
  }

protected:
  int getInterface(uint8_t *interfaceCount) override {
    *interfaceCount += 1;
    const struct {
      InterfaceDescriptor interface;
      HIDDescDescriptor hid;
      EndpointDescriptor in;
      EndpointDescriptor out;
    } descriptor = {
        D_INTERFACE(pluggedInterface, 2, USB_DEVICE_CLASS_HUMAN_INTERFACE, 0, 0),
        D_HIDREPORT(sizeof(FFB_HID_DESCRIPTOR)),
        D_ENDPOINT(USB_ENDPOINT_IN(pluggedEndpoint), USB_ENDPOINT_TYPE_INTERRUPT, USB_EP_SIZE, 1),
        D_ENDPOINT(USB_ENDPOINT_OUT(pluggedEndpoint + 1), USB_ENDPOINT_TYPE_INTERRUPT, USB_EP_SIZE, 1)};
    return USB_SendControl(0, &descriptor, sizeof(descriptor));
  }

  int getDescriptor(USBSetup &setup) override {
    if (setup.bmRequestType != REQUEST_DEVICETOHOST_STANDARD_INTERFACE ||
        setup.wValueH != HID_REPORT_DESCRIPTOR_TYPE || setup.wIndex != pluggedInterface) {
      return 0;
    }
    return USB_SendControl(TRANSFER_PGM, FFB_HID_DESCRIPTOR, sizeof(FFB_HID_DESCRIPTOR));
  }

  bool setup(USBSetup &setup) override {
    if (setup.wIndex != pluggedInterface) {
      return false;
    }

    if (setup.bmRequestType == REQUEST_DEVICETOHOST_CLASS_INTERFACE) {
      if (setup.bRequest != HID_GET_REPORT) {
        return true;
      }
      if (setup.wValueH == FEATURE && setup.wValueL == 6) { // PID Block Load
        USB_SendControl(0, &m_blockLoad, sizeof(m_blockLoad));
      } else if (setup.wValueH == FEATURE && setup.wValueL == 7) { // PID Pool
        USB_FFBReport_PIDPool_Feature_Data_t pool;
        FfbOnPIDPool(&pool);
        USB_SendControl(0, &pool, sizeof(pool));
      } else if (setup.wValueH == INPUT_REPORT) {
        USB_SendControl(0, &m_report, sizeof(m_report));
      } else {
        return false;
      }
      return true;
    }

    if (setup.bmRequestType == REQUEST_HOSTTODEVICE_CLASS_INTERFACE) {
      if (setup.bRequest == HID_SET_REPORT && setup.wValueH == FEATURE &&
          setup.wValueL == 5) { // Create New Effect
        USB_FFBReport_CreateNewEffect_Feature_Data_t request{};
        if (setup.wLength > sizeof(request)) {
          return false;
        }
        USB_RecvControl(&request, setup.wLength);
        if (request.effectType < 1 || request.effectType > 12) {
          m_blockLoad = {6, 0, 3, 0}; // error
        } else {
          FfbOnCreateNewEffect(&request, &m_blockLoad);
        }
      }
      return true;
    }
    return false;
  }

private:
  static const uint8_t INPUT_REPORT{1};
  static const uint8_t FEATURE{3};

  struct Report {
    uint8_t id;
    int16_t x;
    int16_t y;
    uint8_t rz;
    int8_t throttle;
    uint16_t buttons;
    uint8_t hat;
  } __attribute__((packed));

  Report createReport() const {
    const auto &state = m_joystick.getState();
    Report report;
    report.id = 1;
    report.x = int16_t(state.axes[0]) - 512;
    report.y = int16_t(state.axes[1]) - 512;
    report.rz = state.axes[2] >> 4;                    // 0..63
    report.throttle = int8_t(state.axes[3] >> 3) - 64; // -64..63
    report.buttons = state.buttons;
    report.hat = state.hat ? state.hat - 1 : 8;        // 8 = centred (null)
    return report;
  }

  Sidewinder &m_joystick;
  uint8_t m_inits;
  unsigned long m_lastHostSeen{};
  uint8_t m_epTypes[2];
  Report m_report{1, 0, 0, 0, 0, 0, 8};
  USB_FFBReport_PIDBlockLoad_Feature_Data_t m_blockLoad{};
};
