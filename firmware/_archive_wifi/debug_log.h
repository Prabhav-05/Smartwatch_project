#pragma once
#include <Arduino.h>

// #region agent log
static inline void agentDbg(const char* hypothesisId, const char* location,
                            const char* message, const char* dataJson) {
  // Serial.printf(
  //     "{\"sessionId\":\"12f26f\",\"hypothesisId\":\"%s\",\"location\":\"%s\","
  //     "\"message\":\"%s\",\"data\":%s,\"timestamp\":%lu}\n",
  //     hypothesisId, location, message, dataJson ? dataJson : "{}", millis());
}
// #endregion
