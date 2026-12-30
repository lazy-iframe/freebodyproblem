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

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>
#include <vector>

#include "lib/text.hpp"

namespace fs = std::filesystem;

namespace {

constexpr const char*    EXTENSION = ".swash";
constexpr std::uintmax_t SIZE_MAX_B = 256 * 1024;   // no script is; some other file might be

// UTF-8 on every platform, which path::string() is not.
std::string utf8(const fs::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

struct Found { std::string name; fs::path path; };

std::vector<Found> find(const std::string& folder, std::error_code& ec)
{
    std::vector<Found> out;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code skip;   // one that cannot be looked at is left out
        const fs::path& p = it->path();
        if (it->is_regular_file(skip) && text_lower(utf8(p.extension())) == EXTENSION)
            out.push_back({ utf8(p.stem()), p });
    }
    std::sort(out.begin(), out.end(), [](const Found& a, const Found& b) { return a.name < b.name; });
    return out;
}

} // namespace

swash::Scripts scripts_in(const std::string& folder)
{
    swash::Scripts  out;
    std::error_code ec;
    out.folder = folder;
    fs::create_directories(folder, ec);   // if it fails, so does looking in it
    for (Found& f : find(folder, ec)) out.names.push_back(std::move(f.name));
    if (ec) out.error = "Cannot look in " + folder + ": " + ec.message();
    return out;
}

swash::Script script_read(const std::string& folder, const std::string& name)
{
    std::error_code          ec;
    const std::vector<Found> all = find(folder, ec);
    // As it is listed, or with the .swash. The first goes first: there may be an a.swash.swash.
    auto it = std::find_if(all.begin(), all.end(), [&](const Found& f) { return f.name == name; });
    if (it == all.end())
        it = std::find_if(all.begin(), all.end(), [&](const Found& f) { return utf8(f.path.filename()) == name; });
    if (it == all.end()) return { {}, "There is no script \"" + name + "\" in " + folder + ". script list lists them" };

    const std::uintmax_t size = fs::file_size(it->path, ec);
    if (!ec && size > SIZE_MAX_B) return { {}, "\"" + name + "\" is too large for a script" };
    std::ifstream in(it->path, std::ios::binary);
    std::string   text{ std::istreambuf_iterator<char>(in), {} };
    if (ec || !in.is_open() || in.bad()) return { {}, "\"" + name + "\" cannot be read" };
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);   // some editors on Windows put it there
    return { std::move(text), {} };
}
