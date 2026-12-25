#pragma once
#include <Arduino.h>

// Reserve internal RAM for BLE and DMA. The touch349 has 8 MB of PSRAM.
template<typename Array>
static Array &sceneBuffer()
{
  void *memory = ps_calloc(1, sizeof(Array));
  if (!memory) abort();
  return *static_cast<Array *>(memory);
}
