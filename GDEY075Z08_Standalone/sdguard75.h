#pragma once
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

// ---------------------------------------------------------------- 卡锁
// 卡只有一条 SPI 通道：web 任务（缩略图 / 枚举 / 上传 / 删除）和 appTask（出图、配置、日志）
// 同时 open/read 会把彼此的数据读乱。症状就是"换图偶尔读不出 → 最后出没有图片页"。
// 所有碰 SD 的地方都套一层递归锁；出图读一张 385 KB 最多几秒，等它比读坏重试划算。
inline SemaphoreHandle_t gSdMux = nullptr;
static void sdMuxInit()
{
  if (!gSdMux) gSdMux = xSemaphoreCreateRecursiveMutex();
}
struct SdGuard {
  bool held;
  explicit SdGuard(uint32_t ms = 20000) {
    held = (gSdMux && xSemaphoreTakeRecursive(gSdMux, pdMS_TO_TICKS(ms)) == pdTRUE);
  }
  SdGuard(const SdGuard&) = delete;
  SdGuard& operator=(const SdGuard&) = delete;
  void release() {
    if (held) { xSemaphoreGiveRecursive(gSdMux); held = false; }
  }
  ~SdGuard() { release(); }
};
