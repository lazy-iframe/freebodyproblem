/**************************************************************************
 * Copyright (C) 2026  The Free Body Problem contributors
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

#include "backend/swash/gcs_shell.hpp"

#include "backend/swash/scripts.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

static int failures = 0;
static void check(bool ok, const char* what)
{
    if (ok) return;
    std::printf("FAIL  %s\n", what);
    ++failures;
}

int main()
{
    const fs::path root = fs::temp_directory_path() / "fbp_scripts_test";
    fs::remove_all(root);
    const fs::path    dir    = root / "scripts";
    const std::string folder = dir.string();
    const auto write = [](const fs::path& p, const std::string& text) { std::ofstream(p, std::ios::binary) << text; };

    check(!script_read(folder, "a").error.empty(), "no folder, no script");
    check(scripts_in(folder).names.empty() && scripts_in(folder).error.empty() && fs::is_directory(dir), "makes the folder");

    write(dir / "survey.swash", "land\r\n");
    write(dir / "north field.SWASH", "\xEF\xBB\xBFrtl");
    write(dir / "notes.txt", "x");
    write(dir / "big.swash", std::string(300 * 1024, '#'));
    write(root / "outside.swash", "arm");
    fs::create_directories(dir / "folder.swash");

    check(scripts_in(folder).names == std::vector<std::string>{ "big", "north field", "survey" }, "lists them, sorted");
    check(script_read(folder, "survey").text == "land\r\n", "by name");
    check(script_read(folder, "survey.swash").text == "land\r\n", "or by file name");
    check(script_read(folder, "north field").text == "rtl", "without a byte order mark");
    check(script_read(folder, "big").error.find("too large") != std::string::npos, "not a huge one");
    for (const char* n : { "", ".", "..", "../outside", "../outside.swash", "folder", "notes", "notes.txt", "none" })
        check(!script_read(folder, n).error.empty() && script_read(folder, n).text.empty(), n);
    check(!script_read(folder, (root / "outside.swash").string()).error.empty(), "nor by a path");

    write(root / "file", "");
    check(!scripts_in((root / "file").string()).error.empty(), "a folder that cannot be looked in");
    fs::remove_all(root);
    if (!failures) std::puts("ok");
    return failures ? 1 : 0;
}
