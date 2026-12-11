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

#include "frontend/source/gpu_info.hpp"
#include "frontend/source/app_log.hpp"

// Windows' <GL/gl.h> needs the WINGDIAPI/APIENTRY macros from <windows.h>.
#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#endif
#ifdef __APPLE__
#  include <OpenGL/gl.h>
#else
#  include <GL/gl.h>
#endif

static GpuInfo s_info;

static std::string gl_string(GLenum name)
{
    const GLubyte* s = glGetString(name);
    return s ? reinterpret_cast<const char*>(s) : std::string();
}

void gpu_info_capture()
{
    s_info.renderer = gl_string(GL_RENDERER);
    s_info.vendor   = gl_string(GL_VENDOR);
    s_info.version  = gl_string(GL_VERSION);
    gcs_log("rendering on %s (%s, OpenGL %s)",
            s_info.renderer.empty() ? "an unnamed GPU" : s_info.renderer.c_str(),
            s_info.vendor.c_str(), s_info.version.c_str());
}

const GpuInfo& gpu_info() { return s_info; }
