#include "mpc_plugin.h"
#undef MPC_PLUGIN_ENTRY
#define MPC_PLUGIN_ENTRY(C) using MpcVst3PluginClass = C;
#include "SpectraShape.cpp"
#define MPC_VST3_NAME "Spectra Shape"
#define MPC_VST3_VENDOR "ECHOSCAPE"
#define MPC_VST3_URL "https://www.thumpermusic.us"
#define MPC_VST3_VERSION "1.2.0"
#define MPC_VST3_SUBCATEGORIES "Fx"
#define MPC_VST3_CID (0xABF7F944, 0x4F77F178, 0xCEC8AC76, 0x833F1447)
#include "mpc_vst3.h"
