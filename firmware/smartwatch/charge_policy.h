#pragma once
#include <stdint.h>

// Voltage is evidence, not a charger-status pin. Evidence expires on a flat
// plateau and is cleared immediately when a previously observed USB host leaves.
class ChargeEstimate {
 public:
  static constexpr uint32_t EVIDENCE_MS = 180000;
  bool observe(int millivolts, bool usb, uint32_t now) {
    if (!initialized_) { initialized_ = true; anchorMv_ = millivolts; anchorAt_ = now; }
    if (wasUsb_ && !usb) { evidence_ = false; anchorMv_ = millivolts; anchorAt_ = now; }
    if (now - anchorAt_ >= 60000) {
      const int delta = millivolts - anchorMv_;
      if (delta >= 12) noteRise(now);
      else if (delta <= -12) evidence_ = false;
      anchorMv_ = millivolts; anchorAt_ = now;
    }
    wasUsb_ = usb;
    return charging(usb, now);
  }
  void noteRise(uint32_t now) { evidence_ = true; evidenceAt_ = now; }
  bool charging(bool usb, uint32_t now) const { return usb || (evidence_ && now - evidenceAt_ < EVIDENCE_MS); }
 private:
  bool initialized_ = false, wasUsb_ = false, evidence_ = false;
  int anchorMv_ = 0;
  uint32_t anchorAt_ = 0, evidenceAt_ = 0;
};
