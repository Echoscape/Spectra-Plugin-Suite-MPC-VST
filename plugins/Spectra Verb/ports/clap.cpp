#include "mpc_plugin.h"
#undef MPC_PLUGIN_ENTRY
#define MPC_PLUGIN_ENTRY(C) using MpcClapPluginClass = C;
#include "SpectraVerb.cpp"
#define MPC_CLAP_ID "com.echoscape.spectra-verb"
#define MPC_CLAP_NAME "Spectra Verb"
#define MPC_CLAP_VENDOR "ECHOSCAPE"
#define MPC_CLAP_URL ""
#define MPC_CLAP_VERSION "1.2.0"
#define MPC_CLAP_DESCRIPTION "Spectral reverb: per-frequency decay with damping, bloom, octave/fifth shimmer, freeze, tone, width and ducking."
#define MPC_CLAP_EFFECT_FEATURE CLAP_PLUGIN_FEATURE_REVERB
#include "mpc_clap.h"
