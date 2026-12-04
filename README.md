# Sigil loadout

Made by OpenAI.

Inspired and Feeded by [GBFR Sigil Loadout](https://github.com/baagod/GBFR-Sigil-Loadout) and [GBFR Extra Sigil Slots](https://github.com/cajoxorize366-oss/GBFR-Extra-Sigil-Slots)

## Feature

1. Allow you equip more sigil without affecting the savegame. Not relay on inventory.
2. Edit data tables more conveniently.
3. Allow you activate more mastery skills and bonus without affecting the savegame.

## Build requirement

1. Visual Studio 2026 with C++ Desktop workload
2. CMake 4.2+
3. .NET 8 SDK

## Build

In root directory:

```powershell
cmake --preset vs2026
```

Then open the solution via Visual Studio and Build.

Or use command line:

Debug Build

```powershell
cmake --build --preset debug
```

Run debug test

```powershell
ctest --preset debug
```

Release Build

```powershell
cmake --build --preset release
```

Run release test

```powershell
ctest --preset release
```
