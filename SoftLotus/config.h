#pragma once

#define PLUG_NAME "Soft Lotus Reverb"
#define PLUG_MFR "babab"
#include "SoftLotusVersion.h"
#define PLUG_UNIQUE_ID 'Slts'
#define PLUG_MFR_ID 'BABA'
#define PLUG_URL_STR "https://github.com/yasuyuki-baba/softlotus"
#define PLUG_EMAIL_STR ""
#define PLUG_COPYRIGHT_STR "Copyright 2026 babab"
#define PLUG_CLASS_NAME SoftLotus

#define BUNDLE_NAME "SoftLotus"
#define BUNDLE_MFR "yasuyuki-baba"
#define BUNDLE_DOMAIN "io.github"
#define SHARED_RESOURCES_SUBPATH "SoftLotus"

#define PLUG_CHANNEL_IO "2-2 1-1 1-2"
#define PLUG_LATENCY 0
#define PLUG_TYPE 0
#define PLUG_DOES_MIDI_IN 0
#define PLUG_DOES_MIDI_OUT 0
#define PLUG_DOES_MPE 0
#define PLUG_DOES_STATE_CHUNKS 0
#define PLUG_HAS_UI 1
#define PLUG_WIDTH 960
#define PLUG_HEIGHT 552
#define PLUG_FPS 60
#define PLUG_SHARED_RESOURCES 0
#define PLUG_HOST_RESIZE 1
#define PLUG_MIN_WIDTH 860
#define PLUG_MIN_HEIGHT 552
#define PLUG_MAX_WIDTH 1280
#define PLUG_MAX_HEIGHT 900

#define AUV2_ENTRY SoftLotus_Entry
#define AUV2_ENTRY_STR "SoftLotus_Entry"
#define AUV2_FACTORY SoftLotus_Factory
#define AUV2_VIEW_CLASS SoftLotus_View
#define AUV2_VIEW_CLASS_STR "SoftLotus_View"

#define VST3_SUBCATEGORY "Fx|Reverb"
#define CLAP_DESCRIPTION "A deep stereo reverb with echo and modulation"
#define CLAP_FEATURES "audio-effect", "reverb", "mono", "stereo"
#define ROBOTO_FN "Roboto-Regular.ttf"
#define MPLUS_FN "MPLUS1p-Regular.ttf"

#define APP_NUM_CHANNELS 2
#define APP_N_VECTOR_WAIT 0
#define APP_MULT 1
#define APP_COPY_AUV3 0
#define APP_SIGNAL_VECTOR_SIZE 64
