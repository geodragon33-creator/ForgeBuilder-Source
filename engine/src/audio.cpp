// Forge Builder engine - audio (SDL3_mixer): sound effects, music, volume groups, 3D sound
#include "forge.h"
#include "render3d.h"
#include <SDL3_mixer/SDL_mixer.h>

static MIX_Mixer* gMixer = nullptr;
static bool gTried = false;
static std::unordered_map<std::string, MIX_Audio*> gAudio;     // loaded files (cache)
struct Sound {
    MIX_Track* track = nullptr;
    float volume = 1.0f;
    std::string group = "sfx";
    bool spatial = false;
    float pos[3] = {0, 0, 0};
};
static std::unordered_map<int, Sound> gSounds;
static std::unordered_map<std::string, float> gGroupVolume;
static int gNextSound = 1;
static int gMusic = 0;

static bool Ready() {
    if (gMixer) return true;
    if (gTried) return false;
    gTried = true;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) { Log("Audio: %s", SDL_GetError()); return false; }
    if (!MIX_Init()) { Log("Audio: %s", SDL_GetError()); return false; }
    gMixer = MIX_CreateMixerDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
    if (!gMixer) { Log("Audio: no sound device (%s)", SDL_GetError()); return false; }
    Log("Audio ready");
    return true;
}

static float GroupVolume(const std::string& g) {
    auto it = gGroupVolume.find(g);
    return it == gGroupVolume.end() ? 1.0f : it->second;
}

static MIX_Audio* LoadAudio(const std::string& path, bool stream, std::string& err) {
    std::string key = path + (stream ? "#stream" : "");
    auto it = gAudio.find(key);
    if (it != gAudio.end()) return it->second;
    std::string full = PathU8(ResolvePath(path));
    MIX_Audio* a = MIX_LoadAudio(gMixer, full.c_str(), !stream);
    if (!a) { err = std::string("could not load sound '") + path + "': " + SDL_GetError(); return nullptr; }
    gAudio[key] = a;
    return a;
}

static void UpdateSpatial(Sound& s) {
    if (!s.spatial) return;
    float rel[3] = {s.pos[0], s.pos[1], s.pos[2]};
    if (G.is3D) R3D_WorldToListener(s.pos, rel);
    MIX_Point3D p{rel[0], rel[1], rel[2]};
    MIX_SetTrack3DPosition(s.track, &p);
}

// called every frame: forget finished sounds, keep 3D sounds placed relative to the camera
void Audio_Update() {
    if (!gMixer) return;
    for (auto it = gSounds.begin(); it != gSounds.end();) {
        Sound& s = it->second;
        if (!MIX_TrackPlaying(s.track) && !MIX_TrackPaused(s.track)) {
            MIX_DestroyTrack(s.track);
            if (it->first == gMusic) gMusic = 0;
            it = gSounds.erase(it);
        } else {
            UpdateSpatial(s);
            ++it;
        }
    }
}

// scripts reloaded: stop everything (the new script starts fresh)
void Audio_StopAll() {
    if (!gMixer) return;
    for (auto& [id, s] : gSounds) { MIX_StopTrack(s.track, 0); MIX_DestroyTrack(s.track); }
    gSounds.clear();
    gMusic = 0;
}

void Audio_Shutdown() {
    if (!gMixer) return;
    Audio_StopAll();
    for (auto& [k, a] : gAudio) MIX_DestroyAudio(a);
    gAudio.clear();
    MIX_DestroyMixer(gMixer);
    gMixer = nullptr;
    MIX_Quit();
}

static Sound* GetSound(lua_State* L, int i) {
    int id = (int)luaL_checkinteger(L, i);
    auto it = gSounds.find(id);
    return it == gSounds.end() ? nullptr : &it->second;
}

static float OptF(lua_State* L, int t, const char* k, float def) {
    if (!lua_istable(L, t)) return def;
    lua_getfield(L, t, k);
    float v = lua_isnumber(L, -1) ? (float)lua_tonumber(L, -1) : def;
    lua_pop(L, 1);
    return v;
}
static bool OptB(lua_State* L, int t, const char* k, bool def) {
    if (!lua_istable(L, t)) return def;
    lua_getfield(L, t, k);
    bool v = lua_isnil(L, -1) ? def : lua_toboolean(L, -1);
    lua_pop(L, 1);
    return v;
}
static std::string OptS(lua_State* L, int t, const char* k, const std::string& def) {
    if (!lua_istable(L, t)) return def;
    lua_getfield(L, t, k);
    std::string v = lua_isstring(L, -1) ? lua_tostring(L, -1) : def;
    lua_pop(L, 1);
    return v;
}

static void ApplyPan(MIX_Track* t, float pan) {
    if (pan == 0) { MIX_SetTrackStereo(t, nullptr); return; }
    pan = SDL_clamp(pan, -1.0f, 1.0f);
    MIX_StereoGains g{pan > 0 ? 1.0f - pan : 1.0f, pan < 0 ? 1.0f + pan : 1.0f};
    MIX_SetTrackStereo(t, &g);
}

// start a track; returns id or 0
static int StartTrack(lua_State* L, MIX_Audio* audio, int opts, bool defaultLoop, const std::string& defaultGroup) {
    MIX_Track* t = MIX_CreateTrack(gMixer);
    if (!t) return 0;
    MIX_SetTrackAudio(t, audio);
    Sound s;
    s.track = t;
    s.volume = OptF(L, opts, "volume", 1.0f);
    s.group = OptS(L, opts, "group", defaultGroup);
    MIX_TagTrack(t, s.group.c_str());
    MIX_SetTrackGain(t, s.volume * GroupVolume(s.group));
    float pitch = OptF(L, opts, "pitch", 1.0f);
    if (pitch != 1.0f) MIX_SetTrackFrequencyRatio(t, SDL_clamp(pitch, 0.05f, 20.0f));
    ApplyPan(t, OptF(L, opts, "pan", 0.0f));
    if (lua_istable(L, opts)) {
        lua_getfield(L, opts, "at");
        if (lua_istable(L, -1)) {
            s.spatial = true;
            for (int i = 0; i < 3; i++) { lua_rawgeti(L, -1, i + 1); s.pos[i] = (float)lua_tonumber(L, -1); lua_pop(L, 1); }
        }
        lua_pop(L, 1);
    }
    SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetNumberProperty(p, MIX_PROP_PLAY_LOOPS_NUMBER, OptB(L, opts, "loop", defaultLoop) ? -1 : 0);
    float fade = OptF(L, opts, "fade", 0.0f);
    if (fade > 0) SDL_SetNumberProperty(p, MIX_PROP_PLAY_FADE_IN_MILLISECONDS_NUMBER, (Sint64)(fade * 1000));
    UpdateSpatial(s);
    bool ok = MIX_PlayTrack(t, p);
    SDL_DestroyProperties(p);
    if (!ok) { MIX_DestroyTrack(t); return 0; }
    int id = gNextSound++;
    gSounds[id] = s;
    return id;
}

// forge.audio.play(path [, {volume, pitch, pan, loop, fade, group, at = {x,y,z}, stream}]) -> id
static int a_play(lua_State* L) {
    if (!Ready()) { lua_pushnil(L); return 1; }
    std::string err;
    MIX_Audio* a = LoadAudio(luaL_checkstring(L, 1), OptB(L, 2, "stream", false), err);
    if (!a) { Log("Audio: %s", err.c_str()); lua_pushnil(L); lua_pushstring(L, err.c_str()); return 2; }
    int id = StartTrack(L, a, 2, false, "sfx");
    if (!id) { lua_pushnil(L); return 1; }
    lua_pushinteger(L, id);
    return 1;
}

// forge.audio.music(path [, {volume, fade = 1, loop = true}]) - replaces the current music with a crossfade
static int a_music(lua_State* L) {
    if (!Ready()) { lua_pushnil(L); return 1; }
    float fade = OptF(L, 2, "fade", 1.0f);
    if (gMusic) {
        auto it = gSounds.find(gMusic);
        if (it != gSounds.end()) MIX_StopTrack(it->second.track, MIX_TrackMSToFrames(it->second.track, (Sint64)(fade * 1000)));
        gMusic = 0;
    }
    if (lua_isnoneornil(L, 1)) return 0;
    std::string err;
    MIX_Audio* a = LoadAudio(luaL_checkstring(L, 1), true, err);
    if (!a) { Log("Audio: %s", err.c_str()); lua_pushnil(L); lua_pushstring(L, err.c_str()); return 2; }
    if (!lua_istable(L, 2)) { lua_newtable(L); lua_replace(L, 2); }
    lua_pushnumber(L, fade); lua_setfield(L, 2, "fade");
    gMusic = StartTrack(L, a, 2, true, "music");
    lua_pushinteger(L, gMusic);
    return 1;
}

static int a_stopMusic(lua_State* L) {
    if (!gMixer || !gMusic) return 0;
    auto it = gSounds.find(gMusic);
    float fade = (float)luaL_optnumber(L, 1, 1.0);
    if (it != gSounds.end()) MIX_StopTrack(it->second.track, MIX_TrackMSToFrames(it->second.track, (Sint64)(fade * 1000)));
    gMusic = 0;
    return 0;
}

// forge.audio.tone(hz, seconds [, volume]) - a simple beep (no file needed)
static int a_tone(lua_State* L) {
    if (!Ready()) return 0;
    int hz = (int)luaL_optinteger(L, 1, 440);
    float secs = (float)luaL_optnumber(L, 2, 0.2);
    float vol = (float)luaL_optnumber(L, 3, 0.3);
    MIX_Audio* a = MIX_CreateSineWaveAudio(gMixer, hz, vol, (Sint64)(secs * 1000));
    if (!a) return 0;
    MIX_Track* t = MIX_CreateTrack(gMixer);
    MIX_SetTrackAudio(t, a);
    MIX_TagTrack(t, "sfx");
    MIX_SetTrackGain(t, GroupVolume("sfx"));
    MIX_PlayTrack(t, 0);
    MIX_DestroyAudio(a);   // the track keeps its own reference
    Sound s; s.track = t;
    int id = gNextSound++;
    gSounds[id] = s;
    lua_pushinteger(L, id);
    return 1;
}

static int a_stop(lua_State* L) {
    Sound* s = GetSound(L, 1);
    if (s) MIX_StopTrack(s->track, MIX_TrackMSToFrames(s->track, (Sint64)(luaL_optnumber(L, 2, 0) * 1000)));
    return 0;
}
static int a_stopAll(lua_State* L) {
    if (gMixer) MIX_StopAllTracks(gMixer, (Sint64)(luaL_optnumber(L, 1, 0) * 1000));
    gMusic = 0;
    return 0;
}
static int a_pause(lua_State* L) { Sound* s = GetSound(L, 1); if (s) MIX_PauseTrack(s->track); return 0; }
static int a_resume(lua_State* L) { Sound* s = GetSound(L, 1); if (s) MIX_ResumeTrack(s->track); return 0; }
static int a_isPlaying(lua_State* L) {
    Sound* s = GetSound(L, 1);
    lua_pushboolean(L, s && MIX_TrackPlaying(s->track));
    return 1;
}
static int a_setVolume(lua_State* L) {
    Sound* s = GetSound(L, 1);
    if (s) { s->volume = (float)luaL_checknumber(L, 2); MIX_SetTrackGain(s->track, s->volume * GroupVolume(s->group)); }
    return 0;
}
static int a_setPitch(lua_State* L) {
    Sound* s = GetSound(L, 1);
    if (s) MIX_SetTrackFrequencyRatio(s->track, SDL_clamp((float)luaL_checknumber(L, 2), 0.05f, 20.0f));
    return 0;
}
static int a_setPan(lua_State* L) {
    Sound* s = GetSound(L, 1);
    if (s) ApplyPan(s->track, (float)luaL_checknumber(L, 2));
    return 0;
}
// forge.audio.move(id, x, y, z) - move a 3D sound
static int a_move(lua_State* L) {
    Sound* s = GetSound(L, 1);
    if (!s) return 0;
    s->spatial = true;
    s->pos[0] = (float)luaL_checknumber(L, 2); s->pos[1] = (float)luaL_checknumber(L, 3); s->pos[2] = (float)luaL_checknumber(L, 4);
    UpdateSpatial(*s);
    return 0;
}
// forge.audio.volume([v]) master volume; forge.audio.groupVolume(name [, v])
static int a_volume(lua_State* L) {
    if (!Ready()) { lua_pushnumber(L, 0); return 1; }
    if (lua_isnumber(L, 1)) MIX_SetMixerGain(gMixer, (float)lua_tonumber(L, 1));
    lua_pushnumber(L, MIX_GetMixerGain(gMixer));
    return 1;
}
static int a_groupVolume(lua_State* L) {
    std::string g = luaL_checkstring(L, 1);
    if (lua_isnumber(L, 2)) {
        gGroupVolume[g] = (float)lua_tonumber(L, 2);
        for (auto& [id, s] : gSounds)
            if (s.group == g) MIX_SetTrackGain(s.track, s.volume * gGroupVolume[g]);
    }
    lua_pushnumber(L, GroupVolume(g));
    return 1;
}
// forge.audio.duration(path) -> seconds
static int a_duration(lua_State* L) {
    if (!Ready()) return 0;
    std::string err;
    MIX_Audio* a = LoadAudio(luaL_checkstring(L, 1), false, err);
    if (!a) { lua_pushnil(L); return 1; }
    lua_pushnumber(L, (double)MIX_AudioFramesToMS(a, MIX_GetAudioDuration(a)) / 1000.0);
    return 1;
}

void RegisterLuaAudio(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"play", a_play}, {"music", a_music}, {"stopMusic", a_stopMusic}, {"tone", a_tone},
        {"stop", a_stop}, {"stopAll", a_stopAll}, {"pause", a_pause}, {"resume", a_resume},
        {"isPlaying", a_isPlaying}, {"setVolume", a_setVolume}, {"setPitch", a_setPitch}, {"setPan", a_setPan},
        {"move", a_move}, {"volume", a_volume}, {"groupVolume", a_groupVolume}, {"duration", a_duration},
        {nullptr, nullptr}};
    lua_getglobal(L, "forge");
    lua_newtable(L);
    luaL_setfuncs(L, fns, 0);
    lua_setfield(L, -2, "audio");
    lua_pop(L, 1);
}
