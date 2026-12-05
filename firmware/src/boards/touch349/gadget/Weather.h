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
  WeatherDay next[3];
};

void Weather_Begin();
WeatherNow Weather_Get();  // in the unit to show now (settings unit, or the other one in the flip half)
bool Weather_Fahrenheit();  // that unit
const char *Weather_SkyName(Sky s);  // Turkish, upper case
