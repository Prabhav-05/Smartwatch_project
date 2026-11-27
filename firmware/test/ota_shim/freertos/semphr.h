#pragma once
#include <mutex>
#include <chrono>
typedef std::timed_mutex *SemaphoreHandle_t;
extern bool otaTestFailTake;
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new std::timed_mutex; }
inline int xSemaphoreTake(SemaphoreHandle_t mutex, unsigned ms) {
  if (otaTestFailTake) return 0;
  return mutex->try_lock_for(std::chrono::milliseconds(ms)) ? 1 : 0;
}
inline void xSemaphoreGive(SemaphoreHandle_t mutex) { mutex->unlock(); }
