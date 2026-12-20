# AC:FA Launch Protocol

Always follow these three rules when launching `acfa.exe` for the user:

1. **Always pass required CLI flags** (matching `launcher/src/launcher_window.cpp`):
   - `--config_file="d:\AC For Answer PC port\out\build\win-amd64\Release\acfa.toml"`
   - `--game_data_root="d:\AC For Answer PC port\assets"`
   - Launching `acfa.exe` bare immediately aborts with `E core: title failed: --game_data_root was not provided`.

2. **Always use `Start-Process ... -Wait` with `IsDaemon: true` + `BypassSandbox: true`**:
   - **Why `& ".\acfa.exe"` fails**: `acfa.exe` is built with the `WIN32` GUI subsystem (`add_executable(acfa WIN32 ...)`), so PowerShell returns immediately (~10 ms) with exit code `0` without waiting. Once the shell exits, `run_command`'s Job Object cleanup kills `acfa.exe` mid-startup (leaving 0-byte `acfa_*.log` files), even when `IsDaemon: true`.
   - **Why `Start-Process` without `-Wait` fails**: Same reason — the shell exits immediately and Job Object cleanup kills the child.
   - **Verified working command** (`run_command` with `BypassSandbox: true`, `IsDaemon: true`, `WaitMsBeforeAsync: 3000`):
     ```powershell
     # allow-shell
     Start-Process -FilePath "d:\AC For Answer PC port\out\build\win-amd64\Release\acfa.exe" -ArgumentList '--config_file="d:\AC For Answer PC port\out\build\win-amd64\Release\acfa.toml"','--game_data_root="d:\AC For Answer PC port\assets"' -WorkingDirectory "d:\AC For Answer PC port\out\build\win-amd64\Release" -Wait
     ```

3. **Always verify in a *separate* command after launch returns**:
   - Never trust a `Get-Process` check inside the same command that launched `acfa.exe`.
   - In a separate `fastsh` `run_batch` call, verify:
     - `tasklist /FI "IMAGENAME eq acfa.exe"` shows `acfa.exe` still running with substantial memory usage (> 100 MB, proving XEX/D3D12 loaded).
     - The newest `out/build/win-amd64/Release/logs/acfa_*.log` contains `AcfaRenderFoundation: Initialized` and zero `title failed:` lines.
