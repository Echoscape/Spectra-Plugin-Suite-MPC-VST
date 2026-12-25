#include "mpc_plugin.h"
#undef MPC_PLUGIN_ENTRY
#define MPC_PLUGIN_ENTRY(C) using MpcVst3PluginClass = C;
#include "SpectraResynth.cpp"
#define MPC_VST3_NAME "Spectra Resynth"
#define MPC_VST3_VENDOR "ECHOSCAPE"
#define MPC_VST3_URL "https://www.thumpermusic.us"
#define MPC_VST3_VERSION "1.2.0"
#define MPC_VST3_SUBCATEGORIES "Fx"
#define MPC_VST3_CID (0x303AE481, 0xA43A78E9, 0x65C93D03, 0xEFFDD645)
#include "mpc_vst3.h"
