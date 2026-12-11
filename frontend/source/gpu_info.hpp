/**************************************************************************
 * Copyright (C) 2026  Azhar Tanweer
 * Contact: azhar.tanweer404@gmail.com
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 **************************************************************************/

// frontend/source/gpu_info.hpp
//
// The GPU this app draws with, as the OpenGL driver names it, for the
// settings panel and the log. Which GPU that is is not the app's to choose:
// the system and driver pick it when the window opens (on a laptop with two,
// by the system's graphics settings for this app).

#pragma once
#include <string>

struct GpuInfo {
    std::string renderer;   // "NVIDIA GeForce RTX 3050 6GB Laptop GPU/PCIe/SSE2"
    std::string vendor;     // "NVIDIA Corporation"
    std::string version;    // "3.3.0 NVIDIA 580.95.05"
};

// Read from the current OpenGL context and logged. Once, on the GL thread,
// after the context is made current.
void gpu_info_capture();

// What gpu_info_capture() read; empty fields before it, or where the driver
// would not say.
const GpuInfo& gpu_info();
