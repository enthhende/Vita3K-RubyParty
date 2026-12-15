// Experimental NGS Rack storage isolation. GPL-2.0-or-later, like Vita3K.
#include <ngs/state.h>
#include <ngs/system.h>
#include <util/log.h>

#include <algorithm>
#include <cstring>
#include <exception>
#include <limits>

namespace ngs {

RackStorageStats rack_storage_stats(State &ngs) {
    const std::lock_guard lock(ngs.rack_storage_mutex);
    RackStorageStats stats;
    stats.blocks = ngs.rack_storage.size();
    for (const auto &storage : ngs.rack_storage) {
        switch (storage.status) {
        case RackStorageStatus::Pending: stats.pending_bytes += storage.size; break;
        case RackStorageStatus::Active: stats.active_bytes += storage.size; break;
        case RackStorageStatus::Retired: stats.retired_bytes += storage.size; break;
        }
    }
    return stats;
}

void retire_rack_storage(State &ngs, Address address) {
    const std::lock_guard lock(ngs.rack_storage_mutex);
    for (auto &storage : ngs.rack_storage) {
        if (storage.address == address && storage.status == RackStorageStatus::Active) {
            storage.status = RackStorageStatus::Retired;
            return;
        }
    }
}

void reclaim_rack_storage(State &ngs, MemState &mem, System *owner) {
    // No allocator calls while holding the registry lock. The owner must
    // already be destroyed, with its updates and pending releases drained.
    uint64_t bytes = 0;
    size_t blocks = 0;
    while (true) {
        Address address = 0;
        {
            const std::lock_guard lock(ngs.rack_storage_mutex);
            auto it = std::find_if(ngs.rack_storage.begin(), ngs.rack_storage.end(),
                [owner](const RackStorage &storage) { return !owner || storage.owner == owner; });
            if (it == ngs.rack_storage.end())
                break;
            address = it->address;
            bytes += it->size;
            ++blocks;
            ngs.rack_storage.erase(it);
        }
        free(mem, address);
    }
    if (blocks)
        LOG_INFO("NGS private racks reclaimed: blocks={}, bytes={}", blocks, bytes);
}

namespace {
// Diagnostic records never determine success and never hold the registry
// mutex while formatting logs, allocating, or constructing objects.
struct RackInitTrace {
    uint32_t sample = 0;
    uint32_t required = 0;
    Address handle = 0;
    const char *stage = "entry";
    bool success = false;

    RackInitTrace(State &ngs, const MemState &mem, const SceNgsBufferInfo &info,
        const SceNgsRackDescription &description) {
        if (!ngs.rack_trace_enabled)
            return;
        {
            const std::lock_guard lock(ngs.rack_storage_mutex);
            if (ngs.rack_trace_samples < 8)
                sample = ++ngs.rack_trace_samples;
        }
        if (!sample)
            return;
        const Address definition_address = description.definition.address();
        const uint64_t end = uint64_t(definition_address) + sizeof(VoiceDefinition);
        const bool valid = definition_address && end <= uint64_t(std::numeric_limits<Address>::max()) - KiB(4)
            && is_valid_addr_range(mem, definition_address, static_cast<Address>(end));
        const uint32_t type = valid ? uint32_t(description.definition.get(mem)->type) : std::numeric_limits<uint32_t>::max();
        try {
            LOG_INFO("NGS RackInit begin: sample={}, caller={:#x}, capacity={}, definition={:#x}, definition_valid={}, type={}, voices={}, channels={}, input_patches={}, output_patches={}",
                sample, info.data.address(), info.size, definition_address, valid, type,
                description.voice_count, description.channels_per_voice,
                description.max_patches_per_input, description.patches_per_output);
        } catch (const std::exception &) {
            // Missing diagnostics leave the call's semantics unchanged.
        }
    }

    ~RackInitTrace() {
        if (!sample)
            return;
        try {
            LOG_INFO("NGS RackInit end: sample={}, success={}, stage={}, required={}, handle={:#x}",
                sample, success, stage ? stage : "unknown", required, handle);
        } catch (const std::exception &) {
        }
    }

    bool fail(const char *reason) {
        stage = reason;
        return false;
    }
    void complete(Address result) {
        handle = result;
        success = true;
        stage = "complete";
    }
};

// Takes ownership immediately after alloc; failure before or during registry
// insertion/initialization cannot leak the guest allocation.
struct PendingStorage {
    State &ngs;
    MemState &mem;
    Address address;
    bool committed = false;

    ~PendingStorage() {
        if (committed)
            return;
        {
            const std::lock_guard lock(ngs.rack_storage_mutex);
            auto it = std::find_if(ngs.rack_storage.begin(), ngs.rack_storage.end(),
                [this](const RackStorage &storage) { return storage.address == address; });
            if (it != ngs.rack_storage.end())
                ngs.rack_storage.erase(it);
        }
        free(mem, address);
    }
};

// Numeric observations only; the offset never selects the storage policy.
// Leave enough room for is_valid_addr_range's 32-bit page-rounding arithmetic.
bool read_caller_word(const State &ngs, const MemState &mem, const SceNgsBufferInfo &info,
    Address &address, uint32_t &word) {
    const uint64_t start = uint64_t(info.data.address()) + ngs.rack_probe_offset;
    const uint64_t end = start + sizeof(word);
    if (uint64_t(ngs.rack_probe_offset) + sizeof(word) > info.size
        || end > uint64_t(std::numeric_limits<Address>::max()) - KiB(4))
        return false;
    address = static_cast<Address>(start);
    if (!is_valid_addr_range(mem, address, static_cast<Address>(end)))
        return false;
    std::memcpy(&word, Ptr<uint8_t>(address).get(mem), sizeof(word));
    return true;
}
} // namespace

bool init_rack_storage(State &ngs, MemState &mem, System *system, const SceNgsBufferInfo &init_info,
    const SceNgsRackDescription &description, Ptr<Rack> &handle) {
    RackInitTrace trace(ngs, mem, init_info, description);
    if (!ngs.private_rack_storage) {
        SceNgsBufferInfo effective = init_info;
        if (!init_rack(ngs, mem, system, &effective, &description, &trace.stage))
            return false;
        handle = effective.data.cast<Rack>();
        trace.complete(handle.address());
        return true;
    }

    uint32_t required = 0;
    if (!system || !init_info.data)
        return trace.fail("missing_system_or_caller");
    if (!Rack::get_required_memspace_size_checked(mem, description, required))
        return trace.fail("description_or_size_validation");
    trace.required = required;
    if (init_info.size < required)
        return trace.fail("caller_capacity");

    const unsigned alignment = std::max({ alignof(Rack), alignof(Voice), alignof(Patch) });
    // alloc_aligned adds alignment and rounds to pages using 32-bit math.
    // Reject capacities that cannot fit the allocator's guest main region.
    if (uint64_t(init_info.size) + alignment + KiB(4) >= (uint64_t(1) << 32) - user_main_memory_start)
        return trace.fail("allocator_capacity");
    const Address address = alloc_aligned(mem, init_info.size, "NGS private Rack", alignment);
    if (!address)
        return trace.fail("guest_allocation");
    PendingStorage pending{ ngs, mem, address };
    try {
        // Lock order, where both are needed, is scheduler -> registry.
        const std::lock_guard scheduler_lock(system->voice_scheduler.mutex);
        uint32_t sample = 0;
        {
            const std::lock_guard lock(ngs.rack_storage_mutex);
            if (ngs.rack_probe_enabled && ngs.rack_probe_samples < 8)
                sample = ++ngs.rack_probe_samples;
        }
        Address probe_address = 0;
        uint32_t before = 0;
        const bool before_valid = sample && read_caller_word(ngs, mem, init_info, probe_address, before);
        {
            const std::lock_guard lock(ngs.rack_storage_mutex);
            ngs.rack_storage.push_back({ system, address, init_info.size, init_info.data.address(), RackStorageStatus::Pending });
        }
        SceNgsBufferInfo effective = init_info;
        effective.data = Ptr<void>(address);
        if (!init_rack(ngs, mem, system, &effective, &description, &trace.stage))
            return false;
        {
            const std::lock_guard lock(ngs.rack_storage_mutex);
            auto it = std::find_if(ngs.rack_storage.begin(), ngs.rack_storage.end(),
                [address](const RackStorage &storage) { return storage.address == address; });
            it->status = RackStorageStatus::Active;
        }
        pending.committed = true;
        handle = Ptr<Rack>(address);
        trace.complete(address);
        if (sample) {
            Address after_address = 0;
            uint32_t after = 0;
            const bool after_valid = read_caller_word(ngs, mem, init_info, after_address, after);
            // Failure to format a diagnostic must not change an already
            // committed successful RackInit into an error or reclaim it.
            try {
                LOG_INFO("NGS caller word probe: sample={}, caller={:#x}, capacity={}, required={}, voices={}, offset={}, address={:#x}, before_valid={}, before={:#x}, after_valid={}, after={:#x}, unchanged={}",
                    sample, init_info.data.address(), init_info.size, required, description.voice_count,
                    ngs.rack_probe_offset, probe_address, before_valid, before, after_valid, after,
                    before_valid && after_valid && probe_address == after_address && before == after);
            } catch (const std::exception &) {
                // Missing samples are reported as unobserved by the launcher.
            }
        }
    } catch (const std::exception &error) {
        LOG_ERROR("NGS private Rack initialization failed: {}", error.what());
        return trace.fail("host_exception");
    }
    const auto stats = rack_storage_stats(ngs);
    LOG_INFO("NGS private Rack: caller={:#x}, handle={:#x}, capacity={}, required={}, voices={}, active_bytes={}, retired_bytes={}",
        init_info.data.address(), address, init_info.size, required, description.voice_count, stats.active_bytes, stats.retired_bytes);
    return true;
}
} // namespace ngs
