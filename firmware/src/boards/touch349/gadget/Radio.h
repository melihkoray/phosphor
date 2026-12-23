#pragma once

// Internet radio and beeps on the 3.49 bar: ES8311 codec + amplifier, ESP32-audioI2S for the streams (MP3/AAC),
// a small spectrum analyzer on the decoded samples, and beeps mixed into whatever plays (or played alone).
// All calls are safe from the UI loop; the stream work happens in the radio task on core 0.

#include <Arduino.h>
#include "../../../hw/i2c_bsp.h"
#include "Settings.h"
#include "SdCard.h"

enum class RadioState { Off, Connecting, Playing, Failed, Paused };  // Paused: card tracks only
enum class RadioSource : uint8_t { Stream, Card };

// amp(true/false) switches the speaker amplifier (TCA9554 EXIO7 on this board).
void Radio_Begin(I2cMasterBus *bus, void (*amp)(bool on));
bool Radio_Ready();

void Radio_Play(int station);  // index into settings::station()
void Radio_PlayUrl(const char *url);  // try a stream URL (settings page "test"), the station index stays
void Radio_Stop();
void Radio_Toggle();
RadioState Radio_State();
bool Radio_On();               // the user wants sound: playing or trying to (not paused)
int Radio_Station();           // the station playing or last played
String Radio_Title();          // "ARTIST - SONG" from the stream, empty if none yet

// The microSD card, read by the radio task (SdCard.h).
CardStatus Radio_Card();       // the last scan's result; Unknown before the first and while one runs
void Radio_CardRescan();       // mount and scan again
int Radio_TrackCount();

// Card tracks, by play-order index. All of these post to the radio task and return at once.
// -1 = the current track (after a load: the one Radio_CardPrefer named); out of range = the first. Loads the card
// when needed.
void Radio_PlayCard(int track, uint32_t start_s = 0);
// Changes with every play or stop: who stopped the radio can tell whether anything has started it since.
uint32_t Radio_Gen();
#ifdef PHOSPHOR_TEST_COMMANDS
void Radio_CardYank();  // tests only: unmounts the card under the playing track, as pulling it does
#endif
void Radio_CardPrefer(const char *path);  // the track to be current after the next load (the one played last)
void Radio_CardStep(int dir);  // +1 next, -1 back (the same track from its start when more than 3 s in); wraps
void Radio_CardPause();        // playing <-> paused; stopped or failed: play the current track
void Radio_CardShuffle(bool on);  // the current track keeps playing
bool Radio_CardShuffled();
// What Radio_Stop() stopped, again: the station, or the card track at the second it stopped.
void Radio_Resume();
RadioSource Radio_Source();    // the source playing or last played
RadioState Radio_StateOf(RadioSource s);  // Radio_State() for the current source, Off for the other
int Radio_Track();
String Radio_TrackPath();
String Radio_TrackTitle();     // the ID3 title, else the file name without extension
String Radio_TrackArtist();    // the ID3 artist, or empty
uint32_t Radio_TrackPosS();    // seconds into the track (whole seconds, from the bitrate)
uint32_t Radio_TrackLenS();    // 0 until known
String Radio_CardPath(int i);  // the i-th track's path, empty if none or while a scan runs

int Radio_Volume();            // 0..100
void Radio_SetVolume(int pct);
// Volume ramps from low to the set level over ms (alarm); 0 cancels a ramp.
void Radio_RampVolume(uint32_t ms);

// Spectrum, 14 bands, each 0..10 (log scale, auto gain).
static constexpr int RADIO_BANDS = 14;
void Radio_Levels(uint8_t out[RADIO_BANDS]);

// Beat of what plays, from the bass onsets: on = a steady beat is heard, bpm = its tempo, phase 0..1 within the
// current beat (0 = on the beat), count = beats so far, strength 0..1 = how sure the tracker is.
struct RadioBeat {
  bool on;
  float bpm;
  float phase;
  uint32_t count;
  float strength;
};
RadioBeat Radio_Beat();

// Loudness per channel 0..1 (VU needles) and ~10 ms of the wave, -100..100 (oscilloscope).
static constexpr int RADIO_TRACE = 128;
void Radio_Vu(float &left, float &right);
void Radio_Trace(int8_t out[RADIO_TRACE]);

// count beeps of hz for ms each, gap_ms apart; mixed into the radio, or played alone.
void Radio_Beep(int hz, int ms, int count = 1, int gap_ms = 120);
