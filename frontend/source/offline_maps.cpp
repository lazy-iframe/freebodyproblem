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

// frontend/source/offline_maps.cpp
//
// The saved areas and their downloader. One download at a time, on a thread of
// its own with N_WORKERS fetchers under it: no more connections than a browser
// would open, as a provider asked for tiles harder than that is one that blocks
// the app. Coarsest zoom first, so an area stopped part way still covers
// its whole circle, only less sharply.

#include "frontend/source/offline_maps.hpp"
#include "frontend/source/cache_dir.hpp"

// The httplib CMake target already defines this; guard so the two definitions
// (empty here vs. 1 on the command line) do not collide.
#ifndef CPPHTTPLIB_OPENSSL_SUPPORT
#  define CPPHTTPLIB_OPENSSL_SUPPORT
#endif
#include "httplib.h"
#include "lib/geo.hpp"
#include "lib/tile_fetch.hpp"

#include "stb_image.h"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>

namespace {

using json   = nlohmann::json;
namespace fs = std::filesystem;

// As many connections as a web browser opens to one host: each tile is mostly
// waiting on the round trip, so fewer leaves the link idle.
constexpr int N_WORKERS = 6;

// Refusals in a row before the download gives up: the provider has said no, and
// asking it thousands more times is how an app gets blocked.
constexpr int MAX_REFUSALS = 8;

// For the estimate only. Satellite JPEGs run 10-40 KB; Terrarium PNGs are
// noisier and larger.
constexpr uint64_t IMAGERY_TILE_BYTES = 20 * 1024;
constexpr uint64_t TERRAIN_TILE_BYTES = 90 * 1024;

constexpr double PI = 3.14159265358979323846;

const char* layer_name(OfflineLayer l) { return l == OfflineLayer::Terrain ? "terrain" : "imagery"; }
const char* layer_ext(OfflineLayer l)  { return l == OfflineLayer::Terrain ? "png" : "jpg"; }

// ── Area geometry ─────────────────────────────────────────────────────────────

struct Bounds { double north, south, east, west; };

// The circle's bounding box. Not wrapped across the antimeridian: an area there
// stops at it.
Bounds area_bounds(double lat, double lon, double radius_m)
{
    const double dlat = radius_m / 111320.0;
    const double dlon = radius_m / (111320.0 * std::max(0.01, std::cos(lat * PI / 180.0)));
    return { std::min(lat + dlat,  GEO_MERCATOR_MAX_LAT), std::max(lat - dlat, -GEO_MERCATOR_MAX_LAT),
             std::min(lon + dlon,  180.0),                std::max(lon - dlon, -180.0) };
}

struct TileRange { int x0, y0, x1, y1; };

TileRange tile_range(const Bounds& b, int z)
{
    const int last = (1 << z) - 1;
    double tx, ty;
    TileRange r{};
    geo_to_tile(b.north, b.west, z, tx, ty);
    r.x0 = std::clamp((int)std::floor(tx), 0, last);
    r.y0 = std::clamp((int)std::floor(ty), 0, last);
    geo_to_tile(b.south, b.east, z, tx, ty);
    r.x1 = std::clamp((int)std::floor(tx), 0, last);
    r.y1 = std::clamp((int)std::floor(ty), 0, last);
    return r;
}

// Whether any of the tile is within the circle: its nearest point to the centre.
bool tile_in_circle(double lat, double lon, double radius_m, int z, int x, int y)
{
    double n, w, s, e;
    geo_from_tile(x, y, z, n, w);
    geo_from_tile(x + 1, y + 1, z, s, e);
    const double plat = std::clamp(lat, s, n);
    const double plon = std::clamp(lon, w, e);
    return geo_rough_distance_m(lat, lon, plat, plon) <= radius_m;
}

template <class Fn>
void for_each_tile(double lat, double lon, double radius_m, int max_zoom, Fn&& fn)
{
    const Bounds b = area_bounds(lat, lon, radius_m);
    for (int z = 0; z <= max_zoom; ++z) {
        const TileRange r = tile_range(b, z);
        for (int y = r.y0; y <= r.y1; ++y)
            for (int x = r.x0; x <= r.x1; ++x)
                if (tile_in_circle(lat, lon, radius_m, z, x, y)) fn(z, x, y);
    }
}

// ── Saved areas ───────────────────────────────────────────────────────────────

struct Layer {
    OfflineLayer kind;
    std::string  subdir;    // the source's cache folder; may be empty
    int          max_zoom;
};

struct Region {
    OfflineRegion      info;
    std::string        dir;
    std::vector<Layer> layers;
    Bounds             bounds;
};

std::mutex          g_mtx;        // g_root and g_regions
std::string         g_root;
std::vector<Region> g_regions;

std::string layer_dir(const std::string& region_dir, OfflineLayer kind, const std::string& subdir)
{
    return region_dir + "/" + layer_name(kind) + (subdir.empty() ? "" : "/" + subdir);
}

json manifest(const Region& r)
{
    json layers = json::array();
    for (const Layer& l : r.layers)
        layers.push_back({ { "kind", layer_name(l.kind) }, { "subdir", l.subdir }, { "max_zoom", l.max_zoom } });
    return {
        { "version",   1 },
        { "name",      r.info.name },
        { "lat",       r.info.lat },
        { "lon",       r.info.lon },
        { "radius_km", r.info.radius_km },
        { "max_zoom",  r.info.max_zoom },
        { "source",    r.info.source },
        { "tiles",     r.info.tiles },
        { "failed",    r.info.failed },
        { "bytes",     r.info.bytes },
        { "complete",  r.info.complete },
        { "layers",    layers },
    };
}

bool write_manifest(const Region& r)
{
    const std::string path = r.dir + "/region.json";
    const std::string tmp  = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << manifest(r).dump(2);
        if (!f) return false;
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);   // whole or not at all: a crash mid-write leaves the old one
    return !ec;
}

bool read_manifest(const fs::path& dir, Region& out)
{
    std::ifstream f(dir / "region.json");
    if (!f) return false;
    try {
        const json j = json::parse(f);
        out.dir            = dir.string();
        out.info.id        = dir.filename().string();
        out.info.name      = j.value("name", out.info.id);
        out.info.lat       = j.at("lat").get<double>();
        out.info.lon       = j.at("lon").get<double>();
        out.info.radius_km = j.at("radius_km").get<double>();
        out.info.max_zoom  = j.value("max_zoom", 0);
        out.info.source    = j.value("source", "");
        out.info.tiles     = j.value("tiles", 0);
        out.info.failed    = j.value("failed", 0);
        out.info.bytes     = j.value("bytes", (uint64_t)0);
        out.info.complete  = j.value("complete", false);
        for (const json& l : j.at("layers"))
            out.layers.push_back({ l.at("kind").get<std::string>() == "terrain" ? OfflineLayer::Terrain
                                                                                : OfflineLayer::Imagery,
                                   l.value("subdir", ""), l.at("max_zoom").get<int>() });
    } catch (const std::exception&) {
        return false;
    }
    out.bounds = area_bounds(out.info.lat, out.info.lon, out.info.radius_km * 1000.0);
    return true;
}

// A folder's files removed off the UI thread: an area is tens of thousands of
// them. Renamed first, so a removal cut short by exit is not read as an area.
void remove_in_background(const std::string& dir)
{
    std::error_code ec;
    const std::string doomed = dir + ".deleting";
    fs::rename(dir, doomed, ec);
    const std::string target = ec ? dir : doomed;
    std::thread([target] { std::error_code e; fs::remove_all(target, e); }).detach();
}

// ── Download ──────────────────────────────────────────────────────────────────

// One layer's source: where to ask, where the cache may already have it, and
// where it is saved.
struct Fetch {
    OfflineLayer kind;
    std::string  url;         // {z} {x} {y}, maybe {s}
    std::string  cache_dir;
    std::string  out_dir;
    bool         gibs = false;   // may answer with a blank tile, see tiles.cpp
};

struct Item { int fetch, z, x, y; };

std::mutex      g_dl_mtx;     // g_thread, g_prog's strings
std::thread     g_thread;
OfflineProgress g_prog;       // the strings, and running; the counts are below

std::atomic<bool>     g_running{false};
std::atomic<bool>     g_cancel{false};     // by the operator: the area is deleted
std::atomic<bool>     g_shutdown{false};   // at exit: the area is kept
std::atomic<int>      g_total{0}, g_done{0}, g_failed{0};
std::atomic<uint64_t> g_bytes{0};

std::string source_label(const TileSourceConfig& c)
{
    std::string s = tile_provider_label(c.provider);
    if (c.provider == TileProvider::NasaGibs)
        s += std::string(" \xc2\xb7 ") + tile_gibs_layer(c.gibs_layer).label;
    else if (tile_provider_has_kinds(c.provider))
        s += std::string(" \xc2\xb7 ") + tile_kind_label(c.kind);
    return s;
}

bool save_file(const std::string& path, const void* data, size_t size)
{
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(static_cast<const char*>(data), (std::streamsize)size);
    return (bool)f;
}

// Whether the bytes are a tile worth keeping: an image, and for terrain one of
// the sizes terrain.cpp reads. An error page served with 200 is not.
bool tile_ok(OfflineLayer kind, const std::string& body)
{
    int w, h, ch;
    if (!stbi_info_from_memory(reinterpret_cast<const stbi_uc*>(body.data()), (int)body.size(), &w, &h, &ch))
        return false;
    if (kind == OfflineLayer::Terrain)
        return w == h && (w == TERRAIN_TILE_PX || w == 2 * TERRAIN_TILE_PX);
    return w > 0 && h > 0;
}

// All transparent or all black: GIBS's empty tile.
bool tile_blank(const std::string& body)
{
    int w, h, ch;
    stbi_uc* px = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(body.data()),
                                        (int)body.size(), &w, &h, &ch, 4);
    if (!px) return false;
    bool transparent = true, black = true;
    for (size_t i = 0; i + 3 < (size_t)w * h * 4 && (transparent || black); i += 4) {
        if (px[i + 3] != 0) transparent = false;
        if (px[i] > 2 || px[i + 1] > 2 || px[i + 2] > 2) black = false;
    }
    stbi_image_free(px);
    return transparent || black;
}

void set_result(const std::string& text, bool ok)
{
    std::lock_guard<std::mutex> lk(g_dl_mtx);
    g_prog.result    = text;
    g_prog.result_ok = ok;
}

std::string mb(uint64_t bytes)
{
    char b[32];
    snprintf(b, sizeof(b), "%.0f MB", (double)bytes / (1024.0 * 1024.0));
    return b;
}

void run_download(OfflineRequest req, Region region, std::vector<Fetch> fetches, std::vector<Item> items)
{
    std::atomic<size_t> next{0};
    std::atomic<int>    refusals{0};
    std::atomic<bool>   abort{false};
    std::mutex          abort_mtx;
    std::string         abort_reason;

    const auto give_up = [&](const std::string& why) {
        std::lock_guard<std::mutex> lk(abort_mtx);
        if (abort_reason.empty()) abort_reason = why;
        abort = true;
    };
    const auto stopped = [&] { return abort || g_cancel || g_shutdown; };

    const auto worker = [&](int index) {
        // One connection per host; the base and its overlay may be on two.
        std::map<std::string, std::unique_ptr<httplib::Client>> clients;

        for (size_t i; !stopped() && (i = next.fetch_add(1)) < items.size();) {
            const Item&  it = items[i];
            const Fetch& f  = fetches[it.fetch];
            const char*  ext = layer_ext(f.kind);
            const std::string out = tile_cache_file(f.out_dir, it.z, it.x, it.y, ext);

            // Already there: an area downloaded again over itself, say.
            std::error_code ec;
            if (const auto sz = fs::file_size(out, ec); !ec && sz > 0) {
                g_bytes += sz;
                ++g_done;
                continue;
            }

            // Already seen on the map: no need to ask the provider again.
            const std::vector<uint8_t> cached = tile_disk_load(tile_cache_file(f.cache_dir, it.z, it.x, it.y, ext));
            if (!cached.empty() && tile_ok(f.kind, std::string(cached.begin(), cached.end()))) {
                if (!save_file(out, cached.data(), cached.size())) {
                    give_up("Could not write to " + region.dir);
                    break;
                }
                g_bytes += cached.size();
                ++g_done;
                continue;
            }

            std::string url = f.url;
            for (size_t p; (p = url.find("{s}")) != std::string::npos;)
                url.replace(p, 3, std::to_string(index % 4));
            const TileUrl u = tile_url_split(url);
            auto& cli = clients[u.host];
            if (!cli) cli = tile_http_client(u.host, f.kind == OfflineLayer::Terrain
                                                         ? GCS_USER_AGENT : tile_user_agent(u.host));
            const std::string path = tile_url_fill(u.path, it.z, it.x, it.y);

            httplib::Result res = cli->Get(path);
            for (int retry = 0; retry < 2 && !stopped(); ++retry) {
                const bool transient = !res || res->status >= 500 || res->status == 429;
                const bool blank     = f.gibs && res && res->status == 200 && tile_blank(res->body);
                if (!transient && !blank) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(transient ? 1000 : 200));
                res = cli->Get(path);
            }

            if (!res) { ++g_failed; continue; }
            const int st = res->status;
            if (st == 401 || st == 403 || st == 429 || st == 498 || st == 499) {
                ++g_failed;
                if (++refusals >= MAX_REFUSALS)
                    give_up(st == 429 ? "The map source asked to slow down (HTTP 429)"
                                      : "The map source refused the download (HTTP " + std::to_string(st) + ")");
                continue;
            }
            if (st == 400 || st == 404 || st == 204) { ++g_done; continue; }   // it has none there
            if (st != 200 || !tile_ok(f.kind, res->body)) { ++g_failed; continue; }
            refusals = 0;

            // A blank GIBS tile is no imagery, not a tile of it.
            if (f.gibs && tile_blank(res->body)) { ++g_done; continue; }

            if (!save_file(out, res->body.data(), res->body.size())) {
                give_up("Could not write to " + region.dir);
                break;
            }
            g_bytes += res->body.size();
            ++g_done;
        }
    };

    std::vector<std::thread> workers;
    for (int i = 0; i < N_WORKERS; ++i) workers.emplace_back(worker, i);
    for (auto& t : workers) t.join();

    if (g_cancel && !g_shutdown) {
        std::error_code ec;
        fs::remove_all(region.dir, ec);
        set_result("Download of \"" + req.name + "\" cancelled; nothing kept", true);
        g_running = false;
        return;
    }

    region.info.tiles    = g_done.load();
    region.info.failed   = g_failed.load() + (int)(items.size() - std::min(items.size(), (size_t)(g_done + g_failed)));
    region.info.bytes    = g_bytes.load();
    region.info.complete = region.info.failed == 0;
    write_manifest(region);

    {
        std::lock_guard<std::mutex> lk(g_mtx);
        if (fs::path(region.dir).parent_path() == fs::path(g_root)) {
            g_regions.erase(std::remove_if(g_regions.begin(), g_regions.end(),
                                           [&](const Region& r) { return r.info.id == region.info.id; }),
                            g_regions.end());
            g_regions.push_back(region);
        }
    }

    if (abort) {
        std::lock_guard<std::mutex> lk(abort_mtx);
        set_result(abort_reason + ". \"" + req.name + "\" kept as far as it got.", false);
    } else if (region.info.failed > 0) {
        set_result("Saved \"" + req.name + "\", " + mb(region.info.bytes) + ", but " +
                   std::to_string(region.info.failed) + " tiles could not be had", false);
    } else {
        set_result("Saved \"" + req.name + "\": " + std::to_string(region.info.tiles) + " tiles, " +
                   mb(region.info.bytes), true);
    }
    g_running = false;
}

} // namespace

// ── Public ────────────────────────────────────────────────────────────────────

void offline_maps_set_root(const std::string& dir)
{
    std::vector<Region> found;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_directory(ec)) continue;
        const std::string name = it->path().filename().string();
        if (name.size() > 9 && name.compare(name.size() - 9, 9, ".deleting") == 0) {
            remove_in_background(it->path().string());   // one cut short last time
            continue;
        }
        Region r;
        if (read_manifest(it->path(), r)) found.push_back(std::move(r));
    }
    std::sort(found.begin(), found.end(),
              [](const Region& a, const Region& b) { return a.info.name < b.info.name; });

    std::lock_guard<std::mutex> lk(g_mtx);
    g_root    = dir;
    g_regions = std::move(found);
}

std::vector<OfflineRegion> offline_regions()
{
    std::lock_guard<std::mutex> lk(g_mtx);
    std::vector<OfflineRegion> out;
    for (const Region& r : g_regions) out.push_back(r.info);
    return out;
}

void offline_region_delete(const std::string& id)
{
    std::string dir;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        const auto it = std::find_if(g_regions.begin(), g_regions.end(),
                                     [&](const Region& r) { return r.info.id == id; });
        if (it == g_regions.end()) return;
        dir = it->dir;
        g_regions.erase(it);
    }
    remove_in_background(dir);
}

const char* offline_source_problem(const TileSourceConfig& c)
{
    if (const char* p = tile_source_problem(c)) return p;
    if (c.provider == TileProvider::OpenStreetMap)
        return "OpenStreetMap's tile policy forbids downloading areas for offline use. "
               "Choose another map source to save one.";
    std::string subdir;
    if (!tile_source_cache_dir(c, subdir))
        return "Google's Map Tiles API does not allow its tiles to be stored. "
               "Choose another map source to save an area.";
    return nullptr;
}

int offline_source_max_zoom(const TileSourceConfig& c)
{
    return std::min(OFFLINE_MAX_ZOOM, tile_source_max_zoom(c));
}

OfflineEstimate offline_estimate(const OfflineRequest& r)
{
    OfflineEstimate e;
    const double radius_m = std::clamp(r.radius_km, 0.1, OFFLINE_MAX_RADIUS_KM) * 1000.0;
    const int    max_zoom = std::min(r.max_zoom, offline_source_max_zoom(r.imagery));
    for_each_tile(r.lat, r.lon, radius_m, max_zoom, [&](int, int, int) { ++e.imagery_tiles; });
    if (!tile_source_overlay_template(r.imagery).empty()) e.imagery_tiles *= 2;
    for_each_tile(r.lat, r.lon, radius_m, OFFLINE_TERRAIN_ZOOM, [&](int, int, int) { ++e.terrain_tiles; });
    e.bytes = (uint64_t)e.imagery_tiles * IMAGERY_TILE_BYTES + (uint64_t)e.terrain_tiles * TERRAIN_TILE_BYTES;
    return e;
}

bool offline_download_start(const OfflineRequest& req_in)
{
    std::lock_guard<std::mutex> dl(g_dl_mtx);
    if (g_running) return false;
    if (g_thread.joinable()) g_thread.join();   // the last one, finished

    const auto refuse = [&](const std::string& why) {
        g_prog.result    = why;
        g_prog.result_ok = false;
        return false;
    };

    OfflineRequest req = req_in;
    req.radius_km = std::clamp(req.radius_km, 0.1, OFFLINE_MAX_RADIUS_KM);
    req.max_zoom  = std::clamp(req.max_zoom, 0, offline_source_max_zoom(req.imagery));
    if (req.name.empty()) req.name = "Area";
    if (!std::isfinite(req.lat) || !std::isfinite(req.lon) || std::fabs(req.lat) > GEO_MERCATOR_MAX_LAT ||
        std::fabs(req.lon) > 180.0)
        return refuse("The centre is not a place on the map");
    if (const char* p = offline_source_problem(req.imagery)) return refuse(p);

    std::string root;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        root = g_root;
    }
    if (root.empty()) return refuse("No folder to save areas in");

    // A folder name of its own: the time, and a number if that is taken.
    std::string id = "area-" + std::to_string((long long)std::time(nullptr));
    {
        std::error_code ec;
        for (int n = 2; fs::exists(root + "/" + id, ec); ++n)
            id = "area-" + std::to_string((long long)std::time(nullptr)) + "-" + std::to_string(n);
    }

    Region region;
    region.dir            = root + "/" + id;
    region.info.id        = id;
    region.info.name      = req.name;
    region.info.lat       = req.lat;
    region.info.lon       = req.lon;
    region.info.radius_km = req.radius_km;
    region.info.max_zoom  = req.max_zoom;
    region.info.source    = source_label(req.imagery);
    region.bounds         = area_bounds(req.lat, req.lon, req.radius_km * 1000.0);

    // The layers, each with where its tiles come from and go.
    std::vector<Fetch> fetches;
    const std::string tiles_cache = app_cache_dir("tiles");
    const auto sub = [](const std::string& base, const std::string& s) {
        return s.empty() ? base : base + "/" + s;
    };
    {
        std::string subdir;
        tile_source_cache_dir(req.imagery, subdir);
        region.layers.push_back({ OfflineLayer::Imagery, subdir, req.max_zoom });
        fetches.push_back({ OfflineLayer::Imagery, tile_source_template(req.imagery, {}),
                            sub(tiles_cache, subdir), layer_dir(region.dir, OfflineLayer::Imagery, subdir),
                            req.imagery.provider == TileProvider::NasaGibs });
    }
    if (const std::string over = tile_source_overlay_template(req.imagery); !over.empty()) {
        const std::string subdir = tile_source_overlay_cache_dir(req.imagery);
        region.layers.push_back({ OfflineLayer::Imagery, subdir, req.max_zoom });
        fetches.push_back({ OfflineLayer::Imagery, over, sub(tiles_cache, subdir),
                            layer_dir(region.dir, OfflineLayer::Imagery, subdir), false });
    }
    {
        const std::string subdir = terrain_cache_subdir(req.terrain_url, req.terrain_enc);
        region.layers.push_back({ OfflineLayer::Terrain, subdir, OFFLINE_TERRAIN_ZOOM });
        fetches.push_back({ OfflineLayer::Terrain, req.terrain_url, sub(app_cache_dir("terrain"), subdir),
                            layer_dir(region.dir, OfflineLayer::Terrain, subdir), false });
    }

    // Every tile, coarsest first across all the layers.
    std::vector<Item> items;
    const double radius_m = req.radius_km * 1000.0;
    for (int fi = 0; fi < (int)fetches.size(); ++fi) {
        const int max_zoom = region.layers[fi].max_zoom;
        for_each_tile(req.lat, req.lon, radius_m, max_zoom,
                      [&](int z, int x, int y) { items.push_back({ fi, z, x, y }); });
    }
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.z < b.z; });
    if ((int)items.size() > OFFLINE_MAX_TILES + OFFLINE_MAX_TILES / 10)
        return refuse("Too many tiles: make the area smaller or the zoom shallower");

    std::error_code ec;
    fs::create_directories(region.dir, ec);
    if (ec || !write_manifest(region)) return refuse("Could not write to " + region.dir);

    g_total  = (int)items.size();
    g_done   = 0;
    g_failed = 0;
    g_bytes  = 0;
    g_cancel = false;
    g_running = true;
    g_prog.name   = req.name;
    g_prog.result.clear();
    g_prog.result_ok = true;
    g_thread = std::thread(run_download, req, std::move(region), std::move(fetches), std::move(items));
    return true;
}

void offline_download_cancel()
{
    g_cancel = true;
}

OfflineProgress offline_download_progress()
{
    std::lock_guard<std::mutex> lk(g_dl_mtx);
    OfflineProgress p = g_prog;
    p.running = g_running;
    p.total   = g_total;
    p.done    = g_done;
    p.failed  = g_failed;
    p.bytes   = g_bytes;
    return p;
}

std::vector<uint8_t> offline_tile_load(OfflineLayer layer, const std::string& subdir, int z, int x, int y)
{
    std::vector<std::string> paths;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        for (const Region& r : g_regions)
            for (const Layer& l : r.layers) {
                if (l.kind != layer || l.subdir != subdir || z > l.max_zoom) continue;
                const TileRange tr = tile_range(r.bounds, z);
                if (x < tr.x0 || x > tr.x1 || y < tr.y0 || y > tr.y1) continue;
                paths.push_back(tile_cache_file(layer_dir(r.dir, layer, subdir), z, x, y, layer_ext(layer)));
            }
    }
    for (const std::string& p : paths) {
        std::vector<uint8_t> b = tile_disk_load(p);
        if (!b.empty()) return b;
    }
    return {};
}

void offline_maps_shutdown()
{
    g_shutdown = true;
    std::thread t;
    {
        // Joined outside the lock: the download takes it to say how it ended.
        std::lock_guard<std::mutex> lk(g_dl_mtx);
        t = std::move(g_thread);
    }
    if (t.joinable()) t.join();
}
