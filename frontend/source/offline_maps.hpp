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

// frontend/source/offline_maps.hpp
//
// Areas saved for flying without a link: the map's imagery and the terrain
// heights inside a circle of up to OFFLINE_MAX_RADIUS_KM, downloaded on purpose
// rather than kept as they happen to be seen.
//
// Not the cache. The cache (cache_dir.hpp) holds whatever was looked at, in a
// folder the system may clear; an area is everything in its circle, every zoom
// up to the one chosen, under the save folder where nothing clears it, and
// stays until the operator deletes it. Each area is a folder of its own:
//
//   <save folder>/offline_maps/<id>/region.json        what it is, for the list
//   <save folder>/offline_maps/<id>/imagery/<subdir>/z/x/y.jpg
//   <save folder>/offline_maps/<id>/terrain/<subdir>/z/x/y.png
//
// <subdir> is the folder the source's tiles have under the cache, so a tile is
// only ever read back for the source it came from.
//
// The map and terrain fetchers look here before the cache and the network
// (offline_tile_load), so an area shows with no link and no setting to change.

#pragma once
#include "frontend/source/terrain.hpp"
#include "frontend/source/tile_source.hpp"

#include <cstdint>
#include <string>
#include <vector>

constexpr double OFFLINE_MAX_RADIUS_KM = 20.0;

// Deepest imagery zoom an area may take: ~0.3 m a pixel at the equator, past
// what most sources have anyway.
constexpr int OFFLINE_MAX_ZOOM = 19;

// The most tiles one area may hold. A 20 km circle to zoom 18 is ~70,000;
// zoom 19 is four times that, a few GB, and hours of a provider's bandwidth.
constexpr int OFFLINE_MAX_TILES = 150000;

// Terrain is saved to the deepest zoom anything reads it at.
constexpr int OFFLINE_TERRAIN_ZOOM = TERRAIN_LOOKUP_ZOOM;

enum class OfflineLayer { Imagery, Terrain };

// One saved area, as the list shows it.
struct OfflineRegion {
    std::string id;              // its folder's name
    std::string name;
    double      lat = 0.0, lon = 0.0;
    double      radius_km = 0.0;
    int         max_zoom = 0;    // imagery
    std::string source;          // "Esri · Satellite"
    int         tiles  = 0;      // saved, imagery and terrain
    int         failed = 0;      // could not be had
    uint64_t    bytes  = 0;
    bool        complete = false;   // every tile was had; false if stopped or failed
};

// What to download. The sources are passed in, not read from settings: the
// imagery is the source applied on the map, never an edit not yet applied.
struct OfflineRequest {
    std::string      name;
    double           lat = 0.0, lon = 0.0;
    double           radius_km = 5.0;
    TileSourceConfig imagery;
    int              max_zoom = 17;
    std::string      terrain_url = TERRAIN_DEFAULT_URL;
    TerrainEncoding  terrain_enc = TerrainEncoding::Terrarium;
};

struct OfflineEstimate {
    int imagery_tiles = 0;   // base and overlay together
    int terrain_tiles = 0;
    uint64_t bytes    = 0;   // a rough guess, from typical tile sizes
};

struct OfflineProgress {
    bool        running = false;
    std::string name;
    int         total = 0, done = 0, failed = 0;
    uint64_t    bytes = 0;
    std::string result;   // after the last download: how it ended, for the operator
    bool        result_ok = true;
};

// Where areas are kept, and read them from there. Called at start and whenever
// the save folder changes. UI thread.
void offline_maps_set_root(const std::string& dir);

std::vector<OfflineRegion> offline_regions();

// The folder goes at once from the list and from lookups; its files are
// removed in the background. UI thread.
void offline_region_delete(const std::string& id);

// Why this source cannot be saved for offline use, or nullptr if it can.
const char* offline_source_problem(const TileSourceConfig& c);

// The deepest imagery zoom worth asking this source for.
int offline_source_max_zoom(const TileSourceConfig& c);

// What a request would download, counted tile by tile. Up to a few ms for a
// big area: call when the request changes, not every frame.
OfflineEstimate offline_estimate(const OfflineRequest& r);

// Start downloading; false if one is already running or the request is refused
// (the reason in offline_download_progress().result). One at a time.
bool offline_download_start(const OfflineRequest& r);

// Stop the download and delete what it saved.
void offline_download_cancel();

OfflineProgress offline_download_progress();

// The saved tile's bytes, from whichever area has it, or empty. `subdir` is the
// source's cache folder: tile_source_cache_dir() or its overlay's for imagery,
// terrain_cache_subdir() for terrain. Any thread.
std::vector<uint8_t> offline_tile_load(OfflineLayer layer, const std::string& subdir,
                                       int z, int x, int y);

// Stop a running download, keeping what it has: the area is listed as
// incomplete next time. Call once at exit.
void offline_maps_shutdown();
