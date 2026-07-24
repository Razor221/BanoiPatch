//
// Created by Seamus on 20/06/2026.
//
#pragma once
namespace Config {
    extern float FOVMultiplier;
    extern bool ForceSOAllShadowMaps;
    extern bool enableDevMenu;
    extern bool SetScreenshotMode;
    extern bool FixWindowed;
    extern float CASSharpness;
    extern bool EnableFXAA;
    extern bool EnableCAS;
    extern bool IncreaseShadowDistace;
    extern bool IncreaseShadowCount;
    extern bool SafeIncreaseDrawDistance;
    void Load();
}
