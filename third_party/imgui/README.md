# Dear ImGui provenance

These files were copied from the user-provided `Top-Kernel-main/app/src/main/core-native/{include,src}/ImGui` tree. The library identifies itself as Dear ImGui `1.93.0 WIP` / `IMGUI_VERSION_NUM 19294`.

Upstream: https://github.com/ocornut/imgui

`imgui.cpp` states `Copyright (c) 2014-2026 Omar Cornut` and `standard MIT License`. `LICENSE.txt` restores that standard MIT notice because the supplied project did not carry the separate upstream license file. Per-file notices in the ImGui and bundled stb sources are retained.

Only ImGui core and its OpenGL renderer are built here. Android input, Vulkan, FreeType, and project-specific menu/driver code are not copied into this directory. `IMGUI_IMPL_OPENGL_ES3` selects the Android GLES 3 backend.
