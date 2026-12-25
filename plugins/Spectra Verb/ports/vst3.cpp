#include "mpc_plugin.h"
#undef MPC_PLUGIN_ENTRY
#define MPC_PLUGIN_ENTRY(C) using MpcVst3PluginClass = C;
#include "SpectraVerb.cpp"
#define MPC_VST3_NAME "Spectra Verb"
#define MPC_VST3_VENDOR "ECHOSCAPE"
#define MPC_VST3_URL "https://www.thumpermusic.us"
#define MPC_VST3_VERSION "1.2.0"
#define MPC_VST3_SUBCATEGORIES "Fx|Reverb"
#define MPC_VST3_CID (0xE7DBCF41, 0x5288EDCF, 0x6D3C2F2D, 0xB4298B21)
#include "mpc_vst3.h"
