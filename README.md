<p align="center">
  <img width="600" height="290" alt="banoipatch" src="https://github.com/user-attachments/assets/9f52505e-8053-4880-ab1d-ee6c6f249863" />
</p>


<p align="center">
  A mod to fix a large amount of issues with Dead Island (2011)
</p>

# Features 

## PS4/5 controller
Example
## Anisotropic Filtering
Forced 16x anisotropic filtering, improving texture quality.
## (Optional) Improved Draw Distance
Vastly improved draw distance and pop in, at the cost of performance and some minor visual issues in some maps.

<div align="center">
  <table>
    <tr>
      <td width="10%"><img style="width:100%" src="Assets/drawdistancelow.png"></td>
      <td width="10%"><img style="width:100%" src="Assets/drawdistancehigh.png"></td>
    </tr>
    <tr>
      <td align="center">Vanilla</td>
      <td align="center">Increased</td>
    </tr>
  </table>
</div>

## Audio Issues Fixed
Fixed the awful audio screeching by capping the audio sample rate to 48000Hz.

## Increased FOV
Allows you to increase or decrease the FOV using the + or - keys in game, or set it in the `BanoiPatch.ini`.
<div align="center">
  <table>
    <tr>
      <td width="10%"><img style="width:100%" src="Assets/fov1.png"></td>
      <td width="10%"><img style="width:100%" src="Assets/fov2.png"></td>
    </tr>
    <tr>
      <td align="center">Vanilla FOV</td>
      <td align="center">1.2 FOV</td>
    </tr>
  </table>
</div>

## Removed DirectInput Controller Support
Disables legacy DirectInput controller handling, reducing stuttering and improving startup times.

## Fixed Menu Mouse Input
The low sensitivity on menus at resolutions above 720p are now fixed.

## (Optional) Developer Menu
Enables the developer menu without having to replace the `game_x86_rwdi.dll`.

## (Optional) FXAA Anti-Aliasing
Adds FXAA anti-aliasing as well as a optional AMD CAS sharpness filter.

## (Optional) Improved Shadow Quality
All static objects are now included in shadow maps, along with generally improved quality.
<div align="center">
  <table>
    <tr>
      <td width="10%"><img style="width:100%" src="Assets/shadowlow.png"></td>
      <td width="10%"><img style="width:100%" src="Assets/shadowhigh.png"></td>
    </tr>
    <tr>
      <td align="center">Vanilla</td>
      <td align="center">BanoiPatch</td>
    </tr>
  </table>
</div>

## Screenshot Hotkey
Allows you to take screenshots using the F5 key, screenshots will be saved in either `Dead Island\DI\out\ScreenShots` or `Documents\deadisland\out\ScreenShots`

## Fix for 32 thread CPUs
The game has a chance to crash when using CPUs with 32 threads, it has been patched.

## ASI Loader
Automatically loads .asi plugins, which are just renamed DLLs.
  

## Improved Shadow Draw Distance
Doubles the shadow draw distance

<div align="center">
  <table>
    <tr>
      <td width="10%"><img style="width:100%" src="Assets/standardshadowdrawdistance.png"></td>
      <td width="10%"><img style="width:100%" src="Assets/increasedshadowdrawdistance.png"></td>
    </tr>
    <tr>
      <td align="center">Vanilla</td>
      <td align="center">BanoiPatch</td>
    </tr>
  </table>
</div>

## Increased Shadow Count
Increases the shadow count from 3 to 9.

<div align="center">
  <table>
    <tr>
      <td width="10%"><img style="width:100%" src="Assets/3shadowcount.png"></td>
      <td width="10%"><img style="width:100%" src="Assets/9shadowcount.png"></td>
    </tr>
    <tr>
      <td align="center">Vanilla</td>
      <td align="center">BanoiPatch</td>
    </tr>
  </table>
</div>

# Install Guide

> [!NOTE]  
> Requires Dead Island: Game of the Year Edition (1.3)
> 
> Requires at least Windows 7 SP1 x86, though may work on older
>
> **Download** [BanoiPatch](https://github.com/seamusduncmcgrath/BanoiPatch/releases/latest/download/xinput1_3.dll)
> 
> Simply add the xinput1_3.dll file into the game folder next to `DeadIslandGame.exe`.

> [!WARNING]
Does not support the Definitive Edition, only the original. 


# Config File
Optional BanoiPatch settings can be enabled or adjusted using `BanoiPatch.ini`. Create this file in the game directory and add the following:

```ini
[Settings]

;You can change the FOV multipler with this, I recommend 1.2
FOVMultiplier=1.0

;Enables the developer menu
EnableDevMenu=1

;All static objects are now included in shadow maps, along with generally improved quality
ImprovedShadows=1

;Vastly improves draw distance, though some maps have visual issues with it
ImproveDrawDistance=0

;Uses a different method to increase draw distance, doesn't reduce pop in as much but has no issues
SafeIncreaseDrawDistance=1

;Adds proper borders to windowed mode
FixWindowed=0

;Enables FXAA anti-aliasing. It's fairly blurry so I recommend enabling CAS with a value of 0.7
EnableFXAA=0

;Enables the AMD CAS sharpening filter
EnableCAS=0

;Controls how sharp the AMD CAS filter is
CAS-Sharpness=0.7

;Increases the shadow draw distance
IncreaseShadowDistace=1

;Sets the shadow count to 9 (up from 3)
IncreaseShadowCount=1
```

## Credits
- [SDL3](https://github.com/libsdl-org/SDL) for the PS4/PS5 and switch controller support.
- [MinHook](https://github.com/tsudakageyu/minhook) for hooking.
- [12brendon34](https://github.com/12brendon34) for general help.
