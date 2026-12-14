// Forge Builder engine - 3D renderer (Google Filament)
#pragma once
#include <string>
struct lua_State;

bool R3D_Init(SDL_Window* window, const std::string& backend);   // creates Filament + overlay
void R3D_Shutdown();
void R3D_Resize(int w, int h);
void R3D_Update(float dt);                                        // animations
void R3D_Render(bool overlayUsed);                                // draws 3D + 2D overlay, presents
void R3D_RequestScreenshot(const std::string& fullPath);
bool R3D_ShotPending();
void R3D_ResetScene();                                            // called when scripts reload
void R3D_SetBackground(float r, float g, float b, float a);
void RegisterLua3D(lua_State* L);
void R3D_WorldToListener(const float world[3], float out[3]);   // camera-relative position for 3D sound
