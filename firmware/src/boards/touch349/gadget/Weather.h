#pragma once

// Istanbul weather from Open-Meteo (no key), fetched in a background task every 20 minutes.

#include <Arduino.h>

enum class Sky { Unknown, Clear, PartCloud, Cloud, Fog, Drizzle, Rain, Shower, Snow, Storm };

struct WeatherDay {
  int weekday = -1;  // 0 = Sunday
  int t_max = 0;
  int t_min = 0;
  int rain = -1;  // chance of precipitation in %, -1 = not known
  Sky sky = Sky::Unknown;
};

struct WeatherNow {
  bool valid = false;
  uint32_t fetched_ms = 0;
  int temp = 0;
  int humidity = 0;
  int wind = 0;  // km/h, mph when fahr
  bool fahr = false;  // temperatures in °F (and wind in mph): the unit on screen right now
  bool day = true;
  Sky sky = Sky::Unknown;
  float pressure = 0;  // sea-level pressure in hPa, 0 = not known (Weather_PressureText gives it in the unit on screen)
  int8_t trend = 0;    // over the last 3 hours: -2 falling fast (3.5 hPa+), -1 falling (1.5+), 0 steady, 1 rising, 2 rising fast
  WeatherDay next[3];
};

void Weather_Begin();
WeatherNow Weather_Get();  // in the unit to show now (settings unit, or the other one in the flip half)
bool Weather_Fahrenheit();  // that unit
const char *Weather_SkyName(Sky s);
String Weather_PressureText(const WeatherNow &w);  // "1013" (hPa), or "29.92" (inHg) while °F is on screen  // Turkish, upper case
