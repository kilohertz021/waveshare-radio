#pragma once
#include "Arduino.h"
#include "RadioStations.h"

// Reduce max files to handle to save memory
#define MAX_MP3_FILES 50  // Reduced from 100

// Player mode
typedef enum {
    MODE_MUSIC_PLAYER = 0,
    MODE_WEB_RADIO = 1
} PlayerMode;

// Function to initialize the audio player
bool AudioPlayer_Init();

// Audio task function (runs on Core 1)
void AudioPlayer_Task(void *parameter);

// Mode control
void AudioPlayer_SetMode(PlayerMode mode);
PlayerMode AudioPlayer_GetMode();

// Playback control
bool AudioPlayer_Play();
void AudioPlayer_Stop();
bool AudioPlayer_TogglePlayPause();
bool AudioPlayer_Next();
bool AudioPlayer_Previous();

// Specific playback commands
bool AudioPlayer_PlayTrack(int index);
bool AudioPlayer_PlayStation(int index);

// Audio file management
int AudioPlayer_ScanMP3Files();

// Status functions
bool AudioPlayer_IsPlaying();
bool AudioPlayer_IsPlaybackRequested();

// Exclusive external source: ordinary Play/Stop commands relinquish this lease.
uint32_t AudioPlayer_GetControlRevision();
uint32_t AudioPlayer_BeginExternalMp3(uint32_t expectedControlRevision);
bool AudioPlayer_HasExternalSource(uint32_t lease);
size_t AudioPlayer_FeedExternalMp3(uint32_t lease, const uint8_t *data, size_t size);
void AudioPlayer_EndExternalMp3(uint32_t lease);
uint32_t AudioPlayer_BeginExternalPcm(uint32_t expectedControlRevision,uint32_t sampleRate);
size_t AudioPlayer_FeedExternalPcm(uint32_t lease,const uint8_t *data,size_t size);
// Current input queue and cumulative discarded PCM bytes (reset on new source).
void AudioPlayer_GetPcmStats(uint32_t &queuedBytes,uint64_t &droppedBytes);
uint32_t AudioPlayer_GetTotalDuration();
uint32_t AudioPlayer_GetElapsedTime();
float AudioPlayer_GetProgress();
int AudioPlayer_GetFileCount();
const char* AudioPlayer_GetCurrentName();
const char* AudioPlayer_GetFileName(int index);
const char* AudioPlayer_GetStationName(int index);
int AudioPlayer_GetCurrentTrackIndex();
int AudioPlayer_GetCurrentStationIndex();

// Selection functions
bool AudioPlayer_SetTrack(int index);
bool AudioPlayer_SetStation(int index);

// Volume control functions
void AudioPlayer_SetVolume(uint8_t volume);
uint8_t AudioPlayer_GetVolume();

// Buffer status (for streaming/radio)
int AudioPlayer_GetBufferFillPercent();

// Get bitrate in kbps
uint32_t AudioPlayer_GetBitRate();
