# Build verification â€” 2026-12-02

A clean build of this updated source snapshot was configured for Visual Studio 18 2026, Win32, Release, with RE5TP_PUBLIC=ON, MSVC 19.51 and Windows SDK 10.0.26100.0.

Commands:

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A Win32 -DRE5TP_PUBLIC=ON
cmake --build build --config Release --target RE5TrainerLoader RE5Trainer -- /nr:false /m:1 /v:minimal
```

Both targets built successfully: RE5TrainerLoader.exe and RE5Trainer.dll. One sscanf deprecation warning and a MinHook CMake compatibility warning did not prevent compilation. The modified MinHook hook.c was also rebuilt and linked successfully. No game or trainer is launched by this check. Compilation does not prove antivirus safety or byte-identical reproduction. Runtime model, animation and sound data are supplied separately in the release packages.
