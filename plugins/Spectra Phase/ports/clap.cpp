#include "mpc_plugin.h"
#undef MPC_PLUGIN_ENTRY
#define MPC_PLUGIN_ENTRY(C) using MpcClapPluginClass = C;
#include "SpectraPhase.cpp"
#define MPC_CLAP_ID "com.echoscape.spectra-phase"
#define MPC_CLAP_NAME "Spectra Phase"
#define MPC_CLAP_VENDOR "ECHOSCAPE"
#define MPC_CLAP_URL ""
#define MPC_CLAP_VERSION "1.2.0"
#define MPC_CLAP_DESCRIPTION "Frequency-domain phaser: a comb of notches in octave spacing that rises or falls forever (barber-pole) or sweeps, synced to tempo, with stereo spread and phase smear."
#define MPC_CLAP_EFFECT_FEATURE CLAP_PLUGIN_FEATURE_PHASER
#include "mpc_clap.h"
