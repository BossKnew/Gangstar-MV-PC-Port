# Windows release ZIP

Run the following command in PowerShell 7.4 or later from the repository root. Use the [source build prerequisites](../README.md#build) and install **both** optional SDKs for this package. The regular local build works without them.

```powershell
.\Build.ps1 -Portable -Test
```

Use `-Bundle` to select your Mac 1.0.0 app and `-SdkRoot` to select the directory containing `FidelityFX-SDK-2.4.0` and `XeSS-SDK-3.0.2`. The output is `dist\GangstarMV-PC-1.0.1-Windows-x64.zip`. Only this ZIP is meant for distribution. Keep the build tree, the game files and the local `GMV.AOT64.exe` private.

## How the first launch works

1. The build links the Windows host twice, using the same C++ and assembly objects. The reference build uses the local translation. The second link uses placeholders for the code and address table.
2. [layout.rs](../rust/layout.rs) removes the placeholders. [Verify-Layout.ps1](Verify-Layout.ps1) compares the remaining parts with the reference build, accounting for linker timestamps. The portable launcher embeds those game-free parts, a reference digest and the Rust translator.
3. At launch, the port verifies the player's Mac bundle. It generates the missing code and address table locally, checks the complete output against the reference digest and saves it next to the launcher. Later launches validate and reuse the host. A mismatched host is left untouched.

[Package.ps1](Package.ps1) selects only the portable launcher, runtime libraries, documentation and licenses. With `-Test`, the build checks each file after extraction, rejects a missing bundle and a mismatched host, verifies read-only inspection, starts the menu twice and runs the Direct3D 12 and IPC self-test.
