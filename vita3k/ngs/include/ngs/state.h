// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#pragma once

#include <mem/ptr.h>

#include <mutex>
#include <vector>

struct MemState;

namespace ngs {
struct VoiceDefinition;
struct System;

enum class RackStorageStatus { Pending,
    Active,
    Retired };

struct RackStorage {
    System *owner;
    Address address;
    uint32_t size;
    Address caller_address;
    RackStorageStatus status;
};

struct RackStorageStats {
    uint64_t pending_bytes = 0;
    uint64_t active_bytes = 0;
    uint64_t retired_bytes = 0;
    size_t blocks = 0;
};

struct State {
    Ptr<VoiceDefinition> definitions;
    std::vector<System *> systems;

    // Experimental ownership stays outside guest-placement objects: their
    // sizeof values are used by the game's unchanged memory-size queries.
    bool private_rack_storage = false;
    // Optional read-only caller-relative word samples, at most eight RackInit
    // pairs per NGS session. Counter is guarded by rack_storage_mutex.
    bool rack_probe_enabled = false;
    uint32_t rack_probe_offset = 0;
    uint32_t rack_probe_samples = 0;
    // Independent, opt-in begin/end records cover rejected calls too.
    bool rack_trace_enabled = false;
    uint32_t rack_trace_samples = 0;
    std::mutex rack_storage_mutex;
    std::vector<RackStorage> rack_storage;
};

bool init(State &ngs, MemState &mem);
void deinit(State &ngs, MemState &mem);
RackStorageStats rack_storage_stats(State &ngs);
void retire_rack_storage(State &ngs, Address address);
void reclaim_rack_storage(State &ngs, MemState &mem, System *owner = nullptr);
} // namespace ngs
