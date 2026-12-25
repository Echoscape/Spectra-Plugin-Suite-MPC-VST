#include "mpc_plugin.h"
#undef MPC_PLUGIN_ENTRY
#define MPC_PLUGIN_ENTRY(C) using MpcVst3PluginClass = C;
#include "SpectraPhase.cpp"
#define MPC_VST3_NAME "Spectra Phase"
#define MPC_VST3_VENDOR "ECHOSCAPE"
#define MPC_VST3_URL "https://www.thumpermusic.us"
#define MPC_VST3_VERSION "1.2.0"
#define MPC_VST3_SUBCATEGORIES "Fx|Modulation"
#define MPC_VST3_CID (0x665A2C40, 0x4DE0337F, 0xB2894E75, 0x6BFAC40B)
#include "mpc_vst3.h"
