Gangstar: Miami Vindication for PC
v1.1.0 | Windows x64

This version fixes a crash after the intro when an XInput controller
was connected.

Getting started
---------------
1. Extract every file from the ZIP into a writable folder.
2. Put your complete GangstarMV.app folder beside GangstarMV.exe, or select
   it when prompted. Use the unmodified Mac 1.0.0 (i386) version.
3. Run GangstarMV.exe. On first launch the port verifies the game files
   and builds GMV.AOT64.exe locally. This can take a few extra seconds.
   Keep the Mac folder and the generated host in place. To select another
   copy, run GangstarMV.exe --choose.

The game is not included. No compiler or separate SDK installation is
required. Do not distribute your game files or the locally built host.

Requirements
------------
Windows 10 or 11 x64 with Media Foundation and H.264 support.
A Direct3D 12 GPU with Shader Model 6.0 and 4x MSAA.
Upscaling and frame generation depend on the GPU and driver.

Controls
--------
WASD          Move or drive
Shift         Sprint
F             Enter or leave a vehicle
Mouse         Look around
Right click   Aim
Left click    Fire
Alt           Release the cursor temporarily
Esc           Open the map or go back
Enter/Space   Confirm or advance dialogue

Settings and saves
------------------
Options > Video starts in windowed mode at 60 FPS with VSync on.
With no saved resolution, displays at least 1440 pixels tall default to
2560 x 1440. Other displays default to 1280 x 720. The four choices are
1280 x 720, 1920 x 1080, 2560 x 1440 and 3840 x 2160. Apply with OK.

Options > Graphics defaults to 4x MSAA, 16x anisotropic filtering,
2x NPC density and 2x draw distance. Enhanced reflections, dynamic
shadows, fog, day and night lighting, SSAO and bloom are on by default.
Upscaling and frame generation are off. Graphics changes save automatically.

Progress is saved at checkpoints. Back up UserData\saves before updating.
To upgrade, extract the new build to a fresh directory, then copy only
UserData\saves across. Let the new build create its own GMV.AOT64.exe.

This unofficial port is independent of Gameloft. Gameloft Live and More
Games are disabled. The full campaign has not been tested.
See LICENSE and the licenses folder for third-party credits and terms.

https://github.com/BossKnew/Gangstar-MV-PC-Port
