#pragma once

// Runtime settings shared by the classic and remastered PowerSlave menus.
struct PSVideoConfig
{
    int width, height, bpp, fullscreen, borderless, vsync, maxfps, upscale;
};

PSVideoConfig PS_CurrentVideo();
int PS_WindowMode(PSVideoConfig const &config);
void PS_SetWindowMode(PSVideoConfig &config, int mode);
int PS_NextFps(int fps, int direction);
int PS_ApplyVideo(PSVideoConfig const &config);
float PS_MouseSensitivity(int axis);
void PS_SetMouseSensitivity(int axis, float value);
float PS_ControllerScale(int axis);
void PS_SetControllerScale(int axis, float value);
int PS_ControllerDeadzone(int axis);
void PS_SetControllerDeadzone(int axis, int value);
int PS_VolumePercent(int volume);
int PS_AdjustVolume(int volume, int direction);
void PS_SettingsMenu();
