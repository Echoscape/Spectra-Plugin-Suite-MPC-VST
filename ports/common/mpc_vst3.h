// mpc_vst3.h - runs an MPC Plugin SDK plugin (mpc::Plugin) as a VST3 plugin on desktop hosts (built for Windows).
//
// SPDX-License-Identifier: MIT    (c) 2026 ECHOSCAPE
//
// Same idea as mpc_clap.h: the plugin's own code is unchanged and this file plays the part of the VST2 host
// that the SDK framework talks to.
//  * One object implements IComponent + IAudioProcessor + IEditController (a "single component" VST3).
//  * Parameters: one VST3 parameter per SDK parameter (id = index, normalized with the SDK's own mapping),
//    plus a "Preset" list parameter (id kPresetParamId) when the plugin has built-in programs.
//  * State: the SDK's own state chunk, prefixed with the selected preset (same layout as the CLAP port).
//  * Transport: tempo / position / play state go to the plugin as the VST2 time info it expects.
//  * Audio: one stereo input and one stereo output (effects) or a stereo output + note input (instruments).
//  * No custom GUI: hosts show their own generic controls.
//
// Needs the VST3 C API header (vst3_c_api.h, github.com/steinbergmedia/vst3_c_api; BSD-3-Clause style licence,
// see its LICENSE.txt). The header is NOT copied into this repository: you point the build script at your copy.
//
// Use: in one .cpp, include mpc_plugin.h, then
//        #undef MPC_PLUGIN_ENTRY
//        #define MPC_PLUGIN_ENTRY(C) using MpcVst3PluginClass = C;
//        #include "YourPlugin.cpp"
//        #define MPC_VST3_NAME ...  (see the MPC_VST3_* macros below)
//        #include "mpc_vst3.h"
#pragma once

#include <vst3_c_api.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "mpc_rate.h"

#ifndef MPC_VST3_NAME
#error "define MPC_VST3_NAME, MPC_VST3_VENDOR, MPC_VST3_URL, MPC_VST3_VERSION, MPC_VST3_SUBCATEGORIES and MPC_VST3_CID (four 32-bit values) before including mpc_vst3.h"
#endif

namespace mpc_vst3
{
static const uint32_t kPresetParamId = 100000;
#define MPC_VST3_UID3(a, b, c, d) SMTG_INLINE_UID(a, b, c, d)
#define MPC_VST3_UID2(x) MPC_VST3_UID3 x
static const Steinberg_TUID kCid = MPC_VST3_UID2(MPC_VST3_CID);

inline bool sameIid(const char* a, const Steinberg_TUID b) { return std::memcmp(a, b, 16) == 0; }

inline void to16(const char* s, char16_t* dst, size_t cap)
{
    size_t i = 0;
    for (; s && s[i] && i + 1 < cap; ++i) dst[i] = (char16_t)(unsigned char)s[i];
    dst[i] = 0;
}
inline std::string to8(const char16_t* s)
{
    std::string o;
    for (; s && *s; ++s) o.push_back(*s < 128 ? (char)*s : '?');
    return o;
}
inline void cpy(char* dst, size_t cap, const char* s) { std::snprintf(dst, cap, "%s", s); }

inline bool isInstrument()
{
    static int v = -1;
    if (v < 0) { MpcVst3PluginClass p; v = p.info().isInstrument ? 1 : 0; }
    return v == 1;
}
inline bool hasPresets()
{
    static int v = -1;
    if (v < 0) { MpcVst3PluginClass p; v = (p.numPrograms() > 1 || std::strcmp(p.programName(0), "Default") != 0) ? 1 : 0; }
    return v == 1;
}

struct Ev { int off; int kind; uint32_t id; double val; uint8_t s, d1, d2; };   // kind 0 param, 1 midi, 2 preset

struct Inst
{
    Steinberg_Vst_IComponent comp;
    Steinberg_Vst_IAudioProcessor proc;
    Steinberg_Vst_IEditController ctrl;
    Steinberg_Vst_IConnectionPoint conn;
    std::atomic<uint32_t> refs { 1 };

    std::unique_ptr<MpcVst3PluginClass> p;
    AEffect* effect = nullptr;
    VstTimeInfo timeInfo {};
    std::atomic<int> program { 0 };
    std::vector<float> scratchL, scratchR;
    std::vector<Ev> evs;
    Steinberg_Vst_IComponentHandler* handler = nullptr;
    double sr = 44100.0;          // host rate
    int64_t framePos = 0;         // in plugin-rate (44.1 kHz) frames
    mpc_rate::Bridge bridge;      // host rate <-> 44.1 kHz

    int nParams() { return p->numParams(); }

    static VstIntPtr hostCallback(AEffect* e, VstInt32 op, VstInt32, VstIntPtr, void*, float)
    {
        Inst* self = e ? static_cast<Inst*>(e->user) : nullptr;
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

    void fillTime(const Steinberg_Vst_ProcessContext* c, int64_t pos)
    {
        std::memset(&timeInfo, 0, sizeof timeInfo);
        timeInfo.sampleRate = mpc_rate::kCoreRate;
        timeInfo.tempo = 120.0;
        timeInfo.timeSigNumerator = 4; timeInfo.timeSigDenominator = 4;
        timeInfo.samplePos = (double)pos;
        if (!c) return;
        const uint32_t st = c->state;
        if (st & Steinberg_Vst_ProcessContext_StatesAndFlags_kTempoValid) { timeInfo.tempo = c->tempo; timeInfo.flags |= kVstTempoValid; }
        if (st & Steinberg_Vst_ProcessContext_StatesAndFlags_kProjectTimeMusicValid) { timeInfo.ppqPos = c->projectTimeMusic; timeInfo.flags |= kVstPpqPosValid; }
        if (st & Steinberg_Vst_ProcessContext_StatesAndFlags_kBarPositionValid) { timeInfo.barStartPos = c->barPositionMusic; timeInfo.flags |= kVstBarsValid; }
        if (st & Steinberg_Vst_ProcessContext_StatesAndFlags_kTimeSigValid)
        { timeInfo.timeSigNumerator = c->timeSigNumerator; timeInfo.timeSigDenominator = c->timeSigDenominator; timeInfo.flags |= kVstTimeSigValid; }
        if (st & Steinberg_Vst_ProcessContext_StatesAndFlags_kPlaying) timeInfo.flags |= kVstTransportPlaying;
        if (st & Steinberg_Vst_ProcessContext_StatesAndFlags_kRecording) timeInfo.flags |= kVstTransportRecording;
        if (st & Steinberg_Vst_ProcessContext_StatesAndFlags_kCycleActive)
        {
            timeInfo.flags |= kVstTransportCycleActive | kVstCyclePosValid;
            timeInfo.cycleStartPos = c->cycleStartMusic;
            timeInfo.cycleEndPos = c->cycleEndMusic;
        }
    }
};

inline Inst* fromComp(void* t) { return reinterpret_cast<Inst*>(static_cast<char*>(t) - offsetof(Inst, comp)); }
inline Inst* fromProc(void* t) { return reinterpret_cast<Inst*>(static_cast<char*>(t) - offsetof(Inst, proc)); }
inline Inst* fromCtrl(void* t) { return reinterpret_cast<Inst*>(static_cast<char*>(t) - offsetof(Inst, ctrl)); }
inline Inst* fromConn(void* t) { return reinterpret_cast<Inst*>(static_cast<char*>(t) - offsetof(Inst, conn)); }

// ---------------------------------------------------------------- FUnknown (shared)
static Steinberg_tresult qi(Inst* s, const char* iid, void** obj)
{
    if (sameIid(iid, Steinberg_FUnknown_iid) || sameIid(iid, Steinberg_IPluginBase_iid) || sameIid(iid, Steinberg_Vst_IComponent_iid))
        *obj = &s->comp;
    else if (sameIid(iid, Steinberg_Vst_IAudioProcessor_iid)) *obj = &s->proc;
    else if (sameIid(iid, Steinberg_Vst_IEditController_iid)) *obj = &s->ctrl;
    else if (sameIid(iid, Steinberg_Vst_IConnectionPoint_iid)) *obj = &s->conn;
    else { *obj = nullptr; return Steinberg_kNoInterface; }
    s->refs.fetch_add(1);
    return Steinberg_kResultOk;
}
static uint32_t rel(Inst* s)
{
    uint32_t n = s->refs.fetch_sub(1) - 1;
    if (n == 0)
    {
        if (s->handler) { s->handler->lpVtbl->release(s->handler); s->handler = nullptr; }
        if (s->effect) { static_cast<mpc::Plugin*>(s->p.get())->effect_ = nullptr; std::free(s->effect); }
        s->p.reset();
        delete s;
    }
    return n;
}

// ---------------------------------------------------------------- IBStream helpers
static bool writeAll(Steinberg_IBStream* st, const uint8_t* d, size_t n)
{
    while (n > 0)
    {
        int32_t w = 0;
        int32_t chunk = (int32_t)(n > (1u << 20) ? (1u << 20) : n);
        if (st->lpVtbl->write(st, (void*)d, chunk, &w) != Steinberg_kResultOk || w <= 0) return false;
        d += w; n -= (size_t)w;
    }
    return true;
}

static Steinberg_tresult saveState(Inst* s, Steinberg_IBStream* st)
{
    if (!st) return Steinberg_kResultFalse;
    const std::vector<uint8_t>& chunk = s->p->internalSaveState();
    uint8_t head[12] = { 'M', 'C', 'L', '1' };
    uint32_t prog = (uint32_t)s->program.load(), len = (uint32_t)chunk.size();
    for (int i = 0; i < 4; ++i) { head[4 + i] = (uint8_t)(prog >> (8 * i)); head[8 + i] = (uint8_t)(len >> (8 * i)); }
    return (writeAll(st, head, 12) && writeAll(st, chunk.data(), chunk.size())) ? Steinberg_kResultOk : Steinberg_kResultFalse;
}

static Steinberg_tresult loadState(Inst* s, Steinberg_IBStream* st)
{
    if (!st) return Steinberg_kResultFalse;
    std::vector<uint8_t> all;
    uint8_t buf[4096];
    for (;;)
    {
        int32_t r = 0;
        if (st->lpVtbl->read(st, buf, (int32_t)sizeof buf, &r) != Steinberg_kResultOk || r <= 0) break;
        all.insert(all.end(), buf, buf + r);
        if (all.size() > (64u << 20)) return Steinberg_kResultFalse;
    }
    if (all.size() < 12 || std::memcmp(all.data(), "MCL1", 4) != 0) return Steinberg_kResultFalse;
    uint32_t prog = 0, len = 0;
    for (int i = 0; i < 4; ++i) { prog |= (uint32_t)all[4 + i] << (8 * i); len |= (uint32_t)all[8 + i] << (8 * i); }
    if (12 + (size_t)len > all.size()) return Steinberg_kResultFalse;
    if (!s->p->internalLoadState(all.data() + 12, (int)len)) return Steinberg_kResultFalse;
    s->program.store((int)prog);
    return Steinberg_kResultOk;
}

// ---------------------------------------------------------------- IComponent
static Steinberg_tresult SMTG_STDMETHODCALLTYPE c_qi(void* t, const Steinberg_TUID iid, void** o) { return qi(fromComp(t), iid, o); }
static uint32_t SMTG_STDMETHODCALLTYPE c_addRef(void* t) { return fromComp(t)->refs.fetch_add(1) + 1; }
static uint32_t SMTG_STDMETHODCALLTYPE c_release(void* t) { return rel(fromComp(t)); }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE c_init(void*, Steinberg_FUnknown*) { return Steinberg_kResultOk; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE c_term(void*) { return Steinberg_kResultOk; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE c_getControllerClassId(void*, Steinberg_TUID) { return Steinberg_kNotImplemented; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE c_setIoMode(void*, Steinberg_Vst_IoMode) { return Steinberg_kResultOk; }
static int32_t SMTG_STDMETHODCALLTYPE c_getBusCount(void*, Steinberg_Vst_MediaType type, Steinberg_Vst_BusDirection dir)
{
    if (type == Steinberg_Vst_MediaTypes_kAudio)
        return (dir == Steinberg_Vst_BusDirections_kInput && isInstrument()) ? 0 : 1;
    if (type == Steinberg_Vst_MediaTypes_kEvent)
        return (dir == Steinberg_Vst_BusDirections_kInput && isInstrument()) ? 1 : 0;
    return 0;
}
static Steinberg_tresult SMTG_STDMETHODCALLTYPE c_getBusInfo(void*, Steinberg_Vst_MediaType type, Steinberg_Vst_BusDirection dir,
                                                             int32_t index, Steinberg_Vst_BusInfo* bus)
{
    if (index != 0 || !bus) return Steinberg_kResultFalse;
    std::memset(bus, 0, sizeof *bus);
    bus->mediaType = type;
    bus->direction = dir;
    bus->busType = Steinberg_Vst_BusTypes_kMain;
    bus->flags = Steinberg_Vst_BusInfo_BusFlags_kDefaultActive;
    if (type == Steinberg_Vst_MediaTypes_kAudio)
    {
        if (dir == Steinberg_Vst_BusDirections_kInput && isInstrument()) return Steinberg_kResultFalse;
        bus->channelCount = 2;
        to16(dir == Steinberg_Vst_BusDirections_kInput ? "Input" : "Output", bus->name, 128);
        return Steinberg_kResultOk;
    }
    if (type == Steinberg_Vst_MediaTypes_kEvent && dir == Steinberg_Vst_BusDirections_kInput && isInstrument())
    {
        bus->channelCount = 1;
        to16("Notes", bus->name, 128);
        return Steinberg_kResultOk;
    }
    return Steinberg_kResultFalse;
}
static Steinberg_tresult SMTG_STDMETHODCALLTYPE c_getRoutingInfo(void*, Steinberg_Vst_RoutingInfo*, Steinberg_Vst_RoutingInfo*) { return Steinberg_kNotImplemented; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE c_activateBus(void*, Steinberg_Vst_MediaType, Steinberg_Vst_BusDirection, int32_t, Steinberg_TBool) { return Steinberg_kResultOk; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE c_setActive(void* t, Steinberg_TBool on)
{
    Inst* s = fromComp(t);
    if (on) s->p->internalResume();
    return Steinberg_kResultOk;
}
static Steinberg_tresult SMTG_STDMETHODCALLTYPE c_setState(void* t, Steinberg_IBStream* st) { return loadState(fromComp(t), st); }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE c_getState(void* t, Steinberg_IBStream* st) { return saveState(fromComp(t), st); }

static Steinberg_Vst_IComponentVtbl gCompVtbl = { c_qi, c_addRef, c_release, c_init, c_term, c_getControllerClassId, c_setIoMode,
                                                  c_getBusCount, c_getBusInfo, c_getRoutingInfo, c_activateBus, c_setActive,
                                                  c_setState, c_getState };

// ---------------------------------------------------------------- IAudioProcessor
static Steinberg_tresult SMTG_STDMETHODCALLTYPE p_qi(void* t, const Steinberg_TUID iid, void** o) { return qi(fromProc(t), iid, o); }
static uint32_t SMTG_STDMETHODCALLTYPE p_addRef(void* t) { return fromProc(t)->refs.fetch_add(1) + 1; }
static uint32_t SMTG_STDMETHODCALLTYPE p_release(void* t) { return rel(fromProc(t)); }

static Steinberg_tresult SMTG_STDMETHODCALLTYPE p_setBusArrangements(void*, Steinberg_Vst_SpeakerArrangement* ins, int32_t nIns,
                                                                     Steinberg_Vst_SpeakerArrangement* outs, int32_t nOuts)
{
    const int wantIns = isInstrument() ? 0 : 1;
    if (nIns != wantIns || nOuts != 1) return Steinberg_kResultFalse;
    if (wantIns && ins[0] != Steinberg_Vst_SpeakerArr_kStereo) return Steinberg_kResultFalse;
    return outs[0] == Steinberg_Vst_SpeakerArr_kStereo ? Steinberg_kResultTrue : Steinberg_kResultFalse;
}
static Steinberg_tresult SMTG_STDMETHODCALLTYPE p_getBusArrangement(void*, Steinberg_Vst_BusDirection dir, int32_t index,
                                                                    Steinberg_Vst_SpeakerArrangement* arr)
{
    if (index != 0 || (dir == Steinberg_Vst_BusDirections_kInput && isInstrument())) return Steinberg_kResultFalse;
    *arr = Steinberg_Vst_SpeakerArr_kStereo;
    return Steinberg_kResultOk;
}
static Steinberg_tresult SMTG_STDMETHODCALLTYPE p_canProcessSampleSize(void*, int32_t sz)
{ return sz == Steinberg_Vst_SymbolicSampleSizes_kSample32 ? Steinberg_kResultTrue : Steinberg_kResultFalse; }
static uint32_t SMTG_STDMETHODCALLTYPE p_getLatencySamples(void* t)
{
    Inst* s = fromProc(t);
    return (uint32_t)(s->p->info().latencySamples * s->sr / mpc_rate::kCoreRate + 0.5) + (uint32_t)s->bridge.latency();
}
static Steinberg_tresult SMTG_STDMETHODCALLTYPE p_setupProcessing(void* t, Steinberg_Vst_ProcessSetup* su)
{
    Inst* s = fromProc(t);
    if (su->symbolicSampleSize != Steinberg_Vst_SymbolicSampleSizes_kSample32) return Steinberg_kResultFalse;
    s->sr = su->sampleRate;
    const int maxN = su->maxSamplesPerBlock > 0 ? su->maxSamplesPerBlock : 4096;
    s->bridge.prepare(s->sr, maxN);
    s->p->internalSetSampleRate(mpc_rate::kCoreRate);   // MPC plugins always run at the MPC's 44.1 kHz
    s->p->internalSetBlockSize(s->bridge.maxCoreFrames());
    s->scratchL.assign((size_t)s->bridge.maxCoreFrames(), 0.0f);
    s->scratchR.assign((size_t)s->bridge.maxCoreFrames(), 0.0f);
    s->evs.reserve(2048);
    s->framePos = 0;
    return Steinberg_kResultOk;
}
static Steinberg_tresult SMTG_STDMETHODCALLTYPE p_setProcessing(void* t, Steinberg_TBool on)
{
    if (on) { fromProc(t)->framePos = 0; fromProc(t)->bridge.reset(); }
    return Steinberg_kResultOk;
}

static Steinberg_tresult SMTG_STDMETHODCALLTYPE p_process(void* t, Steinberg_Vst_ProcessData* d)
{
    Inst* s = fromProc(t);
    const int frames = d->numSamples;
    if (frames <= 0) return Steinberg_kResultOk;   // a parameter-flush call
    if (d->numOutputs < 1 || !d->outputs || d->outputs[0].numChannels < 2) return Steinberg_kResultFalse;
    if (s->scratchL.empty()) return Steinberg_kResultFalse;

    float** out = d->outputs[0].Steinberg_Vst_AudioBusBuffers_channelBuffers32;
    const bool haveIn = !isInstrument() && d->numInputs > 0 && d->inputs && d->inputs[0].numChannels > 0;
    float** in = haveIn ? d->inputs[0].Steinberg_Vst_AudioBusBuffers_channelBuffers32 : nullptr;
    const float* inL = haveIn ? in[0] : nullptr;
    const float* inR = haveIn ? in[d->inputs[0].numChannels > 1 ? 1 : 0] : nullptr;

    // ---- collect this block's parameter changes and notes, in time order
    s->evs.clear();
    if (d->inputParameterChanges)
    {
        Steinberg_Vst_IParameterChanges* pc = d->inputParameterChanges;
        const int nq = pc->lpVtbl->getParameterCount(pc);
        for (int i = 0; i < nq; ++i)
        {
            Steinberg_Vst_IParamValueQueue* q = pc->lpVtbl->getParameterData(pc, i);
            if (!q) continue;
            const uint32_t id = q->lpVtbl->getParameterId(q);
            const int np = q->lpVtbl->getPointCount(q);
            for (int j = 0; j < np; ++j)
            {
                int off = 0; double v = 0;
                if (q->lpVtbl->getPoint(q, j, &off, &v) != Steinberg_kResultOk) continue;
                Ev e {}; e.off = off < 0 ? 0 : off; e.id = id; e.val = v;
                if (id == kPresetParamId)
                {
                    if (!hasPresets()) continue;
                    const int n = s->p->numPrograms();
                    e.kind = 2; e.val = n > 1 ? (double)(int)(v * (n - 1) + 0.5) : 0.0;
                }
                else if (id < (uint32_t)s->nParams()) { e.kind = 0; e.val = s->p->param((int)id).toPlain((float)v); }
                else continue;
                s->evs.push_back(e);
            }
        }
    }
    if (d->inputEvents && isInstrument())
    {
        Steinberg_Vst_IEventList* el = d->inputEvents;
        const int ne = el->lpVtbl->getEventCount(el);
        for (int i = 0; i < ne; ++i)
        {
            Steinberg_Vst_Event ev {};
            if (el->lpVtbl->getEvent(el, i, &ev) != Steinberg_kResultOk) continue;
            Ev e {}; e.kind = 1; e.off = ev.sampleOffset < 0 ? 0 : ev.sampleOffset;
            if (ev.type == Steinberg_Vst_Event_EventTypes_kNoteOnEvent)
            {
                const auto& n = ev.Steinberg_Vst_Event_noteOn;
                if (n.pitch < 0 || n.pitch > 127) continue;
                int vel = (int)(n.velocity * 127.0f + 0.5f); if (vel < 1) vel = 1; if (vel > 127) vel = 127;
                e.s = (uint8_t)(0x90 | (n.channel & 15)); e.d1 = (uint8_t)n.pitch; e.d2 = (uint8_t)vel;
            }
            else if (ev.type == Steinberg_Vst_Event_EventTypes_kNoteOffEvent)
            {
                const auto& n = ev.Steinberg_Vst_Event_noteOff;
                if (n.pitch < 0 || n.pitch > 127) continue;
                int vel = (int)(n.velocity * 127.0f + 0.5f); if (vel < 0) vel = 0; if (vel > 127) vel = 127;
                e.s = (uint8_t)(0x80 | (n.channel & 15)); e.d1 = (uint8_t)n.pitch; e.d2 = (uint8_t)vel;
            }
            else continue;
            s->evs.push_back(e);
        }
    }
    std::stable_sort(s->evs.begin(), s->evs.end(), [](const Ev& a, const Ev& b) { return a.off < b.off; });

    // ---- host block -> pieces of at most maxHostFrames (hosts may send more than they announced) -> 44.1 kHz
    const int maxN = (int)s->scratchL.size();
    const int hostMax = s->bridge.maxHostFrames();
    size_t ei = 0;
    int coreDone = 0;   // plugin-rate frames already run in this host block
    for (int h0 = 0; h0 < frames; h0 += hostMax)
    {
    const int hn = frames - h0 < hostMax ? frames - h0 : hostMax;
    const int m = s->bridge.toCore(haveIn ? inL + h0 : nullptr, haveIn ? inR + h0 : nullptr, hn);
    auto coreOff = [&](int off) { int o = off - h0; if (o < 0) o = 0; return (int)((int64_t)o * m / hn); };

    // ---- run the piece in parts, splitting at each event so it lands on its frame
    int pos = 0;
    while (pos < m)
    {
        int next = m;
        VstMidiEvent me[64];
        int nMidi = 0;
        while (ei < s->evs.size())
        {
            const Ev& e = s->evs[ei];
            if (e.off >= h0 + hn) { next = m; break; }
            const int eo = coreOff(e.off);
            if (eo > pos) { next = eo < m ? eo : m; break; }
            if (e.kind == 0) s->p->set((int)e.id, (float)e.val);
            else if (e.kind == 2) { if ((int)e.val != s->program.load()) s->applyProgram((int)e.val); }
            else if (nMidi < 64)
            {
                std::memset(&me[nMidi], 0, sizeof(VstMidiEvent));
                me[nMidi].type = kVstMidiType; me[nMidi].byteSize = sizeof(VstMidiEvent);
                me[nMidi].midiData[0] = (char)e.s; me[nMidi].midiData[1] = (char)e.d1; me[nMidi].midiData[2] = (char)e.d2;
                ++nMidi;
            }
            ++ei;
        }
        if (next - pos > maxN) next = pos + maxN;
        const int n = next - pos;
        float* bufL = s->bridge.cL.data() + pos;
        float* bufR = s->bridge.cR.data() + pos;
        if (nMidi > 0)
        {
            std::vector<char> storage(sizeof(VstEvents) + sizeof(VstEvent*) * (size_t)nMidi);
            VstEvents* evs = reinterpret_cast<VstEvents*>(storage.data());
            evs->numEvents = nMidi; evs->reserved = 0;
            for (int i = 0; i < nMidi; ++i) evs->events[i] = reinterpret_cast<VstEvent*>(&me[i]);
            s->p->internalAddMidi(evs);
        }
        s->fillTime(d->processContext, s->framePos + coreDone + pos);
        if (d->processContext && (d->processContext->state & Steinberg_Vst_ProcessContext_StatesAndFlags_kProjectTimeMusicValid) && coreDone + pos > 0)
            s->timeInfo.ppqPos += (coreDone + pos) / mpc_rate::kCoreRate * s->timeInfo.tempo / 60.0;
        float* io[2] = { bufL, bufR };
        s->p->internalProcess(io, io, n);
        pos = next;
    }
    s->bridge.fromCore(m, out[0] + h0, out[1] + h0, hn);
    coreDone += m;
    }
    s->framePos += coreDone;
    d->outputs[0].silenceFlags = 0;
    return Steinberg_kResultOk;
}
static uint32_t SMTG_STDMETHODCALLTYPE p_getTailSamples(void* t)
{
    int v = fromProc(t)->p->info().tailSamples;
    return v < 0 ? 0xffffffffu : (uint32_t)v;   // kInfiniteTail
}

static Steinberg_Vst_IAudioProcessorVtbl gProcVtbl = { p_qi, p_addRef, p_release, p_setBusArrangements, p_getBusArrangement,
                                                       p_canProcessSampleSize, p_getLatencySamples, p_setupProcessing,
                                                       p_setProcessing, p_process, p_getTailSamples };

// ---------------------------------------------------------------- IEditController
static Steinberg_tresult SMTG_STDMETHODCALLTYPE e_qi(void* t, const Steinberg_TUID iid, void** o) { return qi(fromCtrl(t), iid, o); }
static uint32_t SMTG_STDMETHODCALLTYPE e_addRef(void* t) { return fromCtrl(t)->refs.fetch_add(1) + 1; }
static uint32_t SMTG_STDMETHODCALLTYPE e_release(void* t) { return rel(fromCtrl(t)); }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE e_init(void*, Steinberg_FUnknown*) { return Steinberg_kResultOk; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE e_term(void*) { return Steinberg_kResultOk; }
// one object is both halves, so the controller already holds the component's values
static Steinberg_tresult SMTG_STDMETHODCALLTYPE e_setComponentState(void*, Steinberg_IBStream*) { return Steinberg_kResultOk; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE e_setState(void*, Steinberg_IBStream*) { return Steinberg_kResultOk; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE e_getState(void*, Steinberg_IBStream*) { return Steinberg_kResultOk; }
static int32_t SMTG_STDMETHODCALLTYPE e_getParameterCount(void* t) { Inst* s = fromCtrl(t); return s->nParams() + (hasPresets() ? 1 : 0); }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE e_getParameterInfo(void* t, int32_t index, Steinberg_Vst_ParameterInfo* info)
{
    Inst* s = fromCtrl(t);
    std::memset(info, 0, sizeof *info);
    if (index == s->nParams() && hasPresets())
    {
        info->id = kPresetParamId;
        to16("Preset", info->title, 128); to16("Preset", info->shortTitle, 128);
        info->stepCount = s->p->numPrograms() - 1;
        info->defaultNormalizedValue = 0;
        info->flags = Steinberg_Vst_ParameterInfo_ParameterFlags_kCanAutomate | Steinberg_Vst_ParameterInfo_ParameterFlags_kIsList;
        return Steinberg_kResultOk;
    }
    if (index < 0 || index >= s->nParams()) return Steinberg_kResultFalse;
    const mpc::Param& pr = s->p->param(index);
    info->id = (uint32_t)index;
    to16(pr.name.c_str(), info->title, 128); to16(pr.name.c_str(), info->shortTitle, 128);
    if (pr.kind != mpc::Param::Kind::Choice) to16(pr.unit.c_str(), info->units, 128);
    switch (pr.kind)
    {
        case mpc::Param::Kind::Bool: info->stepCount = 1; break;
        case mpc::Param::Kind::Choice: info->stepCount = (int32_t)pr.choices.size() - 1; break;
        case mpc::Param::Kind::Int: info->stepCount = (int32_t)(pr.max - pr.min); break;
        default: info->stepCount = 0; break;
    }
    info->defaultNormalizedValue = pr.toNormalised(pr.def);
    info->flags = pr.automatable ? Steinberg_Vst_ParameterInfo_ParameterFlags_kCanAutomate : 0;
    if (pr.kind == mpc::Param::Kind::Choice) info->flags |= Steinberg_Vst_ParameterInfo_ParameterFlags_kIsList;
    if (mpc_rate::isDisplayParam(pr.id)) info->flags = Steinberg_Vst_ParameterInfo_ParameterFlags_kIsReadOnly | Steinberg_Vst_ParameterInfo_ParameterFlags_kIsHidden;
    return Steinberg_kResultOk;
}
static Steinberg_tresult SMTG_STDMETHODCALLTYPE e_getParamStringByValue(void* t, uint32_t id, double norm, Steinberg_Vst_TChar* str)
{
    Inst* s = fromCtrl(t);
    if (id == kPresetParamId && hasPresets())
    {
        const int n = s->p->numPrograms();
        to16(s->p->programName(n > 1 ? (int)(norm * (n - 1) + 0.5) : 0), str, 128);
        return Steinberg_kResultOk;
    }
    if (id >= (uint32_t)s->nParams()) return Steinberg_kResultFalse;
    const mpc::Param& pr = s->p->param((int)id);
    const float plain = pr.toPlain((float)norm);
    std::string txt;
    if (!s->p->formatValue((int)id, plain, txt)) txt = pr.display(plain);
    if (!pr.unit.empty() && pr.kind != mpc::Param::Kind::Choice) txt += " " + pr.unit;
    to16(txt.c_str(), str, 128);
    return Steinberg_kResultOk;
}
static Steinberg_tresult SMTG_STDMETHODCALLTYPE e_getParamValueByString(void* t, uint32_t id, Steinberg_Vst_TChar* str, double* norm)
{
    Inst* s = fromCtrl(t);
    const std::string text = to8(str);
    if (id == kPresetParamId && hasPresets())
    {
        const int n = s->p->numPrograms();
        for (int i = 0; i < n; ++i) if (text == s->p->programName(i)) { *norm = n > 1 ? (double)i / (n - 1) : 0.0; return Steinberg_kResultOk; }
        return Steinberg_kResultFalse;
    }
    if (id >= (uint32_t)s->nParams()) return Steinberg_kResultFalse;
    const mpc::Param& pr = s->p->param((int)id);
    if (pr.kind == mpc::Param::Kind::Choice)
    {
        for (size_t i = 0; i < pr.choices.size(); ++i) if (pr.choices[i] == text) { *norm = pr.toNormalised((float)i); return Steinberg_kResultOk; }
        return Steinberg_kResultFalse;
    }
    if (pr.kind == mpc::Param::Kind::Bool)
    {
        if (text == "On" || text == "on" || text == "1") { *norm = 1.0; return Steinberg_kResultOk; }
        if (text == "Off" || text == "off" || text == "0") { *norm = 0.0; return Steinberg_kResultOk; }
    }
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str()) return Steinberg_kResultFalse;
    *norm = pr.toNormalised((float)v);
    return Steinberg_kResultOk;
}
static double SMTG_STDMETHODCALLTYPE e_normalizedParamToPlain(void* t, uint32_t id, double v)
{
    Inst* s = fromCtrl(t);
    if (id == kPresetParamId) { const int n = s->p->numPrograms(); return n > 1 ? (double)(int)(v * (n - 1) + 0.5) : 0.0; }
    if (id >= (uint32_t)s->nParams()) return 0.0;
    return s->p->param((int)id).toPlain((float)v);
}
static double SMTG_STDMETHODCALLTYPE e_plainParamToNormalized(void* t, uint32_t id, double v)
{
    Inst* s = fromCtrl(t);
    if (id == kPresetParamId) { const int n = s->p->numPrograms(); return n > 1 ? v / (n - 1) : 0.0; }
    if (id >= (uint32_t)s->nParams()) return 0.0;
    return s->p->param((int)id).toNormalised((float)v);
}
static double SMTG_STDMETHODCALLTYPE e_getParamNormalized(void* t, uint32_t id)
{
    Inst* s = fromCtrl(t);
    if (id == kPresetParamId) { const int n = s->p->numPrograms(); return n > 1 ? (double)s->program.load() / (n - 1) : 0.0; }
    if (id >= (uint32_t)s->nParams()) return 0.0;
    return s->p->param((int)id).toNormalised(s->p->get((int)id));
}
static Steinberg_tresult SMTG_STDMETHODCALLTYPE e_setParamNormalized(void* t, uint32_t id, double v)
{
    Inst* s = fromCtrl(t);
    if (id == kPresetParamId && hasPresets())
    {
        const int n = s->p->numPrograms();
        const int i = n > 1 ? (int)(v * (n - 1) + 0.5) : 0;
        if (i != s->program.load())
        {
            s->applyProgram(i);
            if (s->handler) s->handler->lpVtbl->restartComponent(s->handler, Steinberg_Vst_RestartFlags_kParamValuesChanged);
        }
        return Steinberg_kResultOk;
    }
    if (id >= (uint32_t)s->nParams()) return Steinberg_kResultFalse;
    s->p->set((int)id, s->p->param((int)id).toPlain((float)v));
    return Steinberg_kResultOk;
}
static Steinberg_tresult SMTG_STDMETHODCALLTYPE e_setComponentHandler(void* t, Steinberg_Vst_IComponentHandler* h)
{
    Inst* s = fromCtrl(t);
    if (s->handler == h) return Steinberg_kResultOk;
    if (s->handler) s->handler->lpVtbl->release(s->handler);
    s->handler = h;
    if (h) h->lpVtbl->addRef(h);
    return Steinberg_kResultOk;
}
static Steinberg_IPlugView* SMTG_STDMETHODCALLTYPE e_createView(void*, Steinberg_FIDString) { return nullptr; }

static Steinberg_Vst_IEditControllerVtbl gCtrlVtbl = { e_qi, e_addRef, e_release, e_init, e_term, e_setComponentState, e_setState, e_getState,
                                                       e_getParameterCount, e_getParameterInfo, e_getParamStringByValue,
                                                       e_getParamValueByString, e_normalizedParamToPlain, e_plainParamToNormalized,
                                                       e_getParamNormalized, e_setParamNormalized, e_setComponentHandler, e_createView };

// ---------------------------------------------------------------- IConnectionPoint (unused: one object is both halves)
static Steinberg_tresult SMTG_STDMETHODCALLTYPE n_qi(void* t, const Steinberg_TUID iid, void** o) { return qi(fromConn(t), iid, o); }
static uint32_t SMTG_STDMETHODCALLTYPE n_addRef(void* t) { return fromConn(t)->refs.fetch_add(1) + 1; }
static uint32_t SMTG_STDMETHODCALLTYPE n_release(void* t) { return rel(fromConn(t)); }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE n_connect(void*, Steinberg_Vst_IConnectionPoint*) { return Steinberg_kResultOk; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE n_disconnect(void*, Steinberg_Vst_IConnectionPoint*) { return Steinberg_kResultOk; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE n_notify(void*, Steinberg_Vst_IMessage*) { return Steinberg_kResultOk; }
static Steinberg_Vst_IConnectionPointVtbl gConnVtbl = { n_qi, n_addRef, n_release, n_connect, n_disconnect, n_notify };

// ---------------------------------------------------------------- factory
struct Factory { Steinberg_IPluginFactory3 f; };

static Steinberg_tresult SMTG_STDMETHODCALLTYPE f_qi(void* t, const Steinberg_TUID iid, void** o)
{
    if (sameIid(iid, Steinberg_FUnknown_iid) || sameIid(iid, Steinberg_IPluginFactory_iid) ||
        sameIid(iid, Steinberg_IPluginFactory2_iid) || sameIid(iid, Steinberg_IPluginFactory3_iid))
    { *o = t; return Steinberg_kResultOk; }
    *o = nullptr;
    return Steinberg_kNoInterface;
}
static uint32_t SMTG_STDMETHODCALLTYPE f_addRef(void*) { return 1; }
static uint32_t SMTG_STDMETHODCALLTYPE f_release(void*) { return 1; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE f_getFactoryInfo(void*, Steinberg_PFactoryInfo* i)
{
    std::memset(i, 0, sizeof *i);
    cpy(i->vendor, sizeof i->vendor, MPC_VST3_VENDOR);
    cpy(i->url, sizeof i->url, MPC_VST3_URL);
    i->flags = Steinberg_PFactoryInfo_FactoryFlags_kUnicode;
    return Steinberg_kResultOk;
}
static int32_t SMTG_STDMETHODCALLTYPE f_countClasses(void*) { return 1; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE f_getClassInfo(void*, int32_t index, Steinberg_PClassInfo* i)
{
    if (index != 0) return Steinberg_kResultFalse;
    std::memset(i, 0, sizeof *i);
    std::memcpy(i->cid, kCid, 16);
    i->cardinality = Steinberg_PClassInfo_ClassCardinality_kManyInstances;
    cpy(i->category, sizeof i->category, "Audio Module Class");
    cpy(i->name, sizeof i->name, MPC_VST3_NAME);
    return Steinberg_kResultOk;
}
static Steinberg_tresult SMTG_STDMETHODCALLTYPE f_getClassInfo2(void*, int32_t index, Steinberg_PClassInfo2* i)
{
    if (index != 0) return Steinberg_kResultFalse;
    std::memset(i, 0, sizeof *i);
    std::memcpy(i->cid, kCid, 16);
    i->cardinality = Steinberg_PClassInfo_ClassCardinality_kManyInstances;
    cpy(i->category, sizeof i->category, "Audio Module Class");
    cpy(i->name, sizeof i->name, MPC_VST3_NAME);
    i->classFlags = 0;
    cpy(i->subCategories, sizeof i->subCategories, isInstrument() ? "Instrument|Synth" : MPC_VST3_SUBCATEGORIES);
    cpy(i->vendor, sizeof i->vendor, MPC_VST3_VENDOR);
    cpy(i->version, sizeof i->version, MPC_VST3_VERSION);
    cpy(i->sdkVersion, sizeof i->sdkVersion, "VST 3.7");
    return Steinberg_kResultOk;
}
static Steinberg_tresult SMTG_STDMETHODCALLTYPE f_getClassInfoUnicode(void*, int32_t index, Steinberg_PClassInfoW* i)
{
    if (index != 0) return Steinberg_kResultFalse;
    std::memset(i, 0, sizeof *i);
    std::memcpy(i->cid, kCid, 16);
    i->cardinality = Steinberg_PClassInfo_ClassCardinality_kManyInstances;
    cpy(i->category, sizeof i->category, "Audio Module Class");
    to16(MPC_VST3_NAME, i->name, 64);
    i->classFlags = 0;
    cpy(i->subCategories, sizeof i->subCategories, isInstrument() ? "Instrument|Synth" : MPC_VST3_SUBCATEGORIES);
    to16(MPC_VST3_VENDOR, i->vendor, 64);
    to16(MPC_VST3_VERSION, i->version, 64);
    to16("VST 3.7", i->sdkVersion, 64);
    return Steinberg_kResultOk;
}
static Steinberg_tresult SMTG_STDMETHODCALLTYPE f_setHostContext(void*, Steinberg_FUnknown*) { return Steinberg_kResultOk; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE f_createInstance(void*, Steinberg_FIDString cid, Steinberg_FIDString iid, void** obj)
{
    if (!cid || !iid || !obj) return Steinberg_kResultFalse;
    *obj = nullptr;
    if (std::memcmp(cid, kCid, 16) != 0) return Steinberg_kNoInterface;
    Inst* s = new Inst();
    s->comp.lpVtbl = &gCompVtbl;
    s->proc.lpVtbl = &gProcVtbl;
    s->ctrl.lpVtbl = &gCtrlVtbl;
    s->conn.lpVtbl = &gConnVtbl;
    s->p.reset(new MpcVst3PluginClass());
    s->effect = mpc::detail::createEffect(s->p.get(), &Inst::hostCallback);
    s->effect->user = s;
    const Steinberg_tresult r = qi(s, iid, obj);
    rel(s);   // drop the creation reference; the host now owns the one qi() added (or the object is gone)
    return r;
}
static Steinberg_IPluginFactory3Vtbl gFactoryVtbl = { f_qi, f_addRef, f_release, f_getFactoryInfo, f_countClasses, f_getClassInfo,
                                                      f_createInstance, f_getClassInfo2, f_getClassInfoUnicode, f_setHostContext };
static Factory gFactory = { { &gFactoryVtbl } };
}  // namespace mpc_vst3

extern "C"
{
MPC_EXPORT Steinberg_IPluginFactory* GetPluginFactory()
{
    return reinterpret_cast<Steinberg_IPluginFactory*>(&mpc_vst3::gFactory.f);
}
MPC_EXPORT bool InitDll() { return true; }
MPC_EXPORT bool ExitDll() { return true; }
}
