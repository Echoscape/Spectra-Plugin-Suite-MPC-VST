#include "mpc_plugin.h"
#undef MPC_PLUGIN_ENTRY
#define MPC_PLUGIN_ENTRY(C) using MpcClapPluginClass = C;
#include "SpectraResynth.cpp"
#define MPC_CLAP_ID "com.echoscape.spectra-resynth"
#define MPC_CLAP_NAME "Spectra Resynth"
#define MPC_CLAP_VENDOR "ECHOSCAPE"
#define MPC_CLAP_URL ""
#define MPC_CLAP_VERSION "1.2.0"
#define MPC_CLAP_DESCRIPTION "Spectral resynthesis: XY morph between envelope/structure and whisper/robot phase, formant-preserving pitch shift, formant shift, partials filter and freeze."
#define MPC_CLAP_EFFECT_FEATURE CLAP_PLUGIN_FEATURE_MULTI_EFFECTS
#include "mpc_clap.h"
