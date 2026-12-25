#include "mpc_plugin.h"
#undef MPC_PLUGIN_ENTRY
#define MPC_PLUGIN_ENTRY(C) using MpcClapPluginClass = C;
#include "SpectraShape.cpp"
#define MPC_CLAP_ID "com.echoscape.spectra-shape"
#define MPC_CLAP_NAME "Spectra Shape"
#define MPC_CLAP_VENDOR "ECHOSCAPE"
#define MPC_CLAP_URL ""
#define MPC_CLAP_VERSION "1.2.0"
#define MPC_CLAP_DESCRIPTION "Spectral shaper: tilt, contrast, blur (time smear), spectral gate, tame, warp, frequency shift and brick-wall cuts."
#define MPC_CLAP_EFFECT_FEATURE CLAP_PLUGIN_FEATURE_MULTI_EFFECTS
#include "mpc_clap.h"
