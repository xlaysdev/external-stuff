Build (Windows, VS 2022 x64, CMake >= 3.24, needs internet once for ImGui v1.91.5):
  cmake -S . -B build -G "Visual Studio 17 2022" -A x64
  cmake --build build --config Release --target rbx-esp
Core test (any OS):  cmake -S . -B build && cmake --build build --target test_core && build/test_core
Run:  rbx-esp.exe --probe     (check offsets/layout first)
      rbx-esp.exe --fov 70    (overlay, END quits)
