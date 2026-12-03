#pragma once
#include "Arduino.h"

// Radio Station Structure
typedef struct {
    const char* name;
    const char* url;
} RadioStation;

// Radio Stations List 
const RadioStation radioStations[] = {
    {"BassDrive", "https://kilohertz021.org/bassdrive-stream"},
    {"Radio Twente Gold", "https://kilohertz021.org/twentegold-stream"},
    {"Groove Salad", "https://ice5.somafm.com/groovesalad-128-mp3"},
    {"Groove Salad Alt", "https://ice2.somafm.com/groovesalad-128-mp3"}
};

// Number of radio stations
const int RADIO_STATION_COUNT = sizeof(radioStations) / sizeof(RadioStation);