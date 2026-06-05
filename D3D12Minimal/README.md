# D3D12Minimal - Custom Memory Allocator

A minimal D3D12 application with a custom GPU memory allocator.
Optimized for AMD FX-8350 + GTX 1050 Ti.

## Requirements
- Visual Studio 2022
- Windows 10 SDK (any recent version)
- x64 platform

## Files
```
D3D12Minimal/
├── D3D12Minimal.sln          ← Double-click to open in VS 2022
├── D3D12Minimal.vcxproj      ← Project file
├── include/
│   └── D3D12MemoryAllocator.h    ← Custom allocator header
└── src/
    ├── Main.cpp                   ← Entry point + D3D12 init
    └── D3D12MemoryAllocator.cpp   ← Allocator implementation
```

## Build Instructions

1. **Extract** the zip to your E: drive (e.g., `E:\D3D12Minimal\`)

2. **Double-click** `D3D12Minimal.sln` to open in Visual Studio 2022

3. **Set configuration** to `Debug | x64` (top toolbar)

4. **Build** with `Ctrl+Shift+B` or Build → Build Solution

5. **Run** with `F5` (Debug) or `Ctrl+F5` (Run without debugging)

## What It Does

- Initializes D3D12 with debug layer
- Finds your GPU (GTX 1050 Ti)
- Creates our custom memory allocator with 3 pools:
  - DEFAULT (GPU-only memory)
  - UPLOAD (CPU → GPU)
  - READBACK (GPU → CPU)
- Allocates a 1MB test buffer
- Displays allocation statistics in a window

## Expected Output

A window showing:
- GPU name and VRAM
- Allocator status
- Allocation offset/size
- Pool statistics

## Troubleshooting

**"Windows SDK not found"**
→ Run Visual Studio Installer → Modify → Install "Windows 10 SDK"

**Build errors about d3d12.h**
→ Make sure platform is set to x64, not x86 or Win32

**Application crashes on startup**
→ Make sure you have a D3D12-capable GPU (GTX 1050 Ti is fine)

---
Built for Sir BadWolf | VS 2022 | C++17 | One-shot build! 🎯
