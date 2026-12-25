// mpc_clap.h - runs an MPC Plugin SDK plugin (mpc::Plugin) as a CLAP plugin on desktop hosts.
//
// SPDX-License-Identifier: MIT    (c) 2026 ECHOSCAPE
//
// The plugin's own code is unchanged: this file plays the part of the VST2 host that the SDK framework talks to.
//  * Parameters: one CLAP param per SDK param (id = index, plain values), plus a "Preset" selector (id kPresetParamId)
//    that loads the plugin's built-in programs (only when it has some).
//  * Presets: the built-in programs are also offered through CLAP preset discovery (location kind PLUGIN), so hosts
//    with a preset browser (e.g. Bitwig) list them, and through clap.preset-load.
//  * State: the SDK's own state chunk, prefixed with the selected preset.
//  * Transport: the host's tempo / position / play state are handed to the plugin as the VST2 time info it expects.
//  * Audio: one stereo input and one stereo output (effects) or a stereo output (instruments). Note events become MIDI.
//  * No custom GUI: hosts show their own controls for the parameters.
//
// Use: in one .cpp, include mpc_plugin.h, then
//        #undef MPC_PLUGIN_ENTRY
//        #define MPC_PLUGIN_ENTRY(C) using MpcClapPluginClass = C;
//        #include "YourPlugin.cpp"
//        #define MPC_CLAP_ID "com.you.plugin" ... (see the MPC_CLAP_* macros below)
//        #include "mpc_clap.h"
#pragma once

#include <clap/clap.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "mpc_rate.h"

#ifndef MPC_CLAP_ID
#error "define MPC_CLAP_ID, MPC_CLAP_NAME, MPC_CLAP_VENDOR, MPC_CLAP_URL, MPC_CLAP_VERSION, MPC_CLAP_DESCRIPTION before including mpc_clap.h"
#endif

namespace mpc_clap
{
static const clap_id kPresetParamId = 100000;

struct Instance;

// the effect's category for host browsers: define MPC_CLAP_EFFECT_FEATURE (e.g. CLAP_PLUGIN_FEATURE_DISTORTION) before including
#ifndef MPC_CLAP_EFFECT_FEATURE
#define MPC_CLAP_EFFECT_FEATURE CLAP_PLUGIN_FEATURE_DELAY
#endif
static const char* const kEffectFeatures[] = { CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, MPC_CLAP_EFFECT_FEATURE, CLAP_PLUGIN_FEATURE_STEREO, nullptr };
static const char* const kInstrumentFeatures[] = { CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, CLAP_PLUGIN_FEATURE_STEREO, nullptr };

inline bool isInstrument()
{
    static int v = -1;
    if (v < 0) { MpcClapPluginClass p; v = p.info().isInstrument ? 1 : 0; }
    return v == 1;
}

// a plugin without addProgram() calls reports one program called "Default": then there is no Preset selector
inline bool hasPresets()
{
    static int v = -1;
    if (v < 0) { MpcClapPluginClass p; v = (p.numPrograms() > 1 || std::strcmp(p.programName(0), "Default") != 0) ? 1 : 0; }
    return v == 1;
}

static clap_plugin_descriptor_t gDesc = {
    CLAP_VERSION_INIT, MPC_CLAP_ID, MPC_CLAP_NAME, MPC_CLAP_VENDOR, MPC_CLAP_URL, "", "", MPC_CLAP_VERSION, MPC_CLAP_DESCRIPTION,
    kEffectFeatures };

struct Instance
{
    clap_plugin_t plugin {};
    const clap_host_t* host = nullptr;
    const clap_host_params_t* hostParams = nullptr;
    const clap_host_preset_load_t* hostPresetLoad = nullptr;
    std::unique_ptr<MpcClapPluginClass> p;
    AEffect* effect = nullptr;
    VstTimeInfo timeInfo {};
    std::atomic<int> program { 0 };
    std::atomic<int> pendingProgramOut { -1 };   // a preset chosen outside process(): report its values in the next process()
    std::vector<float> scratchL, scratchR;
    bool active = false;

    MpcClapPluginClass& plug() { return *p; }
    int nParams() { return p->numParams(); }

    // the VST2 host callback the SDK framework calls (time info, automation notices)
    static VstIntPtr hostCallback(AEffect* e, VstInt32 op, VstInt32, VstIntPtr, void*, float)
    {
        Instance* self = e ? static_cast<Instance*>(e->user) : nullptr;
        if (op == audioMasterVersion) return 2400;
        if (op == audioMasterGetTime && self) return (VstIntPtr)&self->timeInfo;
        return 0;
    }

    void applyProgram(int i)
    {
        if (i < 0 || i >= p->numPrograms()) return;
        program.store(i);
        p->setProgram(i);
    }

    // CLAP event -> plugin
    void handleEvent(const clap_event_header_t* ev, const clap_output_events_t* out, std::vector<uint8_t>* midiBuf, int offset)
    {
        if (ev->space_id != CLAP_CORE_EVENT_SPACE_ID) return;
        switch (ev->type)
        {
            case CLAP_EVENT_PARAM_VALUE:
            {
                auto* pv = reinterpret_cast<const clap_event_param_value_t*>(ev);
                if (pv->param_id == kPresetParamId)
                {
                    int i = (int)(pv->value + 0.5);
                    if (i != program.load()) { applyProgram(i); if (out) reportAll(out, offset); else pendingProgramOut.store(i); }
                }
                else if (pv->param_id < (clap_id)nParams())
                    p->set((int)pv->param_id, (float)pv->value);
                break;
            }
            case CLAP_EVENT_NOTE_ON: case CLAP_EVENT_NOTE_OFF:
            {
                if (!midiBuf) break;
                auto* n = reinterpret_cast<const clap_event_note_t*>(ev);
                if (n->key < 0 || n->key > 127) break;
                uint8_t ch = (uint8_t)(n->channel < 0 ? 0 : n->channel & 15);
                int vel = (int)(n->velocity * 127.0 + 0.5);
                if (ev->type == CLAP_EVENT_NOTE_ON) { if (vel < 1) vel = 1; pushMidi(*midiBuf, offset, (uint8_t)(0x90 | ch), (uint8_t)n->key, (uint8_t)(vel > 127 ? 127 : vel)); }
                else pushMidi(*midiBuf, offset, (uint8_t)(0x80 | ch), (uint8_t)n->key, (uint8_t)(vel > 127 ? 127 : vel));
                break;
            }
            case CLAP_EVENT_MIDI:
            {
                if (!midiBuf) break;
                auto* m = reinterpret_cast<const clap_event_midi_t*>(ev);
                pushMidi(*midiBuf, offset, m->data[0], m->data[1], m->data[2]);
                break;
            }
            default: break;
        }
    }

    static void pushMidi(std::vector<uint8_t>& b, int offset, uint8_t s, uint8_t d1, uint8_t d2)
    {
        b.push_back((uint8_t)(offset & 0xff)); b.push_back((uint8_t)((offset >> 8) & 0xff));
        b.push_back(s); b.push_back(d1); b.push_back(d2);
    }

    // after a preset: tell the host every parameter's new value (and the preset selector)
    void reportAll(const clap_output_events_t* out, int offset)
    {
        for (int i = 0; i <= nParams(); ++i)
        {
            if (i == nParams() && !hasPresets()) break;
            clap_event_param_value_t ev {};
            ev.header.size = sizeof ev; ev.header.time = (uint32_t)offset; ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            ev.header.type = CLAP_EVENT_PARAM_VALUE; ev.header.flags = 0;
            ev.param_id = i < nParams() ? (clap_id)i : kPresetParamId;
            ev.cookie = nullptr; ev.note_id = -1; ev.port_index = -1; ev.channel = -1; ev.key = -1;
            ev.value = i < nParams() ? p->get(i) : (double)program.load();
            out->try_push(out, &ev.header);
        }
    }

    void fillTime(const clap_event_transport_t* t, double sr, int64_t framePos)
    {
        std::memset(&timeInfo, 0, sizeof timeInfo);
        timeInfo.sampleRate = sr;
        timeInfo.tempo = 120.0;
        timeInfo.timeSigNumerator = 4; timeInfo.timeSigDenominator = 4;
        timeInfo.samplePos = (double)framePos;
        if (!t) return;
        if (t->flags & CLAP_TRANSPORT_HAS_TEMPO) { timeInfo.tempo = t->tempo; timeInfo.flags |= kVstTempoValid; }
        if (t->flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE)
        {
            timeInfo.ppqPos = (double)t->song_pos_beats / (double)CLAP_BEATTIME_FACTOR;
            timeInfo.barStartPos = (double)t->bar_start / (double)CLAP_BEATTIME_FACTOR;
            timeInfo.flags |= kVstPpqPosValid | kVstBarsValid;
        }
        if (t->flags & CLAP_TRANSPORT_HAS_TIME_SIGNATURE)
        { timeInfo.timeSigNumerator = t->tsig_num; timeInfo.timeSigDenominator = t->tsig_denom; timeInfo.flags |= kVstTimeSigValid; }
        if (t->flags & CLAP_TRANSPORT_IS_PLAYING) timeInfo.flags |= kVstTransportPlaying;
        if (t->flags & CLAP_TRANSPORT_IS_RECORDING) timeInfo.flags |= kVstTransportRecording;
        if (t->flags & CLAP_TRANSPORT_IS_LOOP_ACTIVE)
        {
            timeInfo.flags |= kVstTransportCycleActive | kVstCyclePosValid;
            timeInfo.cycleStartPos = (double)t->loop_start_beats / (double)CLAP_BEATTIME_FACTOR;
            timeInfo.cycleEndPos = (double)t->loop_end_beats / (double)CLAP_BEATTIME_FACTOR;
        }
    }

    double sr = 44100.0;          // host rate
    int64_t framePos = 0;         // in plugin-rate (44.1 kHz) frames
    mpc_rate::Bridge bridge;      // host rate <-> 44.1 kHz
};

inline Instance* self(const clap_plugin_t* pl) { return static_cast<Instance*>(pl->plugin_data); }

// ---------------------------------------------------------------- params
static uint32_t params_count(const clap_plugin_t* pl) { return (uint32_t)self(pl)->nParams() + (hasPresets() ? 1 : 0); }

static bool params_get_info(const clap_plugin_t* pl, uint32_t index, clap_param_info_t* info)
{
    Instance* s = self(pl);
    std::memset(info, 0, sizeof *info);
    if (index == (uint32_t)s->nParams() && hasPresets())
    {
        info->id = kPresetParamId;
        info->flags = CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_ENUM;
        std::snprintf(info->name, sizeof info->name, "Preset");
        info->min_value = 0; info->max_value = (double)(s->plug().numPrograms() - 1); info->default_value = 0;
        return true;
    }
    if (index >= (uint32_t)s->nParams()) return false;
    const mpc::Param& p = s->plug().param((int)index);
    info->id = index;
    info->flags = p.automatable ? CLAP_PARAM_IS_AUTOMATABLE : 0;
    if (p.kind != mpc::Param::Kind::Float) info->flags |= CLAP_PARAM_IS_STEPPED;
    if (p.kind == mpc::Param::Kind::Choice) info->flags |= CLAP_PARAM_IS_ENUM;
    if (mpc_rate::isDisplayParam(p.id)) info->flags = CLAP_PARAM_IS_READONLY | CLAP_PARAM_IS_HIDDEN;
    std::snprintf(info->name, sizeof info->name, "%s", p.name.c_str());
    info->min_value = p.min; info->max_value = p.max; info->default_value = p.def;
    return true;
}

static bool params_get_value(const clap_plugin_t* pl, clap_id id, double* v)
{
    Instance* s = self(pl);
    if (id == kPresetParamId) { *v = s->program.load(); return true; }
    if (id >= (clap_id)s->nParams()) return false;
    *v = s->plug().get((int)id);
    return true;
}

static bool params_value_to_text(const clap_plugin_t* pl, clap_id id, double v, char* out, uint32_t cap)
{
    Instance* s = self(pl);
    if (id == kPresetParamId) { std::snprintf(out, cap, "%s", s->plug().programName((int)(v + 0.5))); return true; }
    if (id >= (clap_id)s->nParams()) return false;
    const mpc::Param& p = s->plug().param((int)id);
    std::string t;
    if (!s->plug().formatValue((int)id, (float)v, t)) t = p.display((float)v);
    if (!p.unit.empty() && p.kind != mpc::Param::Kind::Choice) t += " " + p.unit;
    std::snprintf(out, cap, "%s", t.c_str());
    return true;
}

static bool params_text_to_value(const clap_plugin_t* pl, clap_id id, const char* text, double* v)
{
    Instance* s = self(pl);
    if (id == kPresetParamId)
    {
        for (int i = 0; i < s->plug().numPrograms(); ++i) if (std::strcmp(s->plug().programName(i), text) == 0) { *v = i; return true; }
        return false;
    }
    if (id >= (clap_id)s->nParams()) return false;
    const mpc::Param& p = s->plug().param((int)id);
    if (p.kind == mpc::Param::Kind::Choice)
    {
        for (size_t i = 0; i < p.choices.size(); ++i) if (p.choices[i] == text) { *v = (double)i; return true; }
        return false;
    }
    char* end = nullptr;
    double d = std::strtod(text, &end);
    if (end == text) return false;
    *v = d;
    return true;
}

static void params_flush(const clap_plugin_t* pl, const clap_input_events_t* in, const clap_output_events_t* out)
{
    Instance* s = self(pl);
    uint32_t n = in ? in->size(in) : 0;
    for (uint32_t i = 0; i < n; ++i) s->handleEvent(in->get(in, i), out, nullptr, 0);
}

static const clap_plugin_params_t gParams = { params_count, params_get_info, params_get_value, params_value_to_text,
                                              params_text_to_value, params_flush };

// ---------------------------------------------------------------- state
static bool state_save(const clap_plugin_t* pl, const clap_ostream_t* st)
{
    Instance* s = self(pl);
    const std::vector<uint8_t>& chunk = s->plug().internalSaveState();
    uint8_t head[12] = { 'M', 'C', 'L', '1' };
    uint32_t prog = (uint32_t)s->program.load(), len = (uint32_t)chunk.size();
    for (int i = 0; i < 4; ++i) { head[4 + i] = (uint8_t)(prog >> (8 * i)); head[8 + i] = (uint8_t)(len >> (8 * i)); }
    auto writeAll = [&](const uint8_t* d, size_t n) {
        while (n > 0) { int64_t w = st->write(st, d, n); if (w <= 0) return false; d += w; n -= (size_t)w; }
        return true;
    };
    return writeAll(head, 12) && writeAll(chunk.data(), chunk.size());
}

static bool state_load(const clap_plugin_t* pl, const clap_istream_t* st)
{
    Instance* s = self(pl);
    std::vector<uint8_t> all;
    uint8_t buf[4096];
    for (;;)
    {
        int64_t r = st->read(st, buf, sizeof buf);
        if (r < 0) return false;
        if (r == 0) break;
        all.insert(all.end(), buf, buf + r);
        if (all.size() > (64u << 20)) return false;
    }
    if (all.size() < 12 || std::memcmp(all.data(), "MCL1", 4) != 0) return false;
    uint32_t prog = 0, len = 0;
    for (int i = 0; i < 4; ++i) { prog |= (uint32_t)all[4 + i] << (8 * i); len |= (uint32_t)all[8 + i] << (8 * i); }
    if (12 + (size_t)len > all.size()) return false;
    if (!s->plug().internalLoadState(all.data() + 12, len)) return false;
    s->program.store((int)prog);
    if (s->hostParams) s->hostParams->rescan(s->host, CLAP_PARAM_RESCAN_VALUES);
    return true;
}

static const clap_plugin_state_t gState = { state_save, state_load };

// ---------------------------------------------------------------- preset load
static bool preset_from_location(const clap_plugin_t* pl, uint32_t kind, const char* location, const char* key)
{
    Instance* s = self(pl);
    if (kind != CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN || !key) return false;
    char* end = nullptr;
    long i = std::strtol(key, &end, 10);
    if (end == key || i < 0 || i >= s->plug().numPrograms()) return false;
    s->applyProgram((int)i);
    if (s->hostParams) s->hostParams->rescan(s->host, CLAP_PARAM_RESCAN_VALUES);
    if (s->hostPresetLoad) s->hostPresetLoad->loaded(s->host, kind, location, key);
    return true;
}

static const clap_plugin_preset_load_t gPresetLoad = { preset_from_location };

// ---------------------------------------------------------------- audio ports, latency, tail
static uint32_t ports_count(const clap_plugin_t*, bool isInput) { return (isInput && isInstrument()) ? 0 : 1; }
static bool ports_get(const clap_plugin_t*, uint32_t index, bool isInput, clap_audio_port_info_t* info)
{
    if (index != 0 || (isInput && isInstrument())) return false;
    std::memset(info, 0, sizeof *info);
    info->id = isInput ? 0 : 1;
    std::snprintf(info->name, sizeof info->name, "%s", isInput ? "Input" : "Output");
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = isInstrument() ? CLAP_INVALID_ID : (isInput ? 1 : 0);
    return true;
}
static const clap_plugin_audio_ports_t gPorts = { ports_count, ports_get };

static uint32_t latency_get(const clap_plugin_t* pl)
{
    Instance* s = self(pl);
    return (uint32_t)(s->plug().info().latencySamples * s->sr / mpc_rate::kCoreRate + 0.5) + (uint32_t)s->bridge.latency();
}
static const clap_plugin_latency_t gLatency = { latency_get };

static uint32_t tail_get(const clap_plugin_t* pl) { int t = self(pl)->plug().info().tailSamples; return t < 0 ? UINT32_MAX : (uint32_t)t; }
static const clap_plugin_tail_t gTail = { tail_get };

static uint32_t notes_count(const clap_plugin_t*, bool isInput) { return (isInput && isInstrument()) ? 1 : 0; }
static bool notes_get(const clap_plugin_t*, uint32_t index, bool isInput, clap_note_port_info_t* info)
{
    if (index != 0 || !isInput || !isInstrument()) return false;
    std::memset(info, 0, sizeof *info);
    info->id = 0;
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = CLAP_NOTE_DIALECT_MIDI;
    std::snprintf(info->name, sizeof info->name, "Notes");
    return true;
}
static const clap_plugin_note_ports_t gNotes = { notes_count, notes_get };

// ---------------------------------------------------------------- plugin
static bool plug_init(const clap_plugin_t* pl)
{
    Instance* s = self(pl);
    s->hostParams = static_cast<const clap_host_params_t*>(s->host->get_extension(s->host, CLAP_EXT_PARAMS));
    s->hostPresetLoad = static_cast<const clap_host_preset_load_t*>(s->host->get_extension(s->host, CLAP_EXT_PRESET_LOAD));
    if (!s->hostPresetLoad)
        s->hostPresetLoad = static_cast<const clap_host_preset_load_t*>(s->host->get_extension(s->host, CLAP_EXT_PRESET_LOAD_COMPAT));
    return true;
}

static void plug_destroy(const clap_plugin_t* pl)
{
    Instance* s = self(pl);
    if (s->effect) { static_cast<mpc::Plugin*>(s->p.get())->effect_ = nullptr; std::free(s->effect); }
    s->p.reset();
    delete s;
}

static bool plug_activate(const clap_plugin_t* pl, double sr, uint32_t, uint32_t maxFrames)
{
    Instance* s = self(pl);
    s->sr = sr;
    s->bridge.prepare(sr, (int)maxFrames);
    s->plug().internalSetSampleRate(mpc_rate::kCoreRate);   // MPC plugins always run at the MPC's 44.1 kHz
    s->plug().internalSetBlockSize(s->bridge.maxCoreFrames());
    s->plug().internalResume();
    s->scratchL.assign(maxFrames, 0.0f);   // (size check on the host block)
    s->scratchR.assign(maxFrames, 0.0f);
    s->framePos = 0;
    s->active = true;
    return true;
}
static void plug_deactivate(const clap_plugin_t* pl) { self(pl)->active = false; }
static bool plug_start(const clap_plugin_t*) { return true; }
static void plug_stop(const clap_plugin_t*) {}
static void plug_reset(const clap_plugin_t* pl) { self(pl)->plug().internalResume(); self(pl)->bridge.reset(); }

// Splits the block at each event so parameter changes and notes land on their frame.
static clap_process_status plug_process(const clap_plugin_t* pl, const clap_process_t* pr)
{
    Instance* s = self(pl);
    const uint32_t frames = pr->frames_count;
    if (frames == 0 || pr->audio_outputs_count < 1 || pr->audio_outputs[0].channel_count < 2 || frames > s->scratchL.size())
        return CLAP_PROCESS_ERROR;
    if (int po = s->pendingProgramOut.exchange(-1); po >= 0) s->reportAll(pr->out_events, 0);
    float* outL = pr->audio_outputs[0].data32[0];
    float* outR = pr->audio_outputs[0].data32[1];
    const bool haveIn = !isInstrument() && pr->audio_inputs_count > 0 && pr->audio_inputs[0].channel_count > 0;
    const float* inL = haveIn ? pr->audio_inputs[0].data32[0] : nullptr;
    const float* inR = haveIn ? pr->audio_inputs[0].data32[pr->audio_inputs[0].channel_count > 1 ? 1 : 0] : nullptr;

    // to the plugin's rate (44.1 kHz); event times move with it
    const uint32_t m = (uint32_t)s->bridge.toCore(haveIn ? inL : nullptr, haveIn ? inR : nullptr, (int)frames);
    auto coreTime = [&](uint32_t t) { return (uint32_t)((uint64_t)t * m / frames); };
    const clap_input_events_t* in = pr->in_events;
    const uint32_t nEv = in ? in->size(in) : 0;
    uint32_t ev = 0, pos = 0;
    std::vector<uint8_t> midi;   // (only used by instruments; small)
    while (pos < m)
    {
        uint32_t next = m;
        midi.clear();
        while (ev < nEv)
        {
            const clap_event_header_t* h = in->get(in, ev);
            const uint32_t ht = coreTime(h->time);
            if (ht > pos) { next = ht < m ? ht : m; break; }
            s->handleEvent(h, pr->out_events, isInstrument() ? &midi : nullptr, 0);
            ++ev;
        }
        const uint32_t n = next - pos;
        // the framework works in place on its own buffers
        float* bufL = s->bridge.cL.data() + pos;
        float* bufR = s->bridge.cR.data() + pos;
        if (!midi.empty())
        {
            // hand notes to the framework as VST2 events
            const int count = (int)(midi.size() / 5);
            std::vector<VstMidiEvent> me((size_t)count);
            std::vector<char> storage(sizeof(VstEvents) + sizeof(VstEvent*) * (size_t)count);
            VstEvents* evs = reinterpret_cast<VstEvents*>(storage.data());
            evs->numEvents = count; evs->reserved = 0;
            for (int i = 0; i < count; ++i)
            {
                std::memset(&me[(size_t)i], 0, sizeof(VstMidiEvent));
                me[(size_t)i].type = kVstMidiType; me[(size_t)i].byteSize = sizeof(VstMidiEvent);
                me[(size_t)i].deltaFrames = 0;
                me[(size_t)i].midiData[0] = (char)midi[(size_t)i * 5 + 2];
                me[(size_t)i].midiData[1] = (char)midi[(size_t)i * 5 + 3];
                me[(size_t)i].midiData[2] = (char)midi[(size_t)i * 5 + 4];
                evs->events[i] = reinterpret_cast<VstEvent*>(&me[(size_t)i]);
            }
            s->plug().internalAddMidi(evs);
        }
        s->fillTime(pr->transport, mpc_rate::kCoreRate, s->framePos + pos);
        if (pr->transport && (pr->transport->flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE) && pos > 0)
        {
            const double tempo = (pr->transport->flags & CLAP_TRANSPORT_HAS_TEMPO) ? pr->transport->tempo : 120.0;
            s->timeInfo.ppqPos += pos / mpc_rate::kCoreRate * tempo / 60.0;
        }
        float* io[2] = { bufL, bufR };
        s->plug().internalProcess(io, io, (int)n);
        pos = next;
    }
    s->bridge.fromCore((int)m, outL, outR, (int)frames);
    s->framePos += m;
    return CLAP_PROCESS_CONTINUE;
}

static const void* plug_get_extension(const clap_plugin_t*, const char* id)
{
    if (!std::strcmp(id, CLAP_EXT_PARAMS)) return &gParams;
    if (!std::strcmp(id, CLAP_EXT_STATE)) return &gState;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &gPorts;
    if (!std::strcmp(id, CLAP_EXT_LATENCY)) return &gLatency;
    if (!std::strcmp(id, CLAP_EXT_TAIL)) return &gTail;
    if ((!std::strcmp(id, CLAP_EXT_PRESET_LOAD) || !std::strcmp(id, CLAP_EXT_PRESET_LOAD_COMPAT)) && hasPresets()) return &gPresetLoad;
    if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS) && isInstrument()) return &gNotes;
    return nullptr;
}
static void plug_on_main_thread(const clap_plugin_t*) {}

// ---------------------------------------------------------------- plugin factory
static uint32_t factory_count(const clap_plugin_factory_t*) { return 1; }
static const clap_plugin_descriptor_t* factory_desc(const clap_plugin_factory_t*, uint32_t i)
{
    if (i != 0) return nullptr;
    gDesc.features = isInstrument() ? kInstrumentFeatures : kEffectFeatures;
    return &gDesc;
}
static const clap_plugin_t* factory_create(const clap_plugin_factory_t*, const clap_host_t* host, const char* id)
{
    if (!host || std::strcmp(id, gDesc.id) != 0 || !clap_version_is_compatible(host->clap_version)) return nullptr;
    Instance* s = new Instance();
    s->host = host;
    s->p.reset(new MpcClapPluginClass());
    s->effect = mpc::detail::createEffect(s->p.get(), &Instance::hostCallback);
    s->effect->user = s;
    s->plugin.desc = factory_desc(nullptr, 0);
    s->plugin.plugin_data = s;
    s->plugin.init = plug_init;
    s->plugin.destroy = plug_destroy;
    s->plugin.activate = plug_activate;
    s->plugin.deactivate = plug_deactivate;
    s->plugin.start_processing = plug_start;
    s->plugin.stop_processing = plug_stop;
    s->plugin.reset = plug_reset;
    s->plugin.process = plug_process;
    s->plugin.get_extension = plug_get_extension;
    s->plugin.on_main_thread = plug_on_main_thread;
    return &s->plugin;
}
static const clap_plugin_factory_t gFactory = { factory_count, factory_desc, factory_create };

// ---------------------------------------------------------------- preset discovery (the built-in programs)
static const clap_preset_discovery_provider_descriptor_t gProviderDesc = { CLAP_VERSION_INIT, MPC_CLAP_ID ".presets",
                                                                           MPC_CLAP_NAME " factory presets", MPC_CLAP_VENDOR };
struct Provider
{
    clap_preset_discovery_provider_t provider {};
    const clap_preset_discovery_indexer_t* indexer = nullptr;
};
static bool prov_init(const clap_preset_discovery_provider_t* pv)
{
    Provider* p = static_cast<Provider*>(pv->provider_data);
    clap_preset_discovery_location_t loc { CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT, MPC_CLAP_NAME " Factory",
                                           CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr };
    return p->indexer->declare_location(p->indexer, &loc);
}
static void prov_destroy(const clap_preset_discovery_provider_t* pv) { delete static_cast<Provider*>(pv->provider_data); }
static bool prov_get_metadata(const clap_preset_discovery_provider_t*, uint32_t kind, const char*,
                              const clap_preset_discovery_metadata_receiver_t* r)
{
    if (kind != CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN) return false;
    MpcClapPluginClass tmp;
    clap_universal_plugin_id_t uid { "clap", MPC_CLAP_ID };
    for (int i = 0; i < tmp.numPrograms(); ++i)
    {
        char key[16];
        std::snprintf(key, sizeof key, "%d", i);
        if (!r->begin_preset(r, tmp.programName(i), key)) return true;
        r->add_plugin_id(r, &uid);
        r->set_flags(r, CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT);
        r->add_creator(r, MPC_CLAP_VENDOR);
    }
    return true;
}
static const void* prov_get_extension(const clap_preset_discovery_provider_t*, const char*) { return nullptr; }

static uint32_t pdf_count(const clap_preset_discovery_factory_t*) { return 1; }
static const clap_preset_discovery_provider_descriptor_t* pdf_desc(const clap_preset_discovery_factory_t*, uint32_t i)
{ return i == 0 ? &gProviderDesc : nullptr; }
static const clap_preset_discovery_provider_t* pdf_create(const clap_preset_discovery_factory_t*,
                                                          const clap_preset_discovery_indexer_t* indexer, const char* id)
{
    if (std::strcmp(id, gProviderDesc.id) != 0) return nullptr;
    Provider* p = new Provider();
    p->indexer = indexer;
    p->provider.desc = &gProviderDesc;
    p->provider.provider_data = p;
    p->provider.init = prov_init;
    p->provider.destroy = prov_destroy;
    p->provider.get_metadata = prov_get_metadata;
    p->provider.get_extension = prov_get_extension;
    return &p->provider;
}
static const clap_preset_discovery_factory_t gPresetFactory = { pdf_count, pdf_desc, pdf_create };

// ---------------------------------------------------------------- entry
static bool entry_init(const char*) { return true; }
static void entry_deinit() {}
static const void* entry_get_factory(const char* id)
{
    if (!std::strcmp(id, CLAP_PLUGIN_FACTORY_ID)) return &gFactory;
    if ((!std::strcmp(id, CLAP_PRESET_DISCOVERY_FACTORY_ID) || !std::strcmp(id, CLAP_PRESET_DISCOVERY_FACTORY_ID_COMPAT)) && hasPresets())
        return &gPresetFactory;
    return nullptr;
}
}  // namespace mpc_clap

extern "C" MPC_EXPORT const clap_plugin_entry_t clap_entry = { CLAP_VERSION_INIT, mpc_clap::entry_init, mpc_clap::entry_deinit,
                                                                mpc_clap::entry_get_factory };
