# Sigil loadout

Sigil loadout for Granblue Fantasy Relink.

## Build requirement

1. CMake 4.2+

2. .NET 8 SDK

3. Node.js

4. pnpm

5. GO 1.27.0+

## Build Step

```powershell
cmake --preset vs2026
cmake --build --preset debug

ctest --preset debug
cmake --build --preset release

ctest --preset release
cmake --install out/build/vs2026 --config Release
```
