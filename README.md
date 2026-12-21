# BorderlessDE (`borderless-dide`)

A lean 64-bit *Dead Island: Definitive Edition* port of [BanoiPatch](https://github.com/seamusduncmcgrath/BanoiPatch) implementing **Windowed Borderless mode** with focus, Alt-Tab, and cursor clipping fixes.

- **Proxy DLL:** `xinput1_3.dll` (loaded automatically via `engine_x64_rwdi.dll`; leaves `winmm.dll` free for ASI loaders).
- **Zero game reverse engineering:** Pure documented Win32 + DXGI hooks (no hardcoded offsets or byte patterns).
- **Static CRT (`/MT`):** No extra Visual C++ Redistributable required.
- **No loader-lock deadlocks:** `DllMain` only spawns a worker thread; D3D11/DXGI probing and real `xinput1_3.dll` loading never run inside `DllMain`.

## Configuration (`BorderlessDE.ini`)

Placed alongside `xinput1_3.dll`:

```ini
[BorderlessDE]
; Enable or disable borderless windowed mode (1 = enabled, 0 = proxy passthrough only)
Enabled=1

; Target monitor index (0 = primary monitor, 1+ = secondary monitors)
MonitorIndex=0

; Optional DXGI flip-discard override when MSAA is disabled (SampleDesc.Count == 1)
ForceFlipModel=0

; Write diagnostic output to BorderlessDE.log next to xinput1_3.dll (1 = enabled, 0 = disabled)
Logging=1
```

## Building via GitHub Actions

This branch builds and verifies `xinput1_3.dll` automatically on `windows-latest` using MSVC x64 + Ninja (`.github/workflows/build.yml`).

1. Push the branch:
   ```sh
   git push -u origin borderless-dide
   ```
2. Watch the workflow run on GitHub under **Actions → Build BorderlessDE (x64)**, or via GitHub CLI:
   ```sh
   gh run watch
   ```
   You can also trigger a build manually anytime via **Actions → Build BorderlessDE (x64) → Run workflow** (`workflow_dispatch`).
3. Download the **`BorderlessDE-x64`** artifact (contains `xinput1_3.dll` and `BorderlessDE.ini`). Debug symbols are uploaded separately as **`BorderlessDE-x64-symbols`** (`xinput1_3.pdb`).

## In-Game Installation & Testing

1. Extract `xinput1_3.dll` and `BorderlessDE.ini` into your DI:DE game folder next to `DeadIslandGame.exe`.
2. Launch the game and set the in-game display mode to **Fullscreen** (DXGI fullscreen transitions are intercepted and converted to borderless windowed on the selected monitor).
3. Test **Alt+Tab**, **Alt+Enter**, and multi-monitor cursor release/return.
4. Check `BorderlessDE.log` next to `DeadIslandGame.exe` for confirmation lines:
   - `BorderlessDE (x64) starting — Enabled=1 MonitorIndex=0 ForceFlipModel=0 Logging=1`
   - `Target monitor 0 (of N): rect=(...) size=...`
   - `BorderlessDE initialized successfully; hooks active.`
   - `Borderless swapchain created (Windowed=TRUE, MWA_NO_ALT_ENTER, ...)`
   - `Blocked SetFullscreenState(TRUE) -> S_OK` (when the game attempts exclusive fullscreen)

## Credits

- [BanoiPatch](https://github.com/seamusduncmcgrath/BanoiPatch) for the original reference repository.
- [MinHook](https://github.com/tsudakageyu/minhook) for x64 API/vtable hooking (`libs/MinHook/`).
